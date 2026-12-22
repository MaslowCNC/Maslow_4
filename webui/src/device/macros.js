// Macros: named buttons, each a label plus one or more command lines (G-code or $ commands), kept on the board's flash
// as /macros.json so every connection sees the same set (REWRITE.md part 2, "Macros"). Read on each connect and written
// through the same /files upload as the tool library (device/tools.js). Edited in Settings › Macros; the jog pad shows
// a Macros row once there is at least one. Running one sends its lines one at a time through the adapter's command path
// (the command box's), stopping at the first error; a macro whose lines move the machine asks first (moveLines).
//
// The file: { "version": 1, "macros": [{ "id", "label", "lines": ["G0 X0 Y0", "$H"] }] }
// A missing file is no macros. A file that isn't this shape is read as far as it can be, as the tool library is.

export const MACROS_PATH = "/macros.json";
export const MAX_LABEL = 24, MAX_LINES = 20, MAX_LINE = 120, MAX_MACROS = 30;

// The text typed in the editor → its lines: each trimmed, blank ones dropped
export const splitLines = (text) => String(text ?? "").split(/\r?\n/).map((l) => l.trim()).filter(Boolean);

// What's wrong with one line, or null. ?, ! and ~ are realtime bytes with no ok to wait for (and ! is a pause, which
// this UI doesn't offer); [ESP…] commands go over HTTP, not the socket the lines are sent on.
export function lineError(line) {
  if (line.length > MAX_LINE) return `Up to ${MAX_LINE} characters a line.`;
  if (/^[?!~]$/.test(line)) return `${line} is a realtime key, not a line a macro can send.`;
  if (/^\[ESP\d+\]/i.test(line)) return "[ESP…] commands can't go in a macro.";
  return null;
}

function readMacro(m, i) {
  if (!m || typeof m !== "object") return null;
  const label = typeof m.label === "string" ? m.label.trim().slice(0, MAX_LABEL) : "";
  const lines = Array.isArray(m.lines) ? m.lines.filter((l) => typeof l === "string").map((l) => l.trim()).filter(Boolean)
    : typeof m.lines === "string" ? splitLines(m.lines) : [];
  if (!label || !lines.length || lines.length > MAX_LINES || lines.some(lineError)) return null;
  return { id: typeof m.id === "string" && m.id ? m.id : `m${i + 1}`, label, lines };
}

/** The file's text (or null when there is no file) → { macros, problem }, problem being null or one sentence to show. */
export function parseMacros(text) {
  if (text == null || !String(text).trim()) return { macros: [], problem: null };
  let j;
  try { j = JSON.parse(text); } catch { return { macros: [], problem: "macros.json on the board isn't valid JSON, so no macros show. Saving a macro replaces it." }; }
  const list = Array.isArray(j) ? j : Array.isArray(j?.macros) ? j.macros : null;
  if (!list) return { macros: [], problem: "macros.json on the board has no list of macros, so none show. Saving a macro replaces it." };
  const macros = [], ids = new Set();
  list.slice(0, MAX_MACROS).forEach((m, i) => {
    const r = readMacro(m, i);
    if (!r) return;
    while (ids.has(r.id)) r.id += "x";
    ids.add(r.id);
    macros.push(r);
  });
  const dropped = list.length - macros.length;
  return { macros, problem: dropped ? `${dropped} ${dropped === 1 ? "entry" : "entries"} in macros.json couldn't be read and ${dropped === 1 ? "was" : "were"} left out. Saving rewrites the file without ${dropped === 1 ? "it" : "them"}.` : null };
}

export const serializeMacros = (macros) =>
  JSON.stringify({ version: 1, macros: macros.map(({ id, label, lines }) => ({ id, label, lines })) }, null, 2) + "\n";

