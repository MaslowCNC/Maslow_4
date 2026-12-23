// Machine actions: named operations on the machine (retract belts, jog, stop, read a setting,
// ...) and one store of machine state. UI handlers call these instead of building command
// strings. This file knows what to send for each action and how to tell when it has finished;
// the lines themselves go through wsCommands (wscommands.js). SD card files (machine.files) go
// over HTTP instead; see that section.
//
// Every action returns an Operation: a Promise that resolves when the action is DONE (the move
// has finished, the belts are retracted, the setting was read), with .accepted, a Promise that
// resolves when the firmware accepted the command that started it ("ok"). Both reject with a
// MachineError { reason, command, code?, detail }, reason being one of:
//   rejected    the firmware answered error:N (code is set)
//   not-sent    the connection was down; nothing reached the machine
//   disconnected the connection dropped before the reply came
//   timeout     no reply, or the operation never started
//   reset       cut short by stop()
//   cancelled   dropped by a jog cancel before it ran
//   failed      accepted, but the operation ended in a failure state
//   not-ready   a precondition failed; nothing was sent
//
// Units: millimetres and mm/min, always. Every motion line carries G21.

const machine = (() => {
	// Maslow calibration state machine (firmware MaslowEnums.h)
	const MASLOW = {
		UNKNOWN: 0,
		RETRACTING: 1,
		RETRACTED: 2,
		EXTENDING: 3,
		EXTENDEDOUT: 4,
		TAKING_SLACK: 5,
		CALIBRATION_IN_PROGRESS: 6,
		READY_TO_CUT: 7,
		RELEASE_TENSION: 8,
		TENSIONED: 10, // Apply Tension done, but the belts don't fit the saved anchors: Find Anchors next
	};
	// The Maslow Mini's tool and Z state, from the TS status field (docs/protocol.md). Only a machine
	// with a spindle board sends it.
	const TOOL = {
		UNKNOWN: 0, // no word from the spindle board, or its firmware is older
		NEEDS_HOMING: 1, // an over-current lost the Z zero: Home Z before cutting
		HOMING: 2,
		LOADED: 3, // a tool broke the beam at the top of travel
		NO_TOOL: 4,
		LOADING: 5, // a tool was put in: pulling it down until it seats
		REMOVING: 6,
		FAULT_RECOVERY: 7, // a spindle fault: stopping the job, then re-homing Z
	};
	const MOVING_STATES = ["Run", "Jog", "Home"];
	// How long a Maslow operation may take to show its start state in a status report.
	const START_WAIT_MS = 3000;

	// ---------------------------------------------------------------- state store

	/**
	 * grbl:        FluidNC state name ("Idle", "Run", "Hold", "Jog", "Home", "Alarm", ...)
	 * grblDetail:  the part after ':' ("0" for a completed hold, "1" while stopping)
	 * maslow:      Maslow state number (MASLOW) from the MS status field, null until known
	 * mpos, wpos, wco: {x, y, z} in mm, null until known
	 * units:       the firmware's G-code units, "mm" or "inch" (machine actions always send G21)
	 * motorCurrent: {tl, tr, bl, br}, raw ADC 0-4095 (Debug tab converts to mA), from MC; null until known
	 * spindleSpeed: the spindle speed the machine reports (RPM, the second FS value; 0 = off), null until known
	 * tool:        the Mini's tool and Z state (TOOL) from the TS field; null when the report has no TS
	 *              (no spindle board, or older firmware)
 * job:         {pct, file, line} while a file runs, else null
	 * stopped:     {line, file} after a job ended early (STOP, an error in the file, a spindle
	 *              fault), from the STOPPED field: resumeFile(file, line) continues it. null once
	 *              a job starts or discardStopped() drops it.
	 * belts:       belt lengths tl/tr/bl/br (null = unknown) and position errors etl/etr/ebl/ebr (mm), from the BL/BE
 *              status fields (about once a second) and MINFO; kept between reports that
 *              don't carry them. MINFO also adds homed, extended, calibrationInProgress.
	 */
	const state = {
		grbl: "",
		grblDetail: "",
		maslow: null,
		mpos: null,
		wpos: null,
		wco: null,
		units: null,
		job: null,
		stopped: null,
		belts: null,
		motorCurrent: null,
		spindleSpeed: null,
		tool: null,
	};
	let statusCount = 0; // status reports seen, to wait for a fresh one
	let beltLengthsFromStatus = false; // a BL field has been seen (firmware that reports it)
	const listeners = { state: new Set(), line: new Set() };

	/** Subscribe to "state" (a state snapshot after each change) or "line" (every line from
	 * the machine). Returns an unsubscribe function. */
	const on = (event, fn) => {
		listeners[event].add(fn);
		return () => listeners[event].delete(fn);
	};

	const emit = (event, value) => {
		for (const fn of [...listeners[event]]) {
			try {
				fn(value);
			} catch (e) {
				console.error(`machine: ${event} listener failed:`, e);
			}
		}
	};

	const snapshot = () => ({ ...state, conn: wsCommands.health() });

	const xyz = (values) => {
		const [x, y, z] = values.split(",").map(Number);
		return { x, y, z };
	};
	const minus = (a, b) => ({ x: a.x - b.x, y: a.y - b.y, z: a.z - b.z });
	const plus = (a, b) => ({ x: a.x + b.x, y: a.y + b.y, z: a.z + b.z });

	/** <State|MPos:x,y,z,...|FS:f,s|WCO:...|SD:pct,file,line> */
	const parseStatus = (msg) => {
		const fields = msg.slice(1, msg.lastIndexOf(">")).split("|");
		const [name, detail = ""] = fields[0].split(":");
		state.grbl = name;
		state.grblDetail = detail;
		let mpos = null;
		let wpos = null;
		let job = null;
		let stopped = null;
		let tool = null;
		for (const field of fields.slice(1)) {
			const i = field.indexOf(":");
			const key = field.slice(0, i);
			const value = field.slice(i + 1);
			if (key === "MPos") {
				mpos = xyz(value);
			} else if (key === "WPos") {
				wpos = xyz(value);
			} else if (key === "WCO") {
				state.wco = xyz(value);
			} else if (key === "MS") {
				state.maslow = Number(value);
			} else if (key === "TS") {
				tool = Number(value);
			} else if (key === "BL") {
				// "?" = that belt's length is unknown (e.g. it moved while the motors were off)
				const [tl, tr, bl, br] = value.split(",").map((v) => (v === "?" ? null : Number(v)));
				state.belts = { ...state.belts, tl, tr, bl, br };
				beltLengthsFromStatus = true;
			} else if (key === "BE") {
				const [etl, etr, ebl, ebr] = value.split(",").map(Number);
				state.belts = { ...state.belts, etl, etr, ebl, ebr };
			} else if (key === "FS") {
				const speed = Number(value.split(",")[1]);
				state.spindleSpeed = Number.isFinite(speed) ? speed : state.spindleSpeed;
			} else if (key === "MC") {
				const [tl, tr, bl, br] = value.split(",").map(Number);
				state.motorCurrent = { tl, tr, bl, br };
			} else if (key === "SD") {
				const [pct, file, line] = value.split(",");
				job = { pct: Number(pct), file, line: line ? Number(line) : undefined };
			} else if (key === "STOPPED") {
				// STOPPED:<line>,<path>; the path may itself contain commas
				const comma = value.indexOf(",");
				stopped = { line: Number(value.slice(0, comma)), file: value.slice(comma + 1) };
			}
		}
		if (mpos) {
			state.mpos = mpos;
			state.wpos = state.wco ? minus(mpos, state.wco) : state.wpos;
		} else if (wpos) {
			state.wpos = wpos;
			state.mpos = state.wco ? plus(wpos, state.wco) : state.mpos;
		}
		state.job = job;
		state.stopped = stopped;
		state.tool = Number.isInteger(tool) ? tool : null;
		statusCount++;
	};

	/** Feed every complete line received from the machine through here (socket.js). */
	const handleLine = (msg) => {
		let changed = false;
		if (msg.startsWith("<")) {
			parseStatus(msg);
			changed = true;
		} else if (msg.startsWith("MINFO: ")) {
			try {
				const info = JSON.parse(msg.slice("MINFO: ".length));
				if (beltLengthsFromStatus) {
					// The status report's BL knows which lengths are unknown; MINFO gives raw
					// encoder values for those, so it doesn't override the lengths.
					delete info.tl;
					delete info.tr;
					delete info.bl;
					delete info.br;
				}
				state.belts = { ...state.belts, ...info };
				changed = true;
			} catch (e) {
				console.warn("machine: unreadable MINFO", msg);
			}
		} else if (msg.startsWith("[GC:")) {
			const units = msg.includes(" G20") ? "inch" : msg.includes(" G21") ? "mm" : null;
			if (units && units !== state.units) {
				state.units = units;
				changed = true;
			}
		}
		emit("line", msg);
		if (changed) {
			emit("state", snapshot());
		}
	};

	// ---------------------------------------------------------------- operations

	const machineError = (reason, command, extra = {}) =>
		Object.assign(new Error(extra.detail ?? `${command}: ${reason}`), { reason, command, ...extra });

	// wsCommands' error codes → MachineError
	const toError = (command, code) => {
		if (/^\d+$/.test(String(code))) {
			return machineError("rejected", command, { code: Number(code), detail: `${command}: error ${code}` });
		}
		const reason =
			{ "not sent": "not-sent", disconnected: "disconnected", timeout: "timeout", reset: "reset", flushed: "cancelled" }[code] ??
			"failed";
		return machineError(reason, command);
	};

	/** Operations still running, so stop() can end them. */
	const running = new Set();

	/**
	 * Make an Operation. start({accept, resolve, reject, ended}) does the work; it may be async,
	 * and a throw rejects the operation. Rejecting after accept() leaves .accepted resolved.
	 * ended resolves once the operation has settled either way (including stop() ending it);
	 * pass it to waitFor so its listener goes away.
	 */
	const operation = (name, start) => {
		let acceptOk;
		let acceptFail;
		const accepted = new Promise((res, rej) => {
			acceptOk = res;
			acceptFail = rej;
		});
		accepted.catch(() => {}); // most callers only await the operation itself
		let markEnded;
		const ended = new Promise((res) => {
			markEnded = res;
		});
		const done = new Promise((resolve, reject) => {
			const entry = {
				name,
				reject: (err) => {
					running.delete(entry);
					markEnded();
					acceptFail(err);
					reject(err);
				},
			};
			running.add(entry);
			const ctl = {
				accept: () => acceptOk(),
				resolve: (value) => {
					running.delete(entry);
					markEnded();
					acceptOk();
					resolve(value);
				},
				reject: entry.reject,
				ended,
			};
			(async () => start(ctl))().catch(ctl.reject);
		});
		done.accepted = accepted;
		return done;
	};

	/** An operation that fails at once (precondition), sending nothing. */
	const notReady = (name, detail) =>
		operation(name, ({ reject }) => reject(machineError("not-ready", name, { detail })));

	/**
	 * Send one line; resolves on ok (with the collected lines if collect), rejects with a
	 * MachineError. Quiet by default: the caller of the action reports failures, so wsCommands
	 * doesn't also post "Machine rejected" and grbl.js doesn't treat it as a fault.
	 */
	const sendLine = (line, { collect = false, quiet = true } = {}) =>
		new Promise((resolve, reject) => {
			const sent = wsCommands.send(line, {
				collect,
				quiet,
				onOk: (lines) => resolve(lines ?? []),
				onError: (code) => reject(toError(line, code)),
			});
			if (!sent) {
				reject(machineError("not-sent", line, { detail: `${line}: not sent (connection ${wsCommands.socketStatus()})` }));
			}
		});

	/** Send a realtime byte; rejects with not-sent if the socket is down. */
	const sendRealtime = (code, name) =>
		wsCommands.sendRealtime(code) ? Promise.resolve() : Promise.reject(machineError("not-sent", name));

	/**
	 * Resolve with a snapshot once predicate(snapshot) is true. Rejects with "failed" if
	 * failIf(snapshot) is true first, or "timeout" after timeoutMs (0 = never). Pass the
	 * operation's ended promise so the wait stops listening when stop() ends the operation.
	 */
	const waitFor = (predicate, { failIf = () => false, timeoutMs = 0, what = "condition", failDetail, ended } = {}) =>
		new Promise((resolve, reject) => {
			let timer = null;
			let off = () => {};
			const finish = () => {
				off();
				clearTimeout(timer);
			};
			const check = (s) => {
				if (predicate(s)) {
					finish();
					resolve(s);
				} else if (failIf(s)) {
					finish();
					reject(machineError("failed", what, { detail: failDetail ? failDetail(s) : `${what} failed` }));
				}
			};
			off = on("state", check);
			if (ended) {
				ended.then(finish);
			}
			if (timeoutMs) {
				timer = setTimeout(() => {
					finish();
					reject(machineError("timeout", what, { detail: `${what}: timed out` }));
				}, timeoutMs);
			}
			check(snapshot());
		});

	/**
	 * Start watching for a motion to finish; call before sending the motion line, because its
	 * "ok" and the status reports that follow can arrive together. wait(ended) then resolves
	 * once the machine is Idle again. A short move can finish between two status reports, so
	 * Idle counts once a moving state has been seen or two fresh reports have arrived (the 1 s
	 * status probe guarantees those come).
	 */
	const trackMotion = (what) => {
		const countAtStart = statusCount;
		let sawMoving = false;
		const offTrack = on("state", (s) => {
			if (MOVING_STATES.includes(s.grbl)) {
				sawMoving = true;
			}
		});
		return {
			stop: offTrack,
			wait: (ended) =>
				waitFor((s) => s.grbl === "Idle" && (sawMoving || statusCount - countAtStart >= 2), {
					failIf: (s) => s.grbl === "Alarm",
					what,
					failDetail: () => `${what}: machine alarmed`,
					ended,
				}).finally(offTrack),
		};
	};

	const stateName = (n) => Object.keys(MASLOW).find((k) => MASLOW[k] === n) ?? `state ${n}`;

	/**
	 * A Maslow belt operation: its "ok" only means it started. It is done when the Maslow state
	 * reaches `success` and the firmware is Idle again; `failure` states or an alarm fail it.
	 */
	const maslowOperation = (name, command, { start, success, failure = [] }) =>
		operation(name, async ({ accept, resolve, ended }) => {
			// Already in the success state (e.g. retract when retracted): only the start state
			// then shows the operation began, or a stale report would look like it had finished.
			const stateBefore = state.maslow;
			await sendLine(command);
			accept();
			// The firmware changes state before it answers "ok", and every status report carries
			// the state (MS). A report already on its way when the ok arrived can be from just
			// before the change, so a refusal (the state didn't move) is only concluded from the
			// second report after the ok. Ask for one now; the UI's 1 s probe brings the next.
			const countAtOk = statusCount;
			wsCommands.sendRealtime(0x3f);
			await waitFor((s) => s.maslow === start || (s.maslow === success && stateBefore !== success), {
				failIf: () => statusCount - countAtOk >= 2,
				failDetail: (s) => `${name} didn't start: the machine stayed in ${stateName(s.maslow)}`,
				timeoutMs: START_WAIT_MS,
				what: `${name} to start`,
				ended,
			});
			await waitFor((s) => s.maslow === success && s.grbl === "Idle", {
				failIf: (s) => failure.includes(s.maslow) || s.grbl === "Alarm",
				what: name,
				failDetail: (s) => `${name} failed: ${s.grbl === "Alarm" ? "machine alarmed" : `now ${stateName(s.maslow)}`}`,
				ended,
			});
			resolve();
		});

	/** An operation that is done when the firmware accepts its line. */
	const simpleOperation = (name, line) =>
		operation(name, async ({ resolve }) => {
			await sendLine(line);
			resolve();
		});

	const fmt = (n) => Number(n.toFixed(3)).toString();

	const axisWords = (target) =>
		["x", "y", "z"]
			.filter((a) => target[a] !== undefined)
			.map((a) => {
				if (!Number.isFinite(target[a])) {
					throw new TypeError(`machine: ${a} must be a number of mm, got ${target[a]}`);
				}
				return `${a.toUpperCase()}${fmt(target[a])}`;
			});

	// XY motion needs known belt lengths; Z alone doesn't (the existing jog rule).
	const xyNotReady = (target) =>
		(target.x !== undefined || target.y !== undefined) && state.maslow !== MASLOW.READY_TO_CUT;

	// ---------------------------------------------------------------- actions

	// Belts and calibration
	const retractBelts = () =>
		maslowOperation("retract belts", "$ALL", {
			start: MASLOW.RETRACTING,
			success: MASLOW.RETRACTED,
			// UNKNOWN: a belt wasn't zeroed because its encoder failed reads
			failure: [MASLOW.UNKNOWN],
		});
	const extendBelts = () =>
		maslowOperation("extend belts", "$EXT", {
			start: MASLOW.EXTENDING,
			success: MASLOW.EXTENDEDOUT,
			failure: [MASLOW.UNKNOWN],
		});
	/**
	 * Done extending: the user has attached all four belts. $EXTDONE ends Extend where the belts are,
	 * as reaching Maslow_Extend_Dist does (with Extend distance 0 it's the only way Extend ends but
	 * Stop). Done once the machine is EXTENDEDOUT and Idle, which also ends a running extendBelts().
	 */
	const doneExtending = () =>
		operation("done extending", async ({ accept, resolve, ended }) => {
			await sendLine("$EXTDONE").catch((err) => {
				// Refused while extending: every belt is still wound in, so none can be on its anchor
				throw err.code === 3 && state.maslow === MASLOW.EXTENDING
					? machineError("rejected", "$EXTDONE", { code: 3, detail: "done extending: no belt was out yet" })
					: err;
			});
			accept();
			// A report from just before the ok can still say EXTENDING
			await waitFor((s) => s.maslow === MASLOW.EXTENDEDOUT && s.grbl === "Idle", {
				failIf: (s) => s.grbl === "Alarm" || (s.maslow !== MASLOW.EXTENDING && s.maslow !== MASLOW.EXTENDEDOUT),
				what: "done extending",
				failDetail: (s) => `done extending failed: ${s.grbl === "Alarm" ? "machine alarmed" : `now ${stateName(s.maslow)}`}`,
				ended,
			});
			resolve();
		});
	const applyTension = () =>
		maslowOperation("apply tension", "$TKSLK", {
			start: MASLOW.TAKING_SLACK,
			success: MASLOW.READY_TO_CUT,
			// TENSIONED: the belts were measured but don't fit the saved anchors; EXTENDEDOUT: the
			// normal run failed otherwise; UNKNOWN: recovering belts from UNKNOWN failed
			failure: [MASLOW.TENSIONED, MASLOW.EXTENDEDOUT, MASLOW.UNKNOWN],
		});
	const calibrate = () =>
		maslowOperation("calibrate", "$CAL", {
			start: MASLOW.CALIBRATION_IN_PROGRESS,
			success: MASLOW.READY_TO_CUT,
			// UNKNOWN: stopped because a belt's encoder failed reads
			failure: [MASLOW.EXTENDEDOUT, MASLOW.UNKNOWN],
		});
	const releaseTension = () =>
		maslowOperation("release tension", "$CMP", { start: MASLOW.RELEASE_TENSION, success: MASLOW.EXTENDEDOUT });
	const setZStop = () => simpleOperation("set Z stop", "$SETZSTOP");
	const resetCalibration = () => simpleOperation("reset calibration", "$CALRESET");

	// Motion
	/** Relative jog by {x, y, z} mm at feed mm/min. Done when the jog has finished. */
	const jog = (delta, { feed } = {}) => {
		const words = axisWords(delta);
		if (!words.length) {
			throw new TypeError("machine.jog: no axis given");
		}
		if (!(feed > 0)) {
			throw new TypeError(`machine.jog: feed must be > 0 mm/min, got ${feed}`);
		}
		if (xyNotReady(delta)) {
			return notReady("jog", "Can't jog X/Y: belt lengths are unknown (machine not ready to cut)");
		}
		const line = `$J=G91 G21 F${fmt(feed)} ${words.join(" ")}`;
		return operation("jog", async ({ accept, resolve, ended }) => {
			const motion = trackMotion("jog");
			ended.then(motion.stop);
			await sendLine(line);
			accept();
			await motion.wait(ended);
			resolve();
		});
	};

	/** Stop the running jog (decelerates) and drop queued jogs. */
	const jogCancel = () =>
		operation("jog cancel", async ({ accept, resolve, ended }) => {
			await sendRealtime(wsCommands.JOG_CANCEL, "jog cancel");
			accept();
			await waitFor((s) => s.grbl !== "Jog", { what: "jog cancel", ended });
			resolve();
		});

	/**
	 * Move to {x, y, z} mm in work coordinates (machine coordinates with machineCoords), as a
	 * rapid (G0) or at feed mm/min (G1). Done when the move has finished.
	 */
	const moveTo = (target, { feed, machineCoords = false } = {}) => {
		const words = axisWords(target);
		if (!words.length) {
			throw new TypeError("machine.moveTo: no axis given");
		}
		if (xyNotReady(target)) {
			return notReady("move", "Can't move X/Y: belt lengths are unknown (machine not ready to cut)");
		}
		const motion = feed ? `G1 F${fmt(feed)}` : "G0";
		const line = `G90 G21 ${machineCoords ? "G53 " : ""}${motion} ${words.join(" ")}`;
		return operation("move", async ({ accept, resolve, ended }) => {
			const motion = trackMotion("move");
			ended.then(motion.stop);
			await sendLine(line);
			accept();
			await motion.wait(ended);
			resolve();
		});
	};

	/**
	 * Rapid (G0) through [{x, y}, ...] mm in work coordinates; Z doesn't move. Done when the
	 * machine has reached the last point. The lines go out one at a time, each after the one
	 * before is answered, so a stop leaves no moves waiting to run: the machine stays where it
	 * stopped. Accepted once the first move is.
	 */
	const tracePath = (points) => {
		if (!points.length) {
			throw new TypeError("machine.tracePath: no points");
		}
		const lines = points.map((p) => `G90 G21 G0 ${axisWords({ x: p.x, y: p.y }).join(" ")}`);
		if (state.maslow !== MASLOW.READY_TO_CUT) {
			return notReady("trace", "Can't trace: belt lengths are unknown (machine not ready to cut)");
		}
		const restoreInches = state.units === "inch"; // the moves switch to G21
		return operation("trace", async ({ accept, resolve, ended }) => {
			let over = false;
			ended.then(() => {
				over = true;
			});
			const motion = trackMotion("trace");
			ended.then(motion.stop);
			for (const [i, line] of lines.entries()) {
				if (over) {
					return;
				}
				await sendLine(line);
				if (i === 0) {
					accept();
				}
			}
			if (restoreInches && !over) {
				await sendLine("G20");
			}
			await motion.wait(ended);
			resolve();
		});
	};

	// Park position defaults, as the tablet UI uses when a Maslow_Park_* setting has no value
	const PARK_DEFAULTS = { x: 0, y: 0, z: 2 };

	/**
	 * Move to the park position from the Maslow_Park_X/Y/Z settings (mm): Z first, in work
	 * coordinates (that high above the Z zero), then X and Y in machine coordinates, as the tablet
	 * UI's Park button does. Reads the settings each time. Accepted when the Z move is; done when
	 * the machine is Idle at the park position.
	 */
	const park = () => {
		if (state.maslow !== MASLOW.READY_TO_CUT) {
			return notReady("park", "Can't park: belt lengths are unknown (machine not ready to cut)");
		}
		const restoreInches = state.units === "inch"; // the moves switch to G21
		return operation("park", async ({ accept, resolve, ended }) => {
			let over = false;
			ended.then(() => {
				over = true;
			});
			const pos = {};
			for (const axis of ["x", "y", "z"]) {
				const value = Number.parseFloat(await getSetting(`Maslow_Park_${axis.toUpperCase()}`));
				pos[axis] = Number.isFinite(value) ? value : PARK_DEFAULTS[axis];
			}
			if (over) {
				return;
			}
			const motion = trackMotion("park");
			ended.then(motion.stop);
			await sendLine(`G90 G21 G0 ${axisWords({ z: pos.z }).join(" ")}`);
			accept();
			if (over) {
				return;
			}
			await sendLine(`G90 G21 G53 G0 ${axisWords({ x: pos.x, y: pos.y }).join(" ")}`);
			if (restoreInches && !over) {
				await sendLine("G20");
			}
			await motion.wait(ended);
			resolve();
		});
	};

	/**
	 * Put the work origin (home, WPos 0) at machine position {x, y, z} mm; leave out an axis
	 * to keep its origin. Uses the MPos of the last status report, so the machine must be
	 * Idle. Done when the firmware accepts the G10.
	 */
	const setWorkZero = (machinePos) => {
		const words = axisWords(machinePos); // checks the numbers
		if (!words.length) {
			throw new TypeError("machine.setWorkZero: no axis given");
		}
		if (state.grbl !== "Idle" || !state.mpos) {
			return notReady("set home", "Can't set home while the machine is busy or its position is unknown");
		}
		// G10 L20 sets the current position's work coordinate: here mpos - origin
		const current = {};
		for (const a of ["x", "y", "z"]) {
			if (machinePos[a] !== undefined) {
				current[a] = state.mpos[a] - machinePos[a];
			}
		}
		const restoreInches = state.units === "inch"; // the G21 below switches to mm
		return operation("set home", async ({ resolve }) => {
			await sendLine(`G21 G10 L20 P0 ${axisWords(current).join(" ")}`);
			if (restoreInches) {
				await sendLine("G20");
			}
			resolve();
		});
	};

	// Spindle board (the Z controller)
	/**
	 * A spindle board command. The status report doesn't show the spindle board's state yet, so
	 * these are done when the firmware answers ok, which only means the board was sent the
	 * command, not that it has finished. When the report gains a spindle board field, wait for it
	 * here (as maslowOperation waits for MS) and these become done when the board has finished.
	 */
	const spindleBoardOperation = (name, line) => simpleOperation(name, line);

	/** Home the spindle board's Z: raise it until the top-of-travel beam breaks. */
	const homeSpindleZ = () => spindleBoardOperation("home spindle Z", "$Spindle/Home");
	/** Raise the Z until the tool clears the top-of-travel beam, to take the tool out. */
	const removeTool = () => spindleBoardOperation("remove tool", "$Spindle/RemoveTool");

	// Spindle on and off
	// The speed the tablet UI's Spindle On button asks for: the spindle board's top commanded speed.
	const SPINDLE_RPM = 12000;
	const spindleBusy = () => state.job || state.grbl !== "Idle";

	/**
	 * Turn the spindle on (M3 at rpm), as the tablet UI's Spindle On button does. Only when Idle with no job
	 * running: a job owns the spindle. Done when the firmware accepts the line; the status report's spindle
	 * speed (state.spindleSpeed) then shows it running. Stop turns it off.
	 */
	const spindleOn = (rpm = SPINDLE_RPM) => {
		if (!(Number.isFinite(rpm) && rpm > 0)) {
			throw new TypeError(`machine.spindleOn: rpm must be a positive number, got ${rpm}`);
		}
		if (spindleBusy()) {
			return notReady("spindle on", "Can't start the spindle while the machine is busy or a job is running");
		}
		return simpleOperation("spindle on", `M3 S${Math.round(rpm)}`);
	};
	/** Turn the spindle off (M5). Refused during a job: Stop ends the job and turns it off. */
	const spindleOff = () => {
		if (state.job) {
			return notReady("spindle off", "A job is running: press Stop to end it and turn the spindle off");
		}
		return simpleOperation("spindle off", "M5");
	};

	// Diagnostics
	// Belt states where nothing holds the belts tight, so a short pull on each motor can't move the sled
	const MOTOR_TEST_STATES = [MASLOW.UNKNOWN, MASLOW.RETRACTED, MASLOW.EXTENDEDOUT];
	/**
	 * The tablet UI's Test button ($TEST): for each arm the firmware runs the motor outward (paying the belt out)
	 * at full power until it draws current, for at most 100 ms, and checks its encoder and magnet. Only while
	 * Idle with the belts slack (Maslow state UNKNOWN, RETRACTED or EXTENDEDOUT). A missing motor or encoder
	 * latches an error that blocks motion until clearAlarm(). Resolves with
	 * {passed: [arm, ...], failed: [{arm, problem}, ...], lines} from the firmware's log lines.
	 */
	const testMotors = () => {
		if (state.job || state.grbl !== "Idle" || !MOTOR_TEST_STATES.includes(state.maslow)) {
			return notReady("motor test", "The motor test runs only while the machine is idle and the belts are slack (retracted, extended or unknown)");
		}
		return operation("motor test", async ({ resolve }) => {
			const lines = await sendLine("$TEST", { collect: true });
			const passed = [];
			const failed = [];
			for (const line of lines) {
				const ok = line.match(/All tests passed on (.+?)\]?$/);
				const bad = line.match(/(Motor not found|Encoder not found|Magnet not detected) on (.+?)\]?$/);
				if (ok) {
					passed.push(ok[1].trim());
				} else if (bad) {
					failed.push({ arm: bad[2].trim(), problem: bad[1] });
				}
			}
			resolve({ passed, failed, lines });
		});
	};

	// Stopping and pausing
	/** End any running operation now: 0x18, then $STOP (save; Z stays where it is). Done when $STOP is answered. */
	const stop = () => {
		for (const entry of [...running]) {
			entry.reject(machineError("reset", entry.name, { detail: `${entry.name}: stopped` }));
		}
		return operation("stop", ({ accept, resolve, reject }) => {
			const sent = wsCommands.stop({
				onOk: () => resolve(),
				onError: (code) => reject(toError("$STOP", code)),
			});
			if (!sent) {
				reject(machineError("not-sent", "stop", { detail: `stop: not sent (connection ${wsCommands.socketStatus()})` }));
				return;
			}
			accept();
		});
	};

	/** Feed hold a running program. Done when the hold has completed (Hold:0). */
	const pause = () => {
		if (state.grbl !== "Run") {
			return notReady("pause", `Nothing to pause (machine is ${state.grbl || "unknown"})`);
		}
		return operation("pause", async ({ accept, resolve, ended }) => {
			await sendRealtime(0x21, "pause");
			accept();
			await waitFor((s) => s.grbl === "Hold" && s.grblDetail === "0", {
				failIf: (s) => s.grbl === "Alarm",
				what: "pause",
				ended,
			});
			resolve();
		});
	};

	/** Resume from a hold. Done when the machine is running (or Idle, if nothing was left). */
	const resume = () => {
		if (state.grbl !== "Hold") {
			return notReady("resume", `Nothing to resume (machine is ${state.grbl || "unknown"})`);
		}
		return operation("resume", async ({ accept, resolve, ended }) => {
			await sendRealtime(0x7e, "resume");
			accept();
			await waitFor((s) => s.grbl === "Run" || s.grbl === "Idle", {
				failIf: (s) => s.grbl === "Alarm",
				what: "resume",
				ended,
			});
			resolve();
		});
	};

	/**
	 * Clear an alarm ($X). Done once the machine has left Alarm. If the cause is still there (an
	 * unrecognised board, say), the firmware keeps it in Alarm and this fails.
	 */
	const clearAlarm = () => {
		if (state.grbl !== "Alarm") {
			return notReady("clear alarm", `No alarm to clear (machine is ${state.grbl || "unknown"})`);
		}
		return operation("clear alarm", async ({ accept, resolve, ended }) => {
			await sendLine("$X");
			accept();
			// A report already on its way when the ok arrived can be from before the unlock, so
			// staying in Alarm is only concluded from the second report after the ok. Ask for one
			// now; the UI's 1 s probe brings the next.
			const countAtOk = statusCount;
			wsCommands.sendRealtime(0x3f);
			await waitFor((s) => s.grbl !== "Alarm" && statusCount > countAtOk, {
				failIf: (s) => s.grbl === "Alarm" && statusCount - countAtOk >= 2,
				failDetail: () => "The machine is still in alarm. The message log says why",
				timeoutMs: START_WAIT_MS,
				what: "clear alarm",
				ended,
			});
			resolve();
		});
	};

	// Settings and status
	/** Read a config value, e.g. getSetting("kinematics/MaslowKinematics/fixedZ") → "false". */
	const getSetting = (path) =>
		operation(`read ${path}`, async ({ resolve }) => {
			const prefix = `$/${path}=`.toLowerCase();
			const lines = await sendLine(`$/${path}`, { collect: true });
			const hit = lines.find((l) => l.toLowerCase().startsWith(prefix));
			if (!hit) {
				throw machineError("failed", `$/${path}`, { detail: `$/${path}: no value in the reply` });
			}
			resolve(hit.slice(prefix.length));
		});

	// Why the firmware refused a setting write, in plain words (firmware Error.h codes).
	const SETTING_REFUSALS = {
		2: "the value isn't valid for this setting (wrong format or length)",
		3: "the machine doesn't know this setting",
		8: "can't change settings while the machine is moving or busy. Wait until it's idle",
		80: "the number is out of range for this setting",
		81: "the value isn't valid for this setting",
		100: "the board couldn't store it",
		110: "not allowed (authentication failed)",
		120: "another connection is running a job. Wait until it has finished",
		152: "the machine refused the value as invalid (see the log for why)",
	};
	const SETTING_FAILURES = {
		"not-sent": "not connected to the machine",
		disconnected: "the connection dropped before the machine answered; refresh to see whether it was saved",
		timeout: "the machine didn't answer; refresh to see whether it was saved",
	};

	/** Send a setting write; a failure's detail says why in plain words. */
	const settingOperation = (name, line) =>
		operation(name, async ({ resolve }) => {
			try {
				await sendLine(line);
			} catch (err) {
				const why =
					err.reason === "rejected"
						? (SETTING_REFUSALS[err.code] ?? `the machine refused it (error ${err.code})`)
						: SETTING_FAILURES[err.reason];
				if (why) {
					err.detail = why;
					err.message = `${name}: ${why}`;
				}
				throw err;
			}
			resolve();
		});

	const hasLineBreak = (value) => /[\r\n]/.test(String(value));

	/** Set a config value (in memory; saveConfig() writes the config file). */
	const setSetting = (path, value) =>
		hasLineBreak(value)
			? notReady(`set ${path}`, "a value can't contain a line break")
			: settingOperation(`set ${path}`, `$/${path}=${value}`);

	/**
	 * Set a flash (NVS) setting by name, e.g. setFlashSetting("Sta/SSID", "My Network"). The
	 * firmware stores it at once; network settings take effect after a restart. The value runs
	 * to the end of the line, so spaces and backslashes arrive as typed; the firmware %-decodes
	 * these values, so a literal % is sent as %25.
	 */
	const setFlashSetting = (name, value) =>
		hasLineBreak(value)
			? notReady(`set ${name}`, "a value can't contain a line break")
			: settingOperation(`set ${name}`, `$${name}=${String(value).replaceAll("%", "%25")}`);

	/** Write the running config to the config file. */
	const saveConfig = () => settingOperation("save config", "$CO");

	/** Ask for a fresh status report (which carries the Maslow state), MINFO and G-code modes. */
	const refreshStatus = () =>
		operation("refresh status", async ({ resolve }) => {
			await sendRealtime(0x3f, "status");
			await Promise.all([sendLine("$MINFO"), sendLine("$G")]);
			resolve();
		});

	// Jobs
	// What the firmware logs when a line of a running file fails, before it abandons the job:
	// "[MSG:ERR: 20 (Unsupported or invalid g-code command) in SD at line 12]"
	const JOB_LINE_ERROR = /^\[MSG:ERR: (\d+) \((.*)\) in .+ at line (\d+)\]/;

	/**
	 * Run a G-code file from the SD card, e.g. runFile("/part.nc"). Accepted when the firmware
	 * has opened the file; done when the job has finished and the machine is Idle again. Fails
	 * on an alarm, or when the firmware rejects a line of the file (code is that error).
	 * pause(), resume() and stop() act on the running job.
	 */
	const runFile = (path) => {
		if (typeof path !== "string" || !path) {
			throw new TypeError(`machine.runFile: path must be a file path, got ${path}`);
		}
		const why = notReadyToCut();
		if (why) {
			return notReady("run file", `Can't run ${path}: ${why}`);
		}
		return jobOperation("run file", `$SD/Run=${path}`, path);
	};

	/** Why a job can't start now, as the next step to take, or "" when it can. */
	const notReadyToCut = () => {
		if (state.grbl === "Alarm") {
			return "the machine is in alarm. Clear the alarm first";
		}
		if (state.maslow === MASLOW.EXTENDEDOUT) {
			return "the belts need tension. Apply Tension first";
		}
		if (state.maslow !== MASLOW.READY_TO_CUT) {
			return "belt lengths are unknown (machine not ready to cut)";
		}
		return "";
	};

	/**
	 * Run an SD file from a line (1 = the first), as after a stop: the firmware reads the lines
	 * before it without moving, raises Z, restores the spindle, moves to where the line starts
	 * and plunges. Accepted once the firmware has done that and started the job; done like runFile.
	 */
	const resumeFile = (path, fromLine) => {
		if (typeof path !== "string" || !path) {
			throw new TypeError(`machine.resumeFile: path must be a file path, got ${path}`);
		}
		if (!Number.isInteger(fromLine) || fromLine < 1) {
			throw new TypeError(`machine.resumeFile: line must be a whole number from 1, got ${fromLine}`);
		}
		const why = notReadyToCut();
		if (why) {
			return notReady("resume file", `Can't resume ${path}: ${why}`);
		}
		return jobOperation("resume file", `$SD/RunFrom=${fromLine},${path}`, path);
	};

	/** Forget the stopped job (the STOPPED field goes away). Done when the firmware accepts it. */
	const discardStopped = () => simpleOperation("discard stopped job", "$SD/Discard");

	/** A running SD job started by line: accepted on its ok, done when the job has finished. */
	const jobOperation = (name, line, path) =>
		operation(name, async ({ accept, resolve, reject, ended }) => {
			// A job shows as the SD status field, or as Run/Hold while its lines execute.
			let sawJob = false;
			const offState = on("state", (s) => {
				if (s.job || s.grbl === "Run" || s.grbl === "Hold") {
					sawJob = true;
				}
			});
			const offLine = on("line", (msg) => {
				const m = JOB_LINE_ERROR.exec(msg);
				if (m) {
					reject(machineError("failed", line, { code: Number(m[1]), detail: `${path} line ${m[3]}: ${m[2]}` }));
				}
			});
			ended.then(() => {
				offState();
				offLine();
			});
			await sendLine(line);
			accept();
			// A very short file can finish between two status reports, so Idle with no job also
			// counts once two fresh reports have come after the ok (as in trackMotion).
			const countAtOk = statusCount;
			wsCommands.sendRealtime(0x3f);
			await waitFor((s) => s.grbl === "Idle" && !s.job && (sawJob || statusCount - countAtOk >= 2), {
				failIf: (s) => s.grbl === "Alarm",
				what: name,
				failDetail: () => `${path}: machine alarmed`,
				ended,
			});
			resolve();
		});

	// ---------------------------------------------------------------- SD card files

	// machine.files: the SD card, over HTTP (/upload, through http.js's queue), not the
	// WebSocket. These are plain Promises, not Operations: they don't move the machine, and
	// stop() leaves them alone. Paths are from the SD card root, e.g. "/jobs/part.nc".
	//
	// Each resolves with the listing of the directory the firmware sends back:
	//   { path, status, total, used, occupation, files: [{ name, size, isdir, datetime }] }
	// size is in bytes (null for a directory); status is the firmware's message ("Ok",
	// "part.nc deleted", ...). They reject with an Error { reason, command, code?, detail }:
	//   busy       another upload is in progress; nothing was sent
	//   rejected   HTTP error (code is the HTTP status)
	//   bad-reply  the reply wasn't a listing
	//   failed     the firmware answered, but said the action failed (status says why);
	//              err.listing is the directory as it now is

	const fileError = (reason, command, extra = {}) =>
		Object.assign(new Error(extra.detail ?? `${command}: ${reason}`), { reason, command, ...extra });

	// The firmware's status messages for a file action that didn't happen (WebUIServer.cpp)
	const FILE_ACTION_FAILED = /^(Cannot |Missing |Upload failed)/;

	const splitPath = (path) => {
		const i = path.lastIndexOf("/");
		return { dir: path.slice(0, i + 1) || "/", name: path.slice(i + 1) };
	};

	const parseListing = (text, command) => {
		let raw;
		try {
			raw = text.length ? JSON.parse(text) : { files: [] };
		} catch (e) {
			raw = null;
		}
		if (!raw || raw.status === undefined) {
			throw fileError("bad-reply", command, { detail: `${command}: unreadable reply` });
		}
		const files = (Array.isArray(raw.files) ? raw.files : []).map((f) => {
			const isdir = f.size === "-1";
			return { name: f.name, size: isdir ? null : Number(f.size), isdir, datetime: f.datetime };
		});
		const listing = {
			path: raw.path,
			status: raw.status,
			total: raw.total,
			used: raw.used,
			occupation: raw.occupation,
			files,
		};
		if (FILE_ACTION_FAILED.test(listing.status)) {
			throw fileError("failed", command, { detail: listing.status, listing });
		}
		return listing;
	};

	const httpError = (command, status, text) =>
		fileError("rejected", command, { code: status, detail: `${command}: HTTP ${status}${text ? ` ${text}` : ""}` });

	/** GET a /upload file action ({action, filename, newname}) in dir; resolves with the listing. */
	const fileAction = (command, dir, params = {}) =>
		new Promise((resolve, reject) => {
			SendGetHttp(
				buildHttpFileCmd({ path: dir, ...params }),
				(text) => {
					try {
						resolve(parseListing(text, command));
					} catch (err) {
						reject(err);
					}
				},
				(status, text) => reject(httpError(command, status, text)),
			);
		});

	// Ping checks are paused during uploads and deletes, which can take long enough to look
	// like a lost connection (socket.js).
	const withoutPing = async (work) => {
		if (typeof disablePingForUpload === "function") {
			disablePingForUpload();
		}
		try {
			return await work();
		} finally {
			if (typeof restorePingAfterUpload === "function") {
				restorePingAfterUpload();
			}
		}
	};

	const files = {
		/** List a directory, e.g. list("/") or list("/jobs/"). */
		list: (dir = "/") => fileAction(`list ${dir}`, dir),

		/**
		 * Upload one File (or several: a FileList or array) into dir. onProgress(event) gets the
		 * XHR upload progress events. Resolves with the listing of dir.
		 */
		upload: (dir, fileOrFiles, { onProgress } = {}) => {
			const list = fileOrFiles instanceof Blob ? [fileOrFiles] : [...fileOrFiles];
			const command = `upload ${list.map((f) => f.name).join(", ")}`;
			if (typeof http_communication_locked !== "undefined" && http_communication_locked) {
				return Promise.reject(fileError("busy", command, { detail: `${command}: another upload is in progress` }));
			}
			return withoutPing(
				() =>
					new Promise((resolve, reject) => {
						SendFileHttp(
							httpCmd.fileUpload,
							BuildFileUploadFormData(dir, list),
							onProgress,
							(text) => {
								try {
									resolve(parseListing(text, command));
								} catch (err) {
									reject(err);
								}
							},
							(status, text) => reject(httpError(command, status, text)),
						);
					}),
			);
		},

		/** Delete a file, or with {dir: true} a directory and everything in it. */
		delete: (path, { dir = false } = {}) => {
			const { dir: parent, name } = splitPath(path);
			return withoutPing(() =>
				fileAction(`delete ${path}`, parent, { action: dir ? "deletedir" : "delete", filename: name }),
			);
		},

		/** Rename a file or directory in place: rename("/jobs/a.nc", "b.nc"). */
		rename: (path, newName) => {
			const { dir, name } = splitPath(path);
			return fileAction(`rename ${path}`, dir, { action: "rename", filename: name, newname: newName });
		},

		/** Create a directory, e.g. createDir("/jobs/new"). */
		createDir: (path) => {
			const { dir, name } = splitPath(path);
			return fileAction(`create ${path}`, dir, { action: "createdir", filename: name });
		},
	};

	return {
		// state
		get state() {
			return snapshot();
		},
		on,
		handleLine,
		MASLOW,
		TOOL,
		// belts and calibration
		retractBelts,
		extendBelts,
		doneExtending,
		applyTension,
		calibrate,
		releaseTension,
		setZStop,
		resetCalibration,
		// motion
		jog,
		jogCancel,
		moveTo,
		tracePath,
		park,
		// work coordinates
		setWorkZero,
		// spindle board
		homeSpindleZ,
		removeTool,
		// spindle
		spindleOn,
		spindleOff,
		// diagnostics
		testMotors,
		// jobs and files
		runFile,
		resumeFile,
		discardStopped,
		files,
		// stopping
		stop,
		pause,
		resume,
		clearAlarm,
		// settings and status
		getSetting,
		setSetting,
		setFlashSetting,
		saveConfig,
		refreshStatus,
		// for building more actions and for tests
		waitFor,
		runningCount: () => running.size,
	};
})();

globalThis.machine = machine;
