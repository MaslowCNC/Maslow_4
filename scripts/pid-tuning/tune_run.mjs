#!/usr/bin/env node
// One run of the belt-PID tuning loop (/pid-tuning skill): set gains, arm the $BLOG capture, run an SD
// job, record every status report and log line, then save and download the capture.
//
//   node tune_run.mjs <host> --file /test-4.gcode --name run01 [--bpid "P300 V10"] [--blog 600] [--dir .]
//                    [--blog-every 1] [--home-before] [--home-after]
//
// Writes <dir>/<name>.log (every line sent and received, with timestamps) and <dir>/<name>-beltlog.csv.
// Only starts if the machine is Idle and Ready to Cut. The only motion it causes is the job itself and,
// with --home-before / --home-after, a rapid to work X0 Y0 (Z unchanged, the UI's "Move XY to Home"),
// which it refuses while Z is below the work Z zero.  It reads $BPID after the job (learned values).
// --blog-every N keeps one sample for every N encoder reads of a belt instead of the firmware's 4
// (1: every read, which fills the capture four times as fast).
// On ALARM, a servo (motor driver) fault, a failing encoder (3+ failed reads in a second that are over 2% of them), an emergency stop or an error reply it soft-resets (0x18, the UI's
// stop) and exits with code 2 without saving anything else. Needs Node 22+ (built-in WebSocket).

import { appendFileSync, writeFileSync } from "node:fs";

const args = process.argv.slice(2);
const option = (name, fallback) => {
	const i = args.indexOf(`--${name}`);
	return i >= 0 && args[i + 1] !== undefined ? args[i + 1] : fallback;
};
const host = args[0];
const file = option("file");
const name = option("name");
const dir = option("dir", ".");
const bpid = option("bpid", "");
const blogSeconds = Number(option("blog", 600));
const blogEvery = option("blog-every", "");
const homeBefore = args.includes("--home-before");
const homeAfter = args.includes("--home-after");
if (!host || !file || !name) {
	console.error("usage: tune_run.mjs <host> --file /job.gcode --name run01 [--bpid 'P300 V10'] [--blog 600] [--blog-every 1] [--dir .] [--home-before] [--home-after]");
	process.exit(1);
}
const logPath = `${dir}/${name}.log`;
const csvPath = `${dir}/${name}-beltlog.csv`;
writeFileSync(logPath, "");

const DANGER = /ALARM|Emergency|failing encoder|Failure on .* encoder|Position error|Motor current|Servo fault!|driver fault/i;
// A single failed encoder read is only logged. The firmware's own "bad connection" threshold (it
// then stops the job itself) is 3 or more in a second that are also more than 1 in 50 of that
// second's reads (ENCODER_TROUBLE_FAILURES and ENCODER_TROUBLE_ONE_IN in Maslow.cpp), so stop there too.
const ENCODER_TROUBLE = /Bad connection on (.*) encoder, failed to read (\d+) of (\d+)/;
const encoderTrouble = (line) => {
	const m = line.match(ENCODER_TROUBLE);
	return m !== null && Number(m[2]) >= 3 && Number(m[2]) * 50 > Number(m[3]);
};
const READY_TO_CUT = 7;

const t0 = performance.now();
let buf = "";
const waiters = []; // {re, resolve}
let last = null; // last parsed report
let wco = null; // last work offset [x, y, z]; reports carry it only now and then
let started = false;
let ended = false;
let quietReports = 0;
let sawJob = false;
let aborted = false;
let homing = false; // moving home: faults stop it, as during the job

let ws = null;
let reconnects = 0;
const send = (line) => {
	appendFileSync(logPath, `${Math.round(performance.now() - t0)}\t${new Date().toISOString().slice(11, 23)}\t>> ${line}\n`);
	if (ws && ws.readyState === 1) {
		ws.send(`${line}\n`);
	}
};
const waitFor = (re, ms = 10000) =>
	new Promise((resolve, reject) => {
		const w = { re, resolve };
		waiters.push(w);
		setTimeout(() => {
			const i = waiters.indexOf(w);
			if (i >= 0) {
				waiters.splice(i, 1);
				reject(new Error(`timed out waiting for ${re}`));
			}
		}, ms);
	});

const abort = (why) => {
	if (aborted) {
		return;
	}
	aborted = true;
	console.error(`STOPPING: ${why}`);
	try {
		ws.send("\x18");
	} catch (err) {
		console.error(`Could not send the reset (${err.message}): stop the machine by hand`);
	}
	setTimeout(() => process.exit(2), 500);
};

const parseReport = (line) => {
	const f = line.replace(/^<|>$/g, "").split("|");
	const r = { state: f[0] };
	for (const kv of f.slice(1)) {
		const i = kv.indexOf(":");
		r[kv.slice(0, i)] = kv.slice(i + 1);
	}
	return r;
};

const onLine = (line) => {
	const ms = Math.round(performance.now() - t0);
	appendFileSync(logPath, `${ms}\t${new Date().toISOString().slice(11, 23)}\t${line}\n`);
	if (line.startsWith("<")) {
		last = parseReport(line);
		if (last.WCO) {
			wco = last.WCO.split(",").map(Number);
		}
		if (started) {
			if ("SD" in last) {
				sawJob = true;
				quietReports = 0;
			} else if (sawJob && last.state.startsWith("Idle")) {
				quietReports++;
			}
		}
		if (last.state.startsWith("Alarm")) {
			abort(`machine in ${last.state}`);
		}
	} else if (DANGER.test(line) && ended && !homing && !/ALARM|Emergency/.test(line)) {
		// After the job, with nothing moving, a fault is reported but not worth a reset
		console.log(`(after the job, not stopping) ${line}`);
	} else if (DANGER.test(line) || (started && !ended && /^error:/.test(line))) {
		abort(line);
	} else if (encoderTrouble(line)) {
		abort(line);
	} else if (/Encoder (I2C error|read failure)|Bad connection on|encoder jumped/.test(line)) {
		console.log(`(noted, not stopping) ${line}`);
	}
	for (const w of [...waiters]) {
		if (w.re.test(line)) {
			waiters.splice(waiters.indexOf(w), 1);
			w.resolve(line);
		}
	}
};