/** What's wrong with a macro being saved ({ label, lines }; lines is the typed text), or null if it's fine. */
export function macroErrors(m, macros) {
  const e = {};
  const label = String(m.label ?? "").trim(), lines = splitLines(m.lines);
  if (!label) e.label = "Type a label.";
  else if (label.length > MAX_LABEL) e.label = `Up to ${MAX_LABEL} characters.`;
  else if (macros.some((o) => o.id !== m.id && o.label.toLowerCase() === label.toLowerCase())) e.label = "A macro with this label is already saved.";
  if (!lines.length) e.lines = "Type at least one line.";
  else if (lines.length > MAX_LINES) e.lines = `Up to ${MAX_LINES} lines.`;
  else {
    const i = lines.findIndex(lineError);
    if (i >= 0) e.lines = `Line ${i + 1}: ${lineError(lines[i])}`;
  }
  return Object.keys(e).length ? e : null;
}

// $ commands that move the machine or its belts: homing, jogs, running a file or the firmware's own macros, and
// Maslow's belt and calibration commands (ProcessSettings.cpp), by short or long name
const MOVING_DOLLAR = /^\$(?:J=|(?:H[XYZABCUVW]?|HOME(?:\/\w)?|SD\/RUN|RM|MACROS\/RUN|ALL|EXT|CAL|TKSLK|TEST|CMP|[TB][LR][IO]|MASLOW\/(?:RETRACT|EXTEND|CALIBRATE\w*|TAKESLACK|TEST|COMPLY))(?![A-Z0-9]))/i;
// G-codes that move: G0-G3, G28 / G30 (via the stored point), G38.x probing, canned cycles
const MOVING_G = (g) => [0, 1, 2, 3, 28, 30, 73, 76].includes(g) || Math.floor(g) === 38 || (g >= 81 && g <= 89);
// G-codes that take axis words without moving: offsets and stored points
const NO_MOVE_G = (g) => [10, 92, 43.1, 28.1, 30.1].includes(g);

/** Why a line needs confirming ("moves the machine", "starts the spindle"), or null. */
export function moveReason(line) {
  const text = String(line).trim();
  if (text.startsWith("$")) return MOVING_DOLLAR.test(text) ? "moves the machine" : null;
  const code = text.replace(/\([^)]*\)/g, "").replace(/;.*$/, "").toUpperCase();
  const words = [...code.matchAll(/([A-Z])\s*([-+]?\d*\.?\d+)/g)].map(([, l, v]) => [l, Number(v)]);
  const gs = words.filter(([l]) => l === "G").map(([, v]) => v);
  if (gs.some(MOVING_G)) return "moves the machine";
  // An axis word alone moves in the current motion mode (G0 or G1), unless the line sets an offset or a stored point
  if (words.some(([l]) => "XYZABC".includes(l)) && !gs.some(NO_MOVE_G)) return "moves the machine";
  if (words.some(([l, v]) => l === "M" && (v === 3 || v === 4))) return "starts the spindle";
  return null;
}
// The lines of a macro that need confirming, each with why
export const moveLines = (macro) => (macro?.lines || []).map((line) => ({ line, why: moveReason(line) })).filter((x) => x.why);

export function newId(macros) {
  const ids = new Set(macros.map((m) => m.id));
  let n = macros.length + 1;
  while (ids.has(`m${n}`)) n++;
  return `m${n}`;
}

// A save, delete or move, applied to the list as the board has it now (read again first), so another connection's
// edit isn't lost. edit: { macro } (lines as typed text or a list), { remove: id }, or { move: id, by: -1 | 1 }
export function applyEdit(macros, edit) {
  if (edit.remove) return macros.filter((m) => m.id !== edit.remove);
  if (edit.move) {
    const i = macros.findIndex((m) => m.id === edit.move), j = i + edit.by;
    if (i < 0 || j < 0 || j >= macros.length) return macros;
    const out = [...macros];
    [out[i], out[j]] = [out[j], out[i]];
    return out;
  }
  const m = { id: edit.macro.id, label: String(edit.macro.label).trim(),
    lines: Array.isArray(edit.macro.lines) ? edit.macro.lines : splitLines(edit.macro.lines) };
  if (!m.id) return [...macros, { ...m, id: newId(macros) }];
  return macros.some((o) => o.id === m.id) ? macros.map((o) => (o.id === m.id ? m : o)) : [...macros, m];
}

