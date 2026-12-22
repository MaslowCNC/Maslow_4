import { test } from "node:test";
import assert from "node:assert/strict";
import { parseMacros, serializeMacros, macroErrors, applyEdit, moveReason, moveLines, splitLines, macroActions, MACROS_IDLE } from "./macros.js";

const PARK = { id: "m1", label: "Park corner", lines: ["G0 X0 Y0"] };
const INFO = { id: "m2", label: "Info", lines: ["$I", "$MINFO"] };

test("a missing or empty file is no macros with nothing to say", () => {
  assert.deepEqual(parseMacros(null), { macros: [], problem: null });
  assert.deepEqual(parseMacros(" \n"), { macros: [], problem: null });
});

test("bad JSON, or no list, is no macros with one problem", () => {
  assert.match(parseMacros("{nope").problem, /isn't valid JSON/);
  assert.match(parseMacros('{"version":1}').problem, /no list/);
  assert.deepEqual(parseMacros("[1").macros, []);
});

test("good entries are kept, bad ones dropped and counted once", () => {
  const r = parseMacros(JSON.stringify({ macros: [PARK, { label: "" , lines: ["$I"] }, { label: "x", lines: [] }, { label: "rt", lines: ["!"] },
    { label: "Text", lines: "$I\n\n  G0 X1  " }, 5] }));
  assert.deepEqual(r.macros.map((m) => m.label), ["Park corner", "Text"]);
  assert.deepEqual(r.macros[1].lines, ["$I", "G0 X1"]);
  assert.match(r.problem, /4 entries/);
});

test("repeated ids are made unique, and the file round-trips", () => {
  const r = parseMacros(JSON.stringify([PARK, { ...PARK, label: "Other" }]));
  assert.deepEqual(r.macros.map((m) => m.id), ["m1", "m1x"]);
  assert.deepEqual(parseMacros(serializeMacros(r.macros)).macros, r.macros);
});

test("macroErrors checks the label and each line", () => {
  assert.equal(macroErrors({ label: "New", lines: "$I\nG0 X1" }, [PARK]), null);
  assert.match(macroErrors({ label: " ", lines: "$I" }, []).label, /Type a label/);
  assert.match(macroErrors({ label: "park CORNER", lines: "$I" }, [PARK]).label, /already/);
  assert.equal(macroErrors({ id: "m1", label: "Park corner", lines: "$I" }, [PARK]), null);   // its own label
  assert.match(macroErrors({ label: "a", lines: "\n \n" }, []).lines, /at least one/);
  assert.match(macroErrors({ label: "a", lines: "$I\n?" }, []).lines, /Line 2: \? is a realtime key/);
  assert.match(macroErrors({ label: "a", lines: "[ESP400]" }, []).lines, /ESP/);
  assert.match(macroErrors({ label: "a", lines: Array(21).fill("$I").join("\n") }, []).lines, /Up to 20 lines/);
});

test("moveReason: motion G-codes, bare axis words, homing, jogs and belt commands move; queries don't", () => {
  for (const l of ["G0 X0 Y0", "g1x10f500", "G2 X1 Y1 I1", "G28", "G30", "G38.2 Z-10 F100", "G81 Z-1 R1", "X10", "G91 Z5", "G53 G0 Z-5",
    "$H", "$HZ", "$Home", "$J=G91 X10 F1000", "$ALL", "$EXT", "$CAL", "$TKSLK", "$TLI", "$BRO", "$Maslow/retract", "$SD/Run=/a.nc", "$TEST"])
    assert.equal(moveReason(l), "moves the machine", l);
  for (const l of ["$I", "$MINFO", "$X", "$CALRESET", "$/Maslow_Extend_Dist=200", "G10 L20 P1 X0 Y0", "G92 Z0", "G28.1", "G21", "G90",
    "(X10 in a comment)", "G4 P1", "M5", "$HELP", "$EXTRA"])
    assert.equal(moveReason(l), null, l);
  assert.equal(moveReason("M3 S12000"), "starts the spindle");
  assert.equal(moveReason("M4"), "starts the spindle");
});

test("moveLines lists only the lines to confirm", () => {
  assert.deepEqual(moveLines({ lines: ["G21", "G0 X5", "M3 S1000"] }), [{ line: "G0 X5", why: "moves the machine" }, { line: "M3 S1000", why: "starts the spindle" }]);
  assert.deepEqual(moveLines(INFO), []);
});

test("applyEdit adds, replaces, removes and moves", () => {
  const added = applyEdit([PARK], { macro: { label: " New ", lines: "$I\n\nG21" } });
  assert.deepEqual(added[1], { id: "m2", label: "New", lines: ["$I", "G21"] });
  assert.deepEqual(applyEdit([PARK, INFO], { macro: { ...PARK, label: "P" } })[0].label, "P");
  assert.deepEqual(applyEdit([PARK, INFO], { remove: "m1" }), [INFO]);
  assert.deepEqual(applyEdit([PARK, INFO], { move: "m2", by: -1 }), [INFO, PARK]);
  assert.deepEqual(applyEdit([PARK, INFO], { move: "m1", by: -1 }), [PARK, INFO]);   // already first
  assert.deepEqual(splitLines("a\r\n b \n"), ["a", "b"]);
});

function harness({ file, sendLine, runLock, upload } = {}) {
  let st = { ...MACROS_IDLE };
  const logs = [], written = [];
  let disk = file;
  const a = macroActions({
    get: () => st, set: (p) => { st = { ...st, ...p }; }, log: (l) => logs.push(l),
    io: {
      read: async () => { if (disk === undefined) throw new Error("HTTP 404"); if (disk instanceof Error) throw disk; return disk; },
      upload: upload || (async (_p, text) => { disk = text; written.push(text); return { status: "ok" }; })
    },
    sendLine: sendLine || (async () => null), runLock,
    failed: (r) => (r?.status === "ok" ? null : r?.status || "no answer")
  });
  return { a, st: () => st, logs, written };
}

test("reading: a 404 is no macros, another failure is quiet, bad JSON shows its problem", async () => {
  let h = harness();
  await h.a.readMacros();
  assert.equal(h.st().status, "ready");
  assert.deepEqual(h.st().list, []);
  h = harness({ file: new Error("HTTP 500") });
  await h.a.readMacros();
  assert.equal(h.st().status, "failed");
  h = harness({ file: "{" });
  await h.a.readMacros();
  assert.match(h.st().problem, /valid JSON/);
});

test("saving re-reads the board first, and a failed save keeps the list and says why", async () => {
  const h = harness({ file: serializeMacros([PARK]) });
  assert.equal(await h.a.saveMacro({ macro: { label: "Info", lines: "$I" } }), true);
  assert.deepEqual(h.st().list.map((m) => m.label), ["Park corner", "Info"]);
  await h.a.moveMacro({ id: "m2", by: -1 });
  assert.deepEqual(parseMacros(h.written.at(-1)).macros.map((m) => m.label), ["Info", "Park corner"]);
  const bad = harness({ file: serializeMacros([PARK]), upload: async () => ({ status: "Not enough space" }) });
  await bad.a.readMacros();
  assert.equal(await bad.a.saveMacro({ macro: { label: "X", lines: "$I" } }), false);
  assert.match(bad.st().detail, /Not saved: Not enough space/);
  assert.deepEqual(bad.st().list, [PARK]);
});

test("running sends each line in order and stops at the first error", async () => {
  const sent = [];
  const h = harness({ file: serializeMacros([{ id: "m1", label: "Three", lines: ["G21", "G0 X1", "$I"] }]),
    sendLine: async (l) => { sent.push(l); return l === "G0 X1" ? "error:20" : null; } });
  await h.a.readMacros();
  assert.equal(await h.a.runMacro({ id: "m1" }), false);
  assert.deepEqual(sent, ["G21", "G0 X1"]);
  assert.equal(h.st().running, null);
  assert.match(h.logs.at(-1), /stopped at line 2 of 3 \(error:20\)/);
});

test("running is refused while locked, and Stop ends it after the line in flight", async () => {
  const locked = harness({ file: serializeMacros([INFO]), runLock: () => "Not while a job runs." });
  await locked.a.readMacros();
  assert.equal(await locked.a.runMacro({ id: "m2" }), false);
  assert.match(locked.logs.at(-1), /Not run: macro Info \(Not while a job runs\.\)/);
  const changed = harness({ file: serializeMacros([INFO]) });
  await changed.a.readMacros();
  assert.equal(await changed.a.runMacro({ id: "m2", lines: ["$I"] }), false);   // confirmed lines no longer match
  assert.match(changed.logs.at(-1), /changed since you confirmed/);

  let release;
  const sent = [];
  const h = harness({ file: serializeMacros([INFO]), sendLine: (l) => { sent.push(l); return new Promise((r) => { release = r; }); } });
  await h.a.readMacros();
  const run = h.a.runMacro({ id: "m2" });
  await Promise.resolve();
  assert.deepEqual(h.st().running, { id: "m2", label: "Info", line: 1, total: 2 });
  assert.equal(await h.a.runMacro({ id: "m2" }), false);   // one at a time
  h.a.abortMacro();
  release(null);
  assert.equal(await run, false);
  assert.deepEqual(sent, ["$I"]);
  assert.equal(h.st().running, null);
});