const onMessage = (e) => {
	buf += typeof e.data === "string" ? `${e.data}\n` : Buffer.from(e.data).toString("latin1");
	let i;
	while ((i = buf.indexOf("\n")) >= 0) {
		const line = buf.slice(0, i).trim();
		buf = buf.slice(i + 1);
		if (line) {
			onLine(line);
		}
	}
};
// The machine sometimes closes a WebSocket (another client connecting, a slow command). While a
// job runs, connect again and keep watching rather than leave the job unattended.
const connect = (onFirstOpen) => {
	ws = new WebSocket(`ws://${host}/?independent_session`, ["arduino"]);
	ws.binaryType = "arraybuffer";
	ws.onmessage = onMessage;
	ws.onerror = (e) => console.error("WebSocket error:", e.message ?? e);
	ws.onopen = () => {
		if (onFirstOpen) {
			onFirstOpen();
		} else {
			console.log("Reconnected");
			ws.send("$Report/Interval=50\n");
		}
	};
	ws.onclose = () => {
		if (aborted || (ended && !homing)) {
			return;
		}
		if (++reconnects > 20) {
			console.error("Connection closed by the machine; gave up reconnecting.");
			process.exit(1);
		}
		appendFileSync(logPath, `${Math.round(performance.now() - t0)}\t${new Date().toISOString().slice(11, 23)}\t(connection closed, reconnecting)\n`);
		console.log("Connection closed by the machine; reconnecting");
		buf = "";
		setTimeout(() => connect(null), 1000);
	};
};

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

/** Rapid to work X0 Y0 at the current Z, as the UI's Move XY to Home does, and wait until there. */
const goHome = async () => {
	send("?");
	await waitFor(/^<Idle/);
	if (!wco) {
		send("$#");
		await waitFor(/^\[G54:/);
	}
	const mpos = last.MPos.split(",").map(Number);
	const workZ = mpos[2] - (wco ? wco[2] : 0);
	if (workZ < -0.01) {
		throw new Error(`Not moving home: Z is ${workZ.toFixed(2)} mm below the work Z zero`);
	}
	homing = true;
	send("G90 G21 G0 X0 Y0");
	await waitFor(/^ok|^error/);
	for (let idle = 0; idle < 3; ) {
		await sleep(250);
		send("?");
		await waitFor(/^</);
		if (aborted) {
			return;
		}
		const m = last.MPos.split(",").map(Number);
		const atHome = wco && Math.abs(m[0] - wco[0]) < 0.05 && Math.abs(m[1] - wco[1]) < 0.05;
		idle = last.state.startsWith("Idle") && atHome ? idle + 1 : 0;
	}
	homing = false;
	console.log("At work X0 Y0");
};

const main = async () => {
	try {
		send("$Report/Interval=50");
		await waitFor(/^</);
		if (!last.state.startsWith("Idle") || Number(last.MS) !== READY_TO_CUT || "SD" in last) {
			console.error(`Not starting: state ${last.state}, Maslow state ${last.MS} (need Idle, ${READY_TO_CUT}, no job)`);
			process.exit(1);
		}
		if (homeBefore) {
			await goHome();
		}
		send(bpid ? `$BPID=${bpid}` : "$BPID");
		console.log(await waitFor(/^\[MSG:INFO: Belt PID:|Belt PID:/));
		send(blogEvery ? `$BLOG=${blogSeconds},${blogEvery}` : `$BLOG=${blogSeconds}`);
		console.log(await waitFor(/Belt log:|Belt log not started/));
		send(`$SD/Run=${file}`);
		started = true;
		console.log(`Running ${file} ...`);
		const startMs = performance.now();
		// The firmware stops its periodic reports once Idle, so ask: done after 4 Idle reports in a
		// row (~1 s) with no job
		while (quietReports < 4) {
			await sleep(250);
			send("?");
			if (aborted) {
				return;
			}
			if (performance.now() - startMs > 30 * 60 * 1000) {
				abort("job took over 30 min");
				return;
			}
		}
		ended = true;
		console.log(`Job done in ${((performance.now() - startMs) / 1000).toFixed(1)} s`);
		send("$BLOG");
		console.log(await waitFor(/Belt log:/));
		send("$BLOG=save");
		console.log(await waitFor(/Belt log saved|Belt log not saved/, 60000));
		const res = await fetch(`http://${host}/sd/beltlog.csv`);
		if (!res.ok) {
			throw new Error(`download failed: HTTP ${res.status}`);
		}
		writeFileSync(csvPath, Buffer.from(await res.arrayBuffer()));
		send("$BLOG=off");
		await waitFor(/Belt log:/);
		console.log(`Wrote ${logPath} and ${csvPath}`);
		// Both lines can arrive in one frame, so wait for them together
		const learned = waitFor(/Belt PID learned/, 3000).catch(() => "");
		const gains = waitFor(/Belt PID:/);
		send("$BPID");
		await gains;
		const learnedLine = await learned;
		if (learnedLine) {
			console.log(learnedLine);
		}
		if (homeAfter) {
			await goHome();
		}
		ws.close();
		setTimeout(() => process.exit(0), 200);
	} catch (err) {
		console.error(err.message);
		ended = true;
		ws.close();
		setTimeout(() => process.exit(1), 200);
	}
};

connect(main);