// state.macros: { status: "idle" | "reading" | "ready" | "saving" | "failed", list, problem, detail,
//   running: null | { id, label, line (1-based), total } }
export const MACROS_IDLE = { status: "idle", list: [], problem: null, detail: null, running: null };

/**
 * readMacros, saveMacro, deleteMacro, moveMacro and runMacro for both device adapters. io: read(path) → text (throws
 * on a missing file), upload(path, text) → the /files answer. lock() says why the board's files can't be changed now;
 * runLock() why a macro can't run now. sendLine(line) sends one line through the adapter's command path and resolves
 * null on ok, or why it failed. abort() (on Stop) ends a running macro after the line in flight.
 */
export function macroActions({ get, set, log, io, sendLine, lock = () => null, runLock = () => null, failed = () => null }) {
  const why = (e) => (e && e.message) || String(e);
  let runId = 0;   // a new run, or Stop, makes the one before it stop
  async function fetchList() {
    let text = null;
    try { text = await io.read(MACROS_PATH); }
    catch (e) { if (!/404|not found/i.test(why(e))) throw e; }   // no file yet: no macros
    return parseMacros(text);
  }
  async function readMacros() {
    set({ status: get().status === "ready" ? "ready" : "reading", detail: null });
    try {
      const r = await fetchList();
      set({ status: "ready", list: r.macros, problem: r.problem, detail: null });
    } catch (e) {
      set({ status: "failed", detail: `Couldn't read the macros: ${why(e)}` });
    }
  }
  async function write(edit, what) {
    const r = lock();
    if (r) { set({ detail: r }); return false; }
    set({ status: "saving", detail: null });
    try {
      const cur = await fetchList().catch(() => ({ macros: get().list }));
      const list = applyEdit(cur.macros, edit);
      if (list.length > MAX_MACROS) throw new Error(`up to ${MAX_MACROS} macros`);
      const bad = failed(await io.upload(MACROS_PATH, serializeMacros(list)));
      if (bad) throw new Error(bad);
      set({ status: "ready", list, problem: null, detail: null });
      if (what) log(what);
      return true;
    } catch (e) {
      set({ status: "ready", detail: `Not saved: ${why(e)}` });
      log(`Macros not saved: ${why(e)}`);
      return false;
    }
  }
  // lines: the lines the user confirmed, if they were asked. Another connection may have changed the macro since.
  async function runMacro({ id, lines }) {
    const macro = get().list.find((m) => m.id === id);
    if (!macro) return false;
    const r = get().running ? "Another macro is running." : lines && lines.join("\n") !== macro.lines.join("\n")
      ? "it changed since you confirmed it; check its lines and run it again" : runLock();
    if (r) { log(`Not run: macro ${macro.label} (${r})`); set({}); return false; }
    const mine = ++runId, total = macro.lines.length;
    log(`Macro ${macro.label}: ${total} ${total === 1 ? "line" : "lines"}`);
    for (let i = 0; i < total; i++) {
      if (runId !== mine) return false;
      set({ running: { id, label: macro.label, line: i + 1, total } });
      const err = await sendLine(macro.lines[i]);
      if (err) {
        if (runId === mine) { runId++; set({ running: null }); }
        log(`Macro ${macro.label} stopped at line ${i + 1} of ${total} (${err})`);
        return false;
      }
    }
    if (runId !== mine) return false;
    set({ running: null });
    log(`Macro ${macro.label}: done`);
    return true;
  }
  return {
    readMacros,
    runMacro,
    saveMacro: ({ macro }) => write({ macro }, `Macros: ${macro.id ? "saved" : "added"} ${String(macro.label).trim()}`),
    deleteMacro: ({ id }) => write({ remove: id }, `Macros: deleted ${get().list.find((m) => m.id === id)?.label || id}`),
    moveMacro: ({ id, by }) => write({ move: id, by }, null),
    abortMacro() {
      if (!get().running) return;
      runId++;
      log(`Macro ${get().running.label} stopped`);
      set({ running: null });
    }
  };
}
