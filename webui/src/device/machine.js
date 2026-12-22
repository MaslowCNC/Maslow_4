// The real machine, through Tristan's machine.js and wscommands.js (ESP3D-WEBUI/www/js), used as they are.
// It has the same interface as the simulator, getState(), subscribe(fn) and send(action, payload), and builds
// the same state shape from machine.state, so the screens don't change.
//
// Actions so far: Stop, the belt steps of Setup (retract, extend, apply tension, release tension, find
// anchors), running a file, Trace boundary, jogging, Set home XY, Set Z, Park, Clear error, the belt motor test, and
// on the Mini Reset Z, Remove tool and Spindle on / off. Each goes through a machine.js action, and its Operation is kept in state.op so the screens can
// show "starting", then nothing (done) or why it failed. The screen itself still comes from the machine's state, so
// every connection shows the same thing. On the Mini the tool steps and the spindle-fault screens follow the report's
// TS field (machine.state.tool); without it (the 4.1, or older firmware) the tool check can only be skipped.

import { stoppedResult } from "../flow/stop.js";
import { watchFindAnchors } from "../flow/findanchors.js";
import { restarted, jobFailed, holding, spindleFault, wrongEncoderTeeth, encoderTeethSaved } from "../flow/incidents.js";
import { encoderTeethCheck, TEETH_PATH, EXTEND_PATH } from "./encoderteeth.js";
import { readGcode, boundaryPath } from "../gcode/reader.js";
import { MACHINE_SETTINGS, settingError, BELT_PID_PATHS, parseBeltPidPreset, beltPidError, beltPidWrites } from "./settings.js";
import { parseSettingsList, valueError, espSetCommand, withValues } from "./settingslist.js";
import { FLASH_IDLE, flashActions, filesQuery, fileUrl, parentPath, parseFileList, statusFailed } from "./flashfiles.js";
import { TOOLS_IDLE, toolActions } from "./tools.js";
import { MACROS_IDLE, macroActions } from "./macros.js";
import { UPDATE_IDLE, updateActions, parseFwVersion, RELEASES_URL } from "./update.js";
import { NET_IDLE, parseNetSettings, parseNetStatus, parseApList, onFallbackHotspot, setCommand, netChanges } from "./network.js";

// What the firmware's close codes mean (WSChannel.h). For these the page shows a notice and doesn't reconnect.
const CLOSE_NOTICES = { 4001: "othertab", 4002: "toomany" };
const RECONNECT_MS = 3000;
const SETTINGS = {
  spoil: "Maslow_spoilboardThickness", stock: "Maslow_workThickness", extend: "Maslow_Extend_Dist"
};
// The frame's geometry under kinematics/MaslowKinematics, in this order (readSettings)
const FRAME_KEYS = ["tlX", "tlY", "trX", "trY", "blX", "blY", "brX", "brY", "tlZ", "trZ", "blZ", "brZ", "beltEndExtension", "armLength"];
// The board type [ESP800] reports (firmware BoardId), as the machine's name. The Unified Control Board is the Mini's.
const MACHINES = { maslow41: "Maslow 4.1", unified: "Maslow Mini", unified36v: "Maslow Mini 36 V" };

// UI action → machine.js action, for the actions this page sends so far
const ACTIONS = {
  retract: "retractBelts", extend: "extendBelts", doneExtending: "doneExtending", tension: "applyTension",
  release: "releaseTension", findAnchors: "calibrate",
  park: "park", clearError: "clearAlarm",
  rehomeZ: "homeSpindleZ", removeTool: "removeTool",
  spindleOn: "spindleOn", spindleOff: "spindleOff"
};
// The spindle board's actions, Mini only. Their Operation ends when the firmware answers ok, which only means the
// board was sent the command: it finishes 1 to 40 s later, and can fail (a tool removal that can't clear the beam).
// So the page says "sent", never "done"; the screens follow the report's tool state (TS) for the rest.
const SPINDLE_BOARD = ["rehomeZ", "removeTool"];
const NO_SPINDLE_BOARD = "This machine has no spindle board (the Maslow 4.1's Z is set by eye)";
// Mini-only actions: the spindle board's, and switching the spindle (the 4.1's config has no spindle to drive)
const MINI_ONLY = [...SPINDLE_BOARD, "spindleOn", "spindleOff"];
const NO_SPINDLE = "This machine's spindle isn't controlled by the board (the Maslow 4.1 has no spindle output)";
const isMini = (name) => /^Maslow Mini/.test(name || "");
// The report's TS field (machine.js TOOL) → the tool state the screens read (the simulator's names). 7, recovering
// from a spindle fault, and 1, Z needs homing, show as the spindle's state instead (spindleFrom).
const TOOL_STATES = { 1: "needsHoming", 2: "checking", 3: "loaded", 4: "none", 5: "loading", 6: "removing", 7: "checking" };
const TS_RECOVERING = 7, TS_NEEDS_HOMING = 1;

// The screens' tool fields from the report's TS (null without the field) and spindle speed. Recovering from a spindle
// fault (TS 7) and Z needing homing (TS 1) show as the spindle's state; otherwise the spindle is on while FS is above 0.
export function toolFields(ts, spindleSpeed) {
  return {
    toolSteps: ts != null && ts !== 0, toolCode: ts, tool: TOOL_STATES[ts] || "unknown",
    spindle: ts === TS_RECOVERING ? "recovering" : ts === TS_NEEDS_HOMING ? "recoveryFailed" : spindleSpeed > 0 ? "on" : "off"
  };
}
// The SD card's space from its listing (GET /upload): the firmware sends total and used already written out
// ("29.72 GB") and occupation as a whole percent. A card with no capacity (none in, or unreadable) gives null.
export function sdSpace(j) {
  const total = String(j?.total ?? "").trim(), used = String(j?.used ?? "").trim();
  if (!total || /^0(\.0+)? ?B$/i.test(total)) return null;
  const percent = Number(j.occupation);
  return { total, used, percent: Number.isFinite(percent) ? Math.max(0, Math.min(100, percent)) : null };
}

// The firmware finished (or gave up) recovering from a spindle fault: TS left 7
export const recoveryEnded = (before, ts) => before === TS_RECOVERING && ts != null && ts !== TS_RECOVERING;

// Apply tension couldn't recover the belt lengths after a restart, so only a full retract gets out of Unknown. The
// firmware says so in one of three [MSG:ERR] lines, all ending "full retract required" (Calibration.cpp,
// Maslow.cpp beltRecoveryPossible), after "<arm> encoder moved N counts since the belt positions were saved; <arm>
// belt length is unknown" for each belt that moved. Exact text: change both sides together.
const LOST_BELT = /^\[MSG:INFO: (TL|TR|BL|BR) encoder moved -?\d+ counts since the belt positions were saved/;
const NO_RECOVERY = /^\[MSG:ERR: Apply Tension: .*full retract required\]$/;
/** The belt a log line says was lost ("BL"), true when recovery gave up, or null for any other line */
export function recoveryLine(line) {
  const lost = LOST_BELT.exec(line);
  if (lost) return lost[1];
  return NO_RECOVERY.test(line) ? true : null;
}

// Setting Z from the measured stick-out isn't in the firmware yet: the measure step ends with the user setting Z
const NO_STICKOUT_Z = "Setting Z from the measured stick-out needs a firmware change";

// Jog speeds, as the current UI's defaults (prefDefs.js: xy_feedrate, z_feedrate)
const JOG_FEED = { xy: 2500, z: 300 };

const time = () => new Date().toTimeString().slice(0, 8);
const baseName = (path) => String(path || "").split("/").pop();
// The status report names a running file as /sd/<path>; the web server serves the SD card under /SD/
const sdUrl = (path) => `/SD/${String(path).replace(/^\/?sd\//i, "").replace(/^\//, "")}`;
const kb = (bytes) => (bytes == null ? "" : `${Math.max(1, Math.round(bytes / 1024))} KB`);

export function createMachine({ host = location.host } = {}) {
  const listeners = new Set();
  let m = null;            // Tristan's machine object, once loaded
  let ws = null;
  const anchors = watchFindAnchors();   // why Find anchors ended without new anchors: its result, s.result
  let s = {
    connected: false, linkOpen: false, everConnected: false, hotspot: false, connectId: 0, closed: null, readOnly: false,
    incident: null,          // something the user must acknowledge before the flow goes on (flow/incidents.js)
    op: null,                // { action, phase: "starting" | "running" | "failed", detail, maslowAt } for this page's last action
    beltsKnown: 0,           // how many belt lengths the machine knows (BL "?" = unknown)
    noRecover: null,         // Apply tension gave up recovering the belt lengths: { belts: ["BL", ...] }; a retract clears it
    lostBelts: [],           // belts the firmware said moved since they were saved, during this Apply tension
    toolSteps: false,        // the report carries the tool state (TS, Mini only); without it the tool check can only be skipped
    toolCode: null,          // the last TS value, to notice a spindle-fault recovery ending
    notYet: {                // actions this page can't send yet, and why; their buttons are disabled with the reason
      // Until [ESP800] says which machine this is; readMachine() then enables them on a Mini
      rehomeZ: "Waiting to learn which machine this is",
      removeTool: "Waiting to learn which machine this is",
      spindleOn: "Waiting to learn which machine this is",
      spindleOff: "Waiting to learn which machine this is",
      setZFromStickout: NO_STICKOUT_Z
    },
    machine: null,           // the machine's name from [ESP800], e.g. "Maslow Mini"; null until known
    fwVersion: null,         // the firmware version from [ESP800], e.g. "v1.28.0-exp.1"; null until known
    update: UPDATE_IDLE,     // check for updates, firmware update, system status (device/update.js)
    extendDist: null,        // Maslow_Extend_Dist, mm
    maslow: null, fluid: "", statusSeen: false,
    tool: "unknown", settingZ: false, zSetCount: 0, spindle: "off", error: null,   // tool: TOOL_STATES
    motorTest: null,         // the last belt motor test: { passed: [arm], failed: [{ arm, problem }] }
    job: null, lastJob: null, motion: null, result: null, restored: false,
    gcode: null,             // the chosen file, read: { file, status: "reading" | "ready" | "failed", detail?, ...readGcode() }
    workArea: { spoil: 0 }, stock: 0, anchorsSaved: true,
    settings: {},            // work area, park, scale, belt limits (device/settings.js); a key is missing until read
    beltPid: null,           // belt position control: { preset, p, i, v } (device/settings.js BELT_PID), null until read
    settingsList: { status: "idle" },   // Settings › Advanced's raw lists: { status, items, detail, save } (device/settingslist.js)
    frame: null,             // { tl, tr, bl, br: [x, y] mm, z: [tl, tr, bl, br], arm: beltEndExtension + armLength, vertical }
    belts: [0, 0, 0, 0], motorCurrent: null,
    pos: { x: 0, y: 0, z: 0 }, wco: { x: 0, y: 0, z: 0 },
    files: [], log: [], pending: null,
    sd: null,                // the SD card's space from its listing: { used, total, percent } (sdSpace), null until listed
    upload: null,            // this page's upload in progress: { file, loaded, total } bytes
    net: NET_IDLE,           // the network settings (device/network.js), read when Settings › Network or Device opens
    flash: FLASH_IDLE,       // the board's own files (device/flashfiles.js), read when Settings › Advanced › Files opens
    tools: TOOLS_IDLE,       // the tool library, /tools.json on the flash (device/tools.js), read on each connect
    macros: MACROS_IDLE      // the macros, /macros.json on the flash (device/macros.js), read on each connect
  };

  // Files read from the SD card through the G-code reader (gcode/reader.js), each fetched once: url → Promise of
  // readGcode()'s result. Job progress and Trace boundary share them. A failed read is forgotten so it can be retried.
  // onProgress(loaded, total) follows the download, for the activity indicator (total is 0 without a Content-Length).
  const readings = {};
  async function fetchText(url, onProgress) {
    const r = await fetch(url);
    if (!r.ok) throw new Error(`HTTP ${r.status}`);
    if (!onProgress || !r.body?.getReader) return r.text();
    const total = Number(r.headers.get("Content-Length")) || 0;
    const reader = r.body.getReader(), dec = new TextDecoder();
    let text = "", loaded = 0;
    for (;;) {
      const { done, value } = await reader.read();
      if (done) break;
      loaded += value.length;
      text += dec.decode(value, { stream: true });
      onProgress(loaded, total);
    }
    return text + dec.decode();
  }
  function readFile(path, onProgress) {
    const url = sdUrl(path);
    if (!readings[url]) {
      readings[url] = fetchText(url, onProgress).then(readGcode);
      readings[url].catch(() => { delete readings[url]; });
    }
    return readings[url];
  }

  // The file the user has chosen, read for the preview and Trace boundary. The UI sends chooseFile whenever its
  // choice changes; an upload has already put the file in readings, so choosing it needs no fetch.
  let chosen = null;
  function chooseFile(file) {
    chosen = file || null;
    if (!chosen) { set({ gcode: null }); return; }
    set({ gcode: { file, status: "reading" } });
    let shown = -1;   // the percent last shown, so a long read redraws the page once a percent, not once a chunk
    const progress = (loaded, total) => {
      const pct = total ? Math.floor(100 * loaded / total) : -1;
      if (chosen !== file || s.gcode?.status !== "reading" || pct === shown) return;
      shown = pct;
      set({ gcode: { file, status: "reading", loaded, total } });
    };
    readFile(file, progress).then(
      (r) => { if (chosen === file) set({ gcode: { file, status: "ready", ...r } }); },
      (e) => {
        if (chosen !== file) return;
        log(`Couldn't read ${file}: ${e.message}`);
        set({ gcode: { file, status: "failed", detail: e.message } });
      });
  }

  // Job progress: the report's SD percent is bytes read, not progress (issue 19), so progress is the running line
  // out of the file's line count. The file is read when its job first shows up (or earlier, for Trace boundary).
  const lines = {};   // file path → line count, or "?" while it's being counted
  function lineCount(path) {
    if (!path) return "?";
    if (lines[path] == null) {
      lines[path] = "?";
      readFile(path)
        .then(r => { lines[path] = r.lineCount; if (s.job) set({ job: { ...s.job, total: lines[path] } }); })
        .catch(e => { log(`Couldn't read ${baseName(path)} to count its lines: ${e.message}`); emit(); });
    }
    return lines[path];
  }

  // Trace boundary: the chosen file's extent as a closed rectangle, then back to the work position, through
  // machine.tracePath as the current UI does (toolpath-displayer.js, traceBoundary). Reading the file can take a
  // moment, so this returns an Operation of its own whose .accepted follows tracePath's. If Stop or another action
  // replaces this one while the file is read, nothing is sent.
  function traceFile(file) {
    const token = s.op;   // run() has just set it
    let accepted;
    const acceptedP = new Promise((resolve, reject) => { accepted = { resolve, reject }; });
    const notReady = (detail) => Object.assign(new Error(detail), { reason: "not-ready", detail });
    const done = (async () => {
      if (!file) throw notReady("Choose a file first");
      let job;
      try {
        job = await readFile(file);
      } catch (e) {
        throw notReady(`Couldn't read ${file}: ${e.message}`);
      }
      if (s.op !== token) throw Object.assign(new Error("stopped"), { reason: "reset" });
      if (!job.extent) throw notReady(`${file} has no cutting moves to trace`);
      const st = m.state;
      const w = st.wpos || (st.mpos && st.wco
        ? { x: st.mpos.x - st.wco.x, y: st.mpos.y - st.wco.y } : null);
      const op = m.tracePath(boundaryPath(job.extent, w));
      op.accepted.then(accepted.resolve, accepted.reject);
      return op;
    })();
    done.catch(accepted.reject);
    acceptedP.catch(() => {});
    return Object.assign(done, { accepted: acceptedP });
  }

  const emit = () => listeners.forEach(fn => fn(s));
  const set = (patch) => { s = { ...s, ...patch }; emit(); };
  const log = (line) => { s = { ...s, log: [...s.log, `${time()} ${line}`].slice(-200) }; };

  // machine.state → the shape the screens read (the simulator's)
  function fromMachine(ms) {
    const b = ms.belts || {};
    const alarm = ms.grbl === "Alarm";
    // A failure message belongs to the state it happened in: once the machine moves on, drop it
    const op = s.op?.phase === "failed" && ms.maslow !== s.op.maslowAt ? null : s.op;
    // Held with no job running and nothing of ours in progress: the user has to clear it with Stop
    let incident = s.incident;
    const ts = ms.tool;   // TS: the Mini's tool state, null without the field
    // A spindle fault holds the machine on purpose while the firmware ends the job: that's the recovery screen, not a hold
    if (ms.grbl === "Hold" && !ms.job && !op && !incident && ts !== TS_RECOVERING) incident = holding();
    if (incident?.kind === "holding" && ms.grbl !== "Hold") incident = null;
    // The firmware finished (or gave up) recovering from a spindle fault: say so, then the tool check runs again
    if (recoveryEnded(s.toolCode, ts) && !alarm) {
      incident = spindleFault(ms.stopped?.line, ts !== TS_NEEDS_HOMING);
    }
    return {
      incident, op, beltsKnown: [b.tl, b.tr, b.bl, b.br].filter(v => v != null).length,
      noRecover: [0, 5].includes(ms.maslow) ? s.noRecover : null,
      ...toolFields(ts, ms.spindleSpeed),
      maslow: ms.maslow, fluid: ms.grbl,
      pos: ms.mpos || s.pos, wco: ms.wco || s.wco,
      belts: [b.tl, b.tr, b.bl, b.br].map(v => v ?? 0),
      beltUnknown: [b.tl, b.tr, b.bl, b.br].map(v => v == null),
      motorCurrent: ms.motorCurrent,
      // Each belt's position error (BE, mm), TL, TR, BL, BR; null until reported. The job recorder keeps it
      beltError: b.etl == null ? null : [b.etl, b.etr, b.ebl, b.ebr],
      job: ms.job ? { file: baseName(ms.job.file), line: ms.job.line ?? 0, total: lineCount(ms.job.file), running: true } : null,
      lastJob: ms.stopped ? { file: ms.stopped.file, result: "stopped", line: ms.stopped.line } : null,
      error: alarm ? (s.error || { reason: "The machine is in Alarm" }) : null
    };
  }

  // Connected = the socket is open and the machine has been heard recently. linkOpen = the socket is open, heard
  // or not: Stop stays while it is (flow/stop.js, stopActs), since the machine may be moving and the 0x18 still reaches it.
  function health() {
    const h = globalThis.wsCommands ? globalThis.wsCommands.health() : "down";
    const connected = h === "ok" && s.statusSeen;
    const linkOpen = h !== "down";
    if (connected !== s.connected || linkOpen !== s.linkOpen) set({ connected, linkOpen, everConnected: s.everConnected || connected });
  }

  async function readSettings() {
    const read = (path) => m.getSetting(path).then(Number).catch(() => null);
    const [spoil, stock, extend] = await Promise.all(Object.values(SETTINGS).map(read));
    const keys = Object.keys(MACHINE_SETTINGS);
    const values = await Promise.all(keys.map((k) => read(MACHINE_SETTINGS[k].path)));
    const settings = Object.fromEntries(keys.flatMap((k, i) => (values[i] == null ? [] : [[k, values[i]]])));
    set({ workArea: { spoil: spoil ?? 0 }, stock: stock ?? 0, extendDist: extend, settings });
    await readBeltPid();
    await readFrame();
  }

  // The belt PID preset and gains. Firmware from before them doesn't have the items: then it stays null.
  async function readBeltPid() {
    const [preset, p, i, v] = await Promise.all(BELT_PID_PATHS.map((path) => m.getSetting(path).catch(() => null)));
    const n = (x) => (x == null || String(x).trim() === "" ? NaN : Number(x));
    const pid = { preset: parseBeltPidPreset(preset), p: n(p), i: n(i), v: n(v) };
    set({ beltPid: pid.preset == null || ![pid.p, pid.i, pid.v].every(Number.isFinite) ? null : pid });
  }

  // Set the belt PID (a preset, or Custom gains), write the config file, then read all four back: the firmware links
  // them, so a preset changes the gains and a gain changes the preset.
  async function saveBeltPid(want) {
    const bad = beltPidError(want);
    if (bad) { log(`Not sent: belt PID (${bad})`); emit(); return; }
    const writes = beltPidWrites(want, s.beltPid);
    if (!writes.length) return;
    try {
      for (const [path, value] of writes) await m.setSetting(path, value);
      await m.saveConfig();
      log(`Belt PID saved: ${writes.map(([path, value]) => `${path}=${value}`).join(", ")}`);
    } catch (err) {
      log(`Couldn't save the belt PID: ${err.detail || err.reason}`);
    }
    await readBeltPid();
  }

  // The anchors (the calibrated ones once Find anchors has run) and orientation, for the accuracy overlay. Read on
  // connect and again when a Find anchors run ends.
  async function readFrame() {
    const read = (path) => m.getSetting(path).then(Number).catch(() => null);
    const K = (n) => read(`kinematics/MaslowKinematics/${n}`);
    const v = await Promise.all(FRAME_KEYS.map(K));
    const vertical = await m.getSetting("Maslow_vertical").then((x) => /^(true|1)$/i.test(x.trim())).catch(() => false);
    if (v.some((x) => x == null)) { set({ frame: null }); return; }
    const [tlX, tlY, trX, trY, blX, blY, brX, brY, tlZ, trZ, blZ, brZ, ext, arm] = v;
    set({ frame: { tl: [tlX, tlY], tr: [trX, trY], bl: [blX, blY], br: [brX, brY], z: [tlZ, trZ, blZ, brZ], arm: ext + arm, vertical } });
  }

  // Which machine this is: [ESP800] reports the board ("board:unified"). Over HTTP, like the current UI.
  async function readMachine() {
    try {
      const r = await fetch(`/command?plain=${encodeURIComponent("[ESP800]")}`);
      const text = await r.text();
      const tag = text.match(/board:\s*([a-z0-9]+)/i)?.[1];
      const fwVersion = parseFwVersion(text);
      const machine = MACHINES[tag] || (tag ? `Unknown board (${tag})` : "Unknown machine");
      const notYet = { ...s.notYet };
      for (const a of MINI_ONLY) {
        if (isMini(machine)) delete notYet[a]; else notYet[a] = SPINDLE_BOARD.includes(a) ? NO_SPINDLE_BOARD : NO_SPINDLE;
      }
      set({ machine, notYet, fwVersion });
      update.updateConnected(fwVersion);   // the end of a restart after a firmware update
      checkEncoderTeeth(tag, s.connectId);
    } catch (e) {
      log(`Couldn't read which machine this is: ${e.message}`);
      emit();
    }
  }

  // A wrong encoderTeeth for this board (device/encoderteeth.js), checked once per connection once the board is known.
  // It's an incident; if another one is showing (a restart), it waits until that one is acknowledged.
  let queuedIncident = null;
  function raise(incident) {
    if (s.incident) queuedIncident = incident; else set({ incident });
  }
  async function checkEncoderTeeth(board, connectId) {
    try {
      const teeth = await m.getSetting(TEETH_PATH);
      if (!encoderTeethCheck(board, teeth)) return;
      const extend = await m.getSetting(EXTEND_PATH).catch(() => "");
      const c = encoderTeethCheck(board, teeth, extend);
      if (s.connectId !== connectId) return;   // a newer connection checks again
      log(`encoderTeeth is ${c.teeth}, but a ${c.machine} has ${c.expected}`);
      raise(wrongEncoderTeeth(c));
    } catch (err) {
      log(`Couldn't read encoderTeeth: ${err.detail || err.reason || err.message}`);
      emit();
    }
  }
  // The incident's Fix: the right teeth and the scaled Extend distance, then $CO. The machine uses them after a restart.
  async function fixEncoderTeeth() {
    const c = s.incident?.check;
    if (!c) return;
    try {
      await m.setSetting(TEETH_PATH, c.expected);
      if (c.newExtendDist) await m.setSetting(EXTEND_PATH, c.newExtendDist);
      await m.saveConfig();
      log(`encoderTeeth saved: ${c.expected}${c.newExtendDist ? `, Extend distance ${c.newExtendDist} mm` : ""}. Restart the machine to use it.`);
      set({ incident: encoderTeethSaved(c), ...(c.newExtendDist ? { extendDist: c.newExtendDist } : {}) });
    } catch (err) {
      const detail = err.detail || err.reason || err.message;
      log(`Couldn't save encoderTeeth: ${detail}`);
      set({ incident: encoderTeethSaved(c, detail) });
    }
  }

  // Save one Maslow setting and write the config file, as the current UI does
  async function saveSetting(path, value, label, patch) {
    try {
      await m.setSetting(path, value);
      await m.saveConfig();
      log(`${label} saved: ${value} mm`);
      set(patch);
    } catch (err) {
      log(`Couldn't save the ${label.toLowerCase()}: ${err.detail || err.reason}`);
      emit();
    }
  }

  // Save several machine settings (device/settings.js) and write the config file once, as the current UI's popups
  // do. Only the values that changed are sent; one that fails stops the rest.
  async function saveSettings(values, label) {
    const changed = Object.entries(values).filter(([k, v]) => s.settings[k] !== v);
    const bad = changed.map(([k, v]) => [k, settingError(k, v)]).find(([, e]) => e);
    if (bad) { log(`Not sent: ${label} (${bad[0]}: ${bad[1]})`); emit(); return; }
    if (!changed.length) return;
    const saved = {};
    try {
      for (const [k, v] of changed) {
        await m.setSetting(MACHINE_SETTINGS[k].path, v);
        saved[k] = v;
      }
      await m.saveConfig();
      log(`${label} saved: ${changed.map(([k, v]) => `${MACHINE_SETTINGS[k].path}=${v}`).join(", ")}`);
    } catch (err) {
      log(`Couldn't save the ${label.toLowerCase()}: ${err.detail || err.reason}`);
    }
    // What was set is in the machine's memory even if writing the file failed, so show it
    set({ settings: { ...s.settings, ...saved } });
  }

  // Settings › Advanced: every setting, from [ESP400] (about 40 KB, so only when the lists open or after a save)
  async function readSettingsList() {
    if (s.settingsList.status === "reading") return;
    set({ settingsList: { ...s.settingsList, status: "reading", detail: null } });
    try {
      set({ settingsList: { status: "ready", items: parseSettingsList(await esp("[ESP400]")), save: s.settingsList.save } });
    } catch (e) {
      log(`Couldn't read the settings list: ${e.message}`);
      set({ settingsList: { ...s.settingsList, status: "failed", detail: e.message } });
    }
  }

  // Save what changed, in order; one that fails stops the rest. A flash setting goes with [ESP401] (kept at once); a
  // config item with setSetting(), then one saveConfig() ($CO) writes maslow.yaml. Passwords aren't logged.
  async function saveSettingsList(changes) {
    const items = s.settingsList.items || [];
    const byPath = new Map(items.map((i) => [i.path, i]));
    const bad = changes.map((c) => [c.path, byPath.get(c.path) ? valueError(byPath.get(c.path), c.value) : "Unknown setting"]).find(([, e]) => e);
    const setSave = (save, saved = []) => set({ settingsList: { ...s.settingsList, items: withValues(s.settingsList.items || [], saved), save } });
    if (bad) { log(`Not sent: settings (${bad[0]}: ${bad[1]})`); setSave({ state: "failed", detail: `${bad[0]}: ${bad[1]}` }); return; }
    if (!changes.length) return;
    setSave({ state: "saving" });
    const saved = [];
    try {
      for (const c of changes) {
        const i = byPath.get(c.path);
        if (i.store === "flash") await esp(espSetCommand(i, c.value));
        else await m.setSetting(c.path, c.value);
        saved.push(c);
      }
      if (saved.some((c) => c.store === "config")) await m.saveConfig();
      log(`Settings saved: ${saved.map((c) => (byPath.get(c.path).secret ? c.path : `${c.path}=${c.value}`)).join(", ")}`);
      setSave({ state: "saved", restart: saved.some((c) => byPath.get(c.path).restart) }, saved);
    } catch (err) {
      const why = err.detail || err.reason || err.message;
      log(`Couldn't save ${changes[saved.length].path}: ${why}`);
      setSave({ state: "failed", detail: `${changes[saved.length].path}: ${why}` }, saved);
    }
    // Frame and belts shows some of the same settings: read them again if one of them changed
    if (saved.some((c) => byPath.get(c.path).friendly)) readSettings();
    // A belt PID item changes the others with it (a preset fills in its gains): show what the firmware did
    if (saved.some((c) => BELT_PID_PATHS.includes(c.path))) readSettingsList();
  }

  // The SD card listing, over HTTP like the current UI (GET /upload?path=/). Read-only.
  async function listFiles() {
    try {
      const r = await fetch(`/upload?path=${encodeURIComponent("/")}`);
      const j = await r.json();
      const files = (j.files || []).filter(f => f.size !== "-1").map(f => ({ name: f.name, size: kb(Number(f.size)) }));
      set({ files, sd: sdSpace(j) });
    } catch (e) {
      log(`Couldn't list the SD card: ${e.message}`);
      emit();
    }
  }

  // Delete a file from the SD card, over HTTP like the listing (GET /upload?path=/&action=delete&filename=…).
  // machine.files.delete() can't be used here: it calls the current UI's HTTP helpers (SendGetHttp), which this
  // page doesn't load. The answer is the new listing; its status says whether the delete worked.
  async function deleteFile(name) {
    try {
      const q = new URLSearchParams({ path: "/", action: "delete", filename: name });
      const r = await fetch(`/upload?${q}`);
      if (!r.ok) throw new Error(`HTTP ${r.status}`);
      const j = await r.json().catch(() => ({}));
      if (/fail|error|cannot/i.test(j.status || "")) throw new Error(j.status);
      log(`${name} deleted`);
    } catch (e) {
      log(`Couldn't delete ${name}: ${e.message}`);
    }
    await listFiles();
  }

  // The board's flash files (LittleFS), over the firmware's /files endpoint like the current UI's SPIFFSdlg.js. A file
  // is read with a plain GET of its path; in development the dev server forwards those under /flashfs, because the
  // page's own paths are Vite's.
  const FLASH_URL = import.meta.env.DEV ? "/flashfs" : "";
  async function filesAnswer(r) {
    if (!r.ok) throw new Error((await r.text().catch(() => "")).trim().slice(0, 120) || `HTTP ${r.status}`);
    return r.json();
  }
  const flashIo = {
    list: async (dir) => filesAnswer(await fetch(`/files?${filesQuery(dir)}`, { cache: "no-store" })),
    act: async (query) => filesAnswer(await fetch(`/files?${query}`, { cache: "no-store" })),
    // As BuildFileUploadFormData (files.js): the size first, so the board can check the whole file arrived
    async upload(path, content) {
      const blob = typeof content === "string" ? new Blob([content], { type: "text/plain" }) : content;
      const dir = parentPath(path);
      const form = new FormData();
      form.append("path", dir === "/" ? "/" : `${dir}/`);
      form.append(`${path}S`, String(blob.size));
      form.append("myfile[]", blob, path);
      return filesAnswer(await fetch(`/files?${filesQuery(dir)}`, { method: "POST", body: form }));
    },
    async read(path) {
      const r = await fetch(fileUrl(path, FLASH_URL), { cache: "no-store" });
      if (!r.ok) throw new Error(`HTTP ${r.status}`);
      return r.text();
    },
    download(path, name) {
      Object.assign(document.createElement("a"), { href: fileUrl(path, FLASH_URL), download: name }).click();
    }
  };
  const flash = flashActions({
    get: () => s.flash,
    set: (patch) => set({ flash: { ...s.flash, ...patch } }),
    log: (line) => { log(line); emit(); },
    lock: () => (!s.connected ? "Waiting for the device to answer." : s.readOnly ? "Another tab is driving the machine; this one can only look."
      : s.job ? "Not while a job runs." : s.motion || s.fluid === "Run" || s.fluid === "Jog" ? "Not while the machine moves." : null),
    io: flashIo
  });
  // The tool library is a flash file too, written the same way, under the same lock
  const tools = toolActions({
    get: () => s.tools,
    set: (patch) => set({ tools: { ...s.tools, ...patch } }),
    log: (line) => { log(line); emit(); },
    lock: () => (!s.connected ? "Waiting for the device to answer." : s.readOnly ? "Another tab is driving the machine; this one can only look."
      : s.job ? "Not while a job runs." : null),
    failed: (a) => (statusFailed(a?.status) ? a.status : null),
    io: flashIo
  });
  // The macros are a flash file too. Running one sends its lines through the command box's path (command), one at a
  // time; the jog pad also keeps them off whenever jogging is off.
  const macros = macroActions({
    get: () => s.macros,
    set: (patch) => set({ macros: { ...s.macros, ...patch } }),
    log: (line) => { log(line); emit(); },
    lock: () => (!s.connected ? "Waiting for the device to answer." : s.readOnly ? "Another tab is driving the machine; this one can only look."
      : s.job ? "Not while a job runs." : null),
    runLock: () => (!s.connected ? "Waiting for the device to answer." : s.readOnly ? "Another tab is driving the machine; this one can only look."
      : s.job ? "Not while a job runs." : s.motion || s.fluid === "Run" || s.fluid === "Jog" ? "Not while the machine moves." : null),
    failed: (a) => (statusFailed(a?.status) ? a.status : null),
    sendLine: (line) => command(line),
    io: flashIo
  });

  // Firmware update, check for updates and system status (device/update.js). GitHub and its mirror are reached from
  // this browser; the board only gets the files. A fetch that can't connect at all is "offline": the computer may be
  // on the machine's hotspot, which has no internet.
  async function web(url, opts) {
    let r;
    try {
      r = await fetch(url, { cache: "no-store", ...opts });
    } catch (e) {
      throw { offline: true, message: e.message };
    }
    if (r.status === 403 || r.status === 429) throw new Error(`GitHub refused (HTTP ${r.status}). It allows 60 checks an hour from one address: try again later.`);
    if (!r.ok) throw new Error(`HTTP ${r.status} from ${new URL(url).host}`);
    return r;
  }
  const update = updateActions({
    get: () => s.update,
    set: (patch) => set({ update: { ...s.update, ...patch } }),
    device: () => s,
    log: (line) => { log(line); emit(); },
    io: {
      releases: async () => (await web(RELEASES_URL, { headers: { Accept: "application/vnd.github+json" } })).json(),
      fetchJson: async (url) => (await web(url)).json(),
      async fetchBytes(url, onProgress) {
        const r = await web(url);
        const total = Number(r.headers.get("Content-Length")) || 0;
        if (!r.body?.getReader) return new Uint8Array(await r.arrayBuffer());
        const reader = r.body.getReader(), chunks = [];
        let loaded = 0;
        for (;;) {
          const { done, value } = await reader.read();
          if (done) break;
          chunks.push(value);
          loaded += value.length;
          if (total) onProgress(loaded, total);
        }
        const out = new Uint8Array(loaded);
        let at = 0;
        for (const c of chunks) { out.set(c, at); at += c.length; }
        return out;
      },
      // crypto.subtle only exists on https and localhost, so a page served by the board checks sizes only
      async sha256(bytes) {
        if (!globalThis.crypto?.subtle) return null;
        const h = new Uint8Array(await crypto.subtle.digest("SHA-256", bytes));
        return Array.from(h, (x) => x.toString(16).padStart(2, "0")).join("");
      },
      async uploadPage(blob) {
        const j = await flashIo.upload("/index.html.gz", blob);
        if (statusFailed(j?.status)) throw new Error(`The board didn't save the page: ${j.status}`);
      },
      // POST /updatefw, as the current UI's updatedlg.js. XMLHttpRequest, because fetch can't report upload progress.
      // The board answers {"status":"3"} once the image is written and verified, then restarts.
      uploadFirmware: (blob, onProgress) => new Promise((resolve, reject) => {
        const form = new FormData();
        form.append("path", "/");
        form.append("/firmware.binS", String(blob.size));
        form.append("myfile[]", blob, "/firmware.bin");
        const x = new XMLHttpRequest();
        x.open("POST", "/updatefw");
        x.upload.onprogress = (e) => { if (e.lengthComputable) onProgress(e.loaded, e.total); };
        x.onload = () => {
          let status = null;
          try { status = JSON.parse(x.responseText).status; } catch { /* not JSON */ }
          if (x.status === 200 && String(status) === "3") resolve();
          else reject(new Error(x.status !== 200 ? `The board refused the firmware (HTTP ${x.status}: ${x.responseText.trim().slice(0, 120)})`
            : "The board couldn't write the firmware. It keeps running the old one."));
        };
        x.onerror = () => reject(new Error("The connection to the board dropped during the upload. It keeps running the old firmware unless it restarts."));
        x.send(form);
      }),
      async status() {
        const [esp420, wifi, list] = await Promise.all([esp("[ESP420]"), esp("$wifi/status").catch(() => ""),
          flashIo.list("/").then(parseFileList).catch(() => null)]);
        return { esp420, wifi, flash: list && { total: list.total, free: list.free } };
      }
    }
  });

  // An [ESP…] command over HTTP, as the current UI sends them. The answer is the body; the board answers 200 even
  // when the command fails, with error:N or a message in the body.
  async function esp(text) {
    const r = await fetch(`/command?plain=${encodeURIComponent(text)}`);
    const body = await r.text();
    if (!r.ok) throw new Error(body.trim() || `HTTP ${r.status}`);
    const bad = body.match(/error:\s*\d+|Parameter must[^\n]*|Invalid[^\n]*/i);
    if (bad) throw new Error(bad[0].trim());
    return body;
  }
  const setNet = (patch) => set({ net: { ...s.net, ...patch } });

  // The network settings and where the board is now: [ESP400] (flash settings, JSON) and [ESP420] (status)
  async function readNetwork() {
    if (s.net.read === "reading") return;
    setNet({ read: "reading", detail: null });
    try {
      const [list, text] = await Promise.all([esp("[ESP400]"), esp("[ESP420]")]);
      const settings = parseNetSettings(list), status = parseNetStatus(text);
      set({ net: { ...s.net, read: "ready", settings, status }, hotspot: onFallbackHotspot(status, settings) });
    } catch (e) {
      log(`Couldn't read the network settings: ${e.message}`);
      setNet({ read: "failed", detail: e.message });
    }
  }

  // On each connect: is the board on its hotspot because it couldn't join WiFi (first boot, or a network it can't
  // reach)? Then the page asks for a network first. [ESP420] is small; the settings ([ESP400], about 40 KB) are only
  // read when the hotspot is up, to tell a fallback from "Hotspot only".
  async function checkHotspot() {
    try {
      const status = parseNetStatus(await esp("[ESP420]"));
      if (!onFallbackHotspot(status, null)) { set({ net: { ...s.net, status }, hotspot: false }); return; }
      await readNetwork();
    } catch (e) {
      log(`Couldn't read the network status: ${e.message}`);
      emit();
    }
  }

  // The WiFi networks the board can see ([ESP410]). The scan takes a few seconds; the board stays connected.
  async function scanNetworks() {
    if (s.net.scan?.state === "scanning") return;
    setNet({ scan: { state: "scanning", list: s.net.scan?.list || [] } });
    try {
      setNet({ scan: { state: "done", list: parseApList(await esp("[ESP410]")) } });
    } catch (e) {
      log(`Couldn't scan for WiFi networks: ${e.message}`);
      setNet({ scan: { state: "failed", list: [], detail: e.message } });
    }
  }

  // Save what changed, one [ESP401] each, in order; one that fails stops the rest. Saved to flash at once, used
  // after a restart. Passwords aren't logged.
  async function saveNetwork(form) {
    const current = s.net.settings || {};
    const { changes, error } = netChanges(form, current);
    if (error) { log(`Not sent: network settings (${error})`); setNet({ save: { state: "failed", detail: error } }); return; }
    if (!changes.length) return;
    setNet({ save: { state: "saving" } });
    const saved = {};
    try {
      for (const [k, v] of changes) {
        await esp(setCommand(k, v));
        saved[k] = v;
      }
      log(`Network settings saved: ${changes.map(([k]) => k).join(", ")}. They take effect after a restart.`);
      setNet({ save: { state: "saved" } });
    } catch (e) {
      log(`Couldn't save the network settings: ${e.message}`);
      setNet({ save: { state: "failed", detail: e.message } });
    }
    const { password, apPassword, ...shown } = saved;
    if (Object.keys(saved).length) {
      // Hotspot only, saved while on the hotspot, ends the WiFi setup screen now: nothing changes at the restart
      const settings = { ...current, ...shown };
      set({ net: { ...s.net, settings, restartNeeded: true }, hotspot: onFallbackHotspot(s.net.status, settings) });
    }
  }

  // Restart the board ([ESP444]RESTART). The socket drops; the page reconnects on its own when the board is back.
  async function reboot() {
    log("Restarting the board");
    set({ net: { ...s.net, restartNeeded: false, save: null } });
    try {
      await esp("[ESP444]RESTART");
    } catch (e) {
      // The board may drop the request as it restarts; only a clear refusal is worth reporting
      if (/error|Parameter/i.test(e.message)) { log(`Couldn't restart: ${e.message}`); emit(); }
    }
  }

  // A line the user typed in the command box, sent as typed: the current UI's Commands panel (commands.js). It's
  // the user's own command, so there's no machine.js action for it; it goes through wsCommands like every line,
  // one at a time. The machine's output lines show in the log as they arrive (onData), then ok or error:N.
  // [ESP…] commands go over HTTP, as everywhere else; ?, ! and ~ are realtime bytes that get no ok.
  const REALTIME = { "?": 0x3f, "!": 0x21, "~": 0x7e };
  // Resolves null on ok, or why the line failed (a macro stops there).
  async function command(line) {
    const text = String(line || "").trim();
    if (!text) return null;
    log(`> ${text}`);
    emit();
    if (/^\[ESP\d+\]/i.test(text)) {
      try {
        const r = await fetch(`/command?plain=${encodeURIComponent(text)}`);
        const body = (await r.text()).trim();
        for (const l of body.split(/\r?\n/).filter(Boolean)) log(l);
        if (!r.ok) log(`HTTP ${r.status}`);
        emit();
        return r.ok ? null : `HTTP ${r.status}`;
      } catch (e) {
        log(`Couldn't send ${text}: ${e.message}`);
        emit();
        return e.message;
      }
    }
    const ws = globalThis.wsCommands;
    return new Promise((done) => {
      const fail = (why) => { log(why); emit(); done(why); };
      const sent = REALTIME[text] != null ? ws.sendRealtime(REALTIME[text]) !== false
        : ws.send(text, {
          quiet: true,   // its error is logged here, once
          onOk: () => { log("ok"); emit(); done(null); },
          onError: (why) => fail(/^\d+$/.test(why) ? `error:${why}` : `No answer to ${text} (${why})`)
        });
      if (!sent) fail(`Not sent: ${text} (not connected)`);
      else if (REALTIME[text] != null) done(null);
    });
  }

  // Split what the socket sends into lines and hand each to Tristan's files, as socket.js does
  let partial = "";
  const decoder = new TextDecoder();
  function onData(data) {
    partial += typeof data === "string" ? data : decoder.decode(data, { stream: true });
    const lines = partial.split("\n");
    partial = lines.pop();
    for (const raw of lines) {
      const line = raw.replace(/\r$/, "").trim();
      if (!line) continue;
      globalThis.wsCommands.handleLine(line);
      m.handleLine(line);
      if (line.startsWith("<")) {
        if (!s.statusSeen) { s = { ...s, statusSeen: true }; checkRestart(); }
      } else if (line !== "ok" && line !== "PING") {
        if (line.startsWith("ALARM:") || line.startsWith("[MSG:ERR:")) s = { ...s, error: { reason: line } };
        s = { ...s, result: anchors.line(line, s.maslow, s.result) };
        const rec = recoveryLine(line);
        if (typeof rec === "string") s = { ...s, lostBelts: [...new Set([...s.lostBelts, rec])] };
        else if (rec) s = { ...s, noRecover: { belts: s.lostBelts }, lostBelts: [] };
        log(line);
      }
    }
    health();
    emit();
  }

  // A restart happened if the machine comes back in an earlier setup state than it was in when the connection
  // dropped: a boot restores RETRACTED or EXTENDEDOUT at best, never tension or a running step.
  let beforeDrop = null;   // Maslow state when the socket last closed
  const TENSIONED_OR_BUSY = [1, 3, 5, 6, 7, 8, 10];
  function checkRestart() {
    const after = m.state.maslow;
    if (beforeDrop != null && TENSIONED_OR_BUSY.includes(beforeDrop) && [0, 2, 4].includes(after) && after !== beforeDrop) {
      if (s.incident) queuedIncident = s.incident;   // the encoderTeeth warning can arrive first: it shows next
      s = { ...s, incident: restarted(beforeDrop, after), op: null };
      log(`The machine restarted: it was in state ${beforeDrop}, now ${after}`);
    }
    beforeDrop = null;
  }

  function connect() {
    if (ws) { ws.onopen = ws.onclose = ws.onmessage = ws.onerror = null; try { ws.close(); } catch (e) { /* already closed */ } }
    set({ closed: null });
    // The firmware's socket is at "/" (WebUIServer.cpp). In development Vite's own reload socket uses "/", so the
    // page asks for /ws and the dev server forwards it to the machine's "/".
    ws = new WebSocket(`ws://${host}${import.meta.env.DEV ? "/ws" : "/"}`, ["arduino"]);
    ws.binaryType = "arraybuffer";
    globalThis.ws_source = ws;   // wscommands.js sends on this
    ws.onopen = () => {
      globalThis.wsCommands.reset();   // a new socket is a new firmware channel
      // The encoderTeeth warning belongs to its connection: this one checks again (readMachine)
      queuedIncident = null;
      const teethIncident = /^encoderTeeth/.test(s.incident?.kind || "");
      s = { ...s, statusSeen: false, connectId: s.connectId + 1, ...(teethIncident ? { incident: null } : {}) };
      log("Connected");
      emit();
      // What the current UI asks for on every new socket (tablet.js, requestMachineState)
      globalThis.wsCommands.send("$Report/Interval=50", { quiet: true });
      globalThis.wsCommands.sendRealtime(0x3f);
      globalThis.wsCommands.send("$G", { quiet: true });
      readSettings();
      readMachine();
      checkHotspot();
      listFiles();
      tools.readTools();
      macros.readMacros();
    };
    ws.onmessage = (e) => onData(e.data);
    ws.onclose = (e) => {
      if (s.statusSeen && s.maslow != null) beforeDrop = s.maslow;
      log(`Disconnected (${e.code}${e.reason ? `: ${e.reason}` : ""})`);
      const notice = CLOSE_NOTICES[e.code];
      set({ connected: false, linkOpen: false, statusSeen: false, closed: notice || null });
      if (!notice) setTimeout(connect, RECONNECT_MS);
    };
  }

  async function start() {
    // Their files publish wsCommands and machine on globalThis and read a few globals; addMessage is where
    // wscommands.js reports problems such as "No reply ... carrying on".
    globalThis.addMessage = (text) => { log(text); emit(); };
    await import("../../../ESP3D-WEBUI/www/js/wscommands.js");
    await import("../../../ESP3D-WEBUI/www/js/machine.js");
    m = globalThis.machine;
    m.on("state", (ms) => {
      const before = s.maslow, next = fromMachine(ms);
      set({ ...next, result: anchors.state(before, next.maslow, s.result) });
      if (before === 6 && s.maslow !== 6) readFrame();   // 6: CALIBRATION_IN_PROGRESS
    });
    setInterval(health, 1000);
    connect();
  }

  // A form POST that reports its upload's progress: XMLHttpRequest, because fetch can't
  const postForm = (url, form, onProgress) => new Promise((resolve, reject) => {
    const x = new XMLHttpRequest();
    x.open("POST", url);
    x.upload.onprogress = (e) => { if (e.lengthComputable && e.total) onProgress(e.loaded, e.total); };
    x.onload = () => resolve({ ok: x.status >= 200 && x.status < 300, status: x.status });
    x.onerror = () => reject(new Error("the connection to the board dropped"));
    x.send(form);
  });

  // Put a file on the SD card, the way the current UI does (POST /upload), and read it for the preview from this copy, so
  // the preview has it without fetching it back from the card. Resolves with { name, path }; rejects with
  // { reason, detail } (the Abundance receiver passes them on).
  async function putFile(f) {
    const url = sdUrl(f.name);
    const reading = f.text().then(readGcode);
    reading.catch(() => {});
    const form = new FormData();
    form.append("path", "/");
    form.append(`/${f.name}S`, String(f.size));
    form.append("myfile[]", f, `/${f.name}`);
    log(`Uploading ${f.name}`);
    set({ upload: { file: f.name, loaded: 0, total: f.size } });
    let r, shown = -1;
    try {
      r = await postForm("/upload", form, (loaded, total) => {
        const pct = Math.floor(100 * loaded / total);
        if (pct !== shown) { shown = pct; set({ upload: { file: f.name, loaded, total } }); }
      });
    } catch (e) {
      log(`Upload of ${f.name} failed: ${e.message}`);
      set({ upload: null });
      throw { reason: "failed", detail: e.message };
    }
    set({ upload: null });
    if (!r.ok) {
      log(`Upload of ${f.name} failed: HTTP ${r.status}`);
      emit();
      throw { reason: "rejected", detail: `The machine refused the upload (HTTP ${r.status})` };
    }
    log(`${f.name} uploaded`);
    readings[url] = reading;   // replaces any older file of the same name
    delete lines[`/${f.name}`];
    delete lines[`/sd/${f.name}`];
    if (chosen === f.name) chooseFile(f.name);   // the same name uploaded again: show the new one
    await listFiles();
    return { name: f.name, path: `/${f.name}` };
  }

  // Upload a file the user picks. Resolves with its name once it's on the card, or null if the user cancels or it fails.
  function uploadFile() {
    return new Promise((resolve) => {
      const input = Object.assign(document.createElement("input"), { type: "file", accept: ".nc,.gcode,.gc,.ngc,.tap,.txt" });
      input.onchange = () => {
        const f = input.files[0];
        if (!f) return resolve(null);
        putFile(f).then((u) => resolve(u.name), () => resolve(null));
      };
      input.click();
    });
  }

  const setStock = (stock) => saveSetting(SETTINGS.stock, stock, "Stock thickness", { stock });

  // Run a machine.js action and follow its Operation in state.op. start() returns the Operation.
  function run(action, start) {
    s = { ...s, op: { action, phase: "starting", maslowAt: s.maslow }, result: null };   // a new action replaces the last result
    const sentAt = Date.now();
    log(`${action}: sent`);
    emit();
    const op = typeof start === "string" ? m[start]() : start();
    const mine = () => s.op?.action === action;   // a later action replaces this one
    op.accepted.then(() => { if (mine() && s.op.phase === "starting") set({ op: { ...s.op, phase: "running" } }); }, () => {});
    op.then(
      () => {
        log(SPINDLE_BOARD.includes(action) ? `${action}: sent to the spindle board` : `${action}: done`);
        if (mine()) set({ op: null }); else emit();
      },
      (err) => {
        // Ended by our own Stop: not a failure
        if (err.reason === "reset") { if (mine()) set({ op: null }); return; }
        let detail = err.detail || err.reason;
        log(`${action}: ${detail}`);
        if (action === "findAnchors") {
          // Once it had started, its result says why it ended, here as on every other page
          if (s.result?.step === "anchors") { if (mine()) set({ op: null }); else emit(); return; }
          detail = anchors.recent(sentAt) || detail;   // refused: the firmware's reason
        }
        // A job that ended on an error is an incident to acknowledge, not just a message
        if ((action === "run" || action === "continueJob") && err.reason === "failed") {
          set({ op: null, incident: jobFailed(detail, m.state.stopped?.line) });
          return;
        }
        if (mine()) set({ op: { action, phase: "failed", detail, maslowAt: s.maslow } }); else emit();
      });
  }

  function send(action, payload = {}) {
    if (action === "connect") { if (!m) start(); return; }
    if (action === "reconnect") { connect(); return; }
    if (action === "chooseFile") { chooseFile(payload.file); return; }   // reads over HTTP; doesn't need the socket
    // The network settings and restarting are HTTP too
    if (action === "readNetwork") { readNetwork(); return; }
    if (action === "scanNetworks") { scanNetworks(); return; }
    if (action === "saveNetwork") { saveNetwork(payload); return; }
    if (action === "reboot") { reboot(); return; }
    // Firmware update and system status are HTTP too; an install is refused in updateActions while it isn't safe
    if (update[action]) return update[action](payload);
    // The board's files are HTTP too; changes are refused in flashActions while a job runs or nothing answers
    if (flash[action]) return flash[action](payload);
    if (tools[action]) return tools[action](payload);
    if (macros[action]) return macros[action](payload);
    if (!m) return;
    if (action === "command") { command(payload.line); return; }
    if (action === "run") { run("run", () => m.runFile(`/${payload.file}`)); return; }
    if (action === "continueJob") {
      const st = m.state.stopped;
      if (st) run("continueJob", () => m.resumeFile(st.file, payload.line ?? st.line));
      return;
    }
    if (action === "discardStopped") { run("discardStopped", () => m.discardStopped()); return; }
    if (action === "trace") { run("trace", () => traceFile(payload.file)); return; }
    if (action === "uploadFile") return uploadFile();
    if (action === "receiveFile") return putFile(payload.file);   // a file from Abundance (device/jobreceiver.js)
    if (action === "deleteFile") { deleteFile(payload.name); return; }
    if (action === "ackIncident") { set({ incident: queuedIncident }); queuedIncident = null; return; }
    if (action === "fixEncoderTeeth") { fixEncoderTeeth(); return; }
    if (action === "setStock") { setStock(payload.stock); return; }
    if (action === "setSpoilboard") { saveSetting(SETTINGS.spoil, payload.mm, "Spoil board thickness", { workArea: { ...s.workArea, spoil: payload.mm } }); return; }
    if (action === "setSettings") { saveSettings(payload.values || {}, payload.label || "Settings"); return; }
    if (action === "setBeltPid") { saveBeltPid(payload); return; }
    if (action === "readSettingsList") { readSettingsList(); return; }
    if (action === "saveSettingsList") { saveSettingsList(payload.changes || []); return; }
    if (action === "setExtendDist") {
      saveSetting(SETTINGS.extend, payload.mm, "Extend distance", { extendDist: payload.mm });
      return;
    }
    if (action === "jog") {
      const delta = Object.fromEntries([["x", payload.dx], ["y", payload.dy], ["z", payload.dz]].filter(([, v]) => v));
      if (!Object.keys(delta).length) return;
      const feed = delta.x || delta.y ? JOG_FEED.xy : JOG_FEED.z;
      const op = m.jog(delta, { feed });
      op.catch(err => { if (err.reason !== "reset") { log(`Jog: ${err.detail || err.reason}`); emit(); } });
      return;
    }
    // Z to its home, work Z 0 (G0, #1157). The firmware allows it in any Maslow state: the belt position-error stop
    // only runs in Ready to cut. The jog pad locks it like the jog buttons.
    if (action === "zToWork") {
      const op = m.moveTo({ z: 0 });
      op.catch(err => { if (err.reason !== "reset") { log(`Move Z to work Z 0: ${err.detail || err.reason}`); emit(); } });
      return;
    }
    if (action === "stop") {
      macros.abortMacro();
      // Stop during Extend or Find Anchors ends in EXTENDEDOUT with the belt lengths kept: say it was stopped, not finished
      s = { ...s, op: null, result: stoppedResult(s.maslow) || s.result };
      m.stop().catch(err => { log(`Stop: ${err.detail || err.reason}`); emit(); });
      return;
    }
    if (s.notYet[action]) { log(`Not sent: ${action} (${s.notYet[action]})`); emit(); return; }
    // Set home XY / Set Z: the work origin where the machine is now, through Tristan's setWorkZero
    // Reset home is X and Y only: work Z belongs to the Set Z step
    if (action === "resetHome") { run(action, () => m.setWorkZero({ x: 0, y: 0 })); return; }
    if (action === "setHomeXY" || action === "setZ") {
      const p = m.state.mpos;
      if (!p) { log(`Not sent: ${action} (the machine's position isn't known yet)`); emit(); return; }
      // payload: the new home in machine coordinates ({x, y} or {z}); without one, here
      const q = payload || {};
      run(action, () => m.setWorkZero(action === "setZ" ? { z: q.z ?? p.z } : { x: q.x ?? p.x, y: q.y ?? p.y }));
      return;
    }
    // The Set Z helper: work Z 0 at machine Z payload.z (the work surface), then lower the bit there, so it ends
    // touching the work with work Z 0. The move only starts once the offset is set.
    if (action === "lowerToWork") {
      run(action, () => {
        const first = m.setWorkZero({ z: payload.z });
        const op = (async () => { await first; await m.moveTo({ z: payload.z }, { machineCoords: true, feed: JOG_FEED.z }); })();
        op.accepted = first.accepted;
        return op;
      });
      return;
    }
    // Belt motor test ($TEST): the result comes back in the firmware's log lines, kept in state.motorTest
    if (action === "motorTest") {
      set({ motorTest: null });
      run("motorTest", () => {
        const op = m.testMotors();
        op.then((r) => {
          const bad = r.failed.map((f) => `${f.problem} on ${f.arm}`);
          log(bad.length ? `Motor test: ${bad.join("; ")}` : `Motor test: all ${r.passed.length} arms passed`);
          set({ motorTest: { passed: r.passed, failed: r.failed } });
        }, () => {});
        return op;
      });
      return;
    }
    if (ACTIONS[action]) { run(action, ACTIONS[action]); return; }
    // Everything else comes in the next steps
    if (["toolCheck", "watchForTool", "setZFromStickout"].includes(action)) return;   // automatic, not a user press
    log(`Not sent: ${action} (${s.notYet[action] || "not connected yet"})`);
    emit();
  }

  return {
    getState: () => s,
    subscribe(fn) { listeners.add(fn); return () => listeners.delete(fn); },
    send,
    isSimulated: false
  };
}
