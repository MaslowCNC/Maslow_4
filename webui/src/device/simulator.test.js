// Tests for the simulator's stand-in G-code. Run with `npm test`.
import { test } from "node:test";
import assert from "node:assert/strict";
import { createSimulator, sampleGcode } from "./simulator.js";
import { readGcode } from "../gcode/reader.js";

test("a demo file's sample covers its size and goes down to its depth", () => {
  const r = readGcode(sampleGcode({ name: "x.nc", w: 482, h: 300, depth: 12 }));
  assert.deepEqual(r.extent, { min: { x: 0, y: 0, z: -12 }, max: { x: 482, y: 300, z: 5 } });
});

test("choosing a file reads it into state.gcode; choosing none clears it", () => {
  const sim = createSimulator();
  const file = sim.getState().files[0];
  sim.send("chooseFile", { file: file.name });
  const g = sim.getState().gcode;
  assert.equal(g.file, file.name);
  assert.equal(g.status, "ready");
  assert.equal(g.extent.max.x, file.w);
  assert.ok(g.moves.length > 0 && g.lineCount > 0);
  sim.send("chooseFile", { file: null });
  assert.equal(sim.getState().gcode, null);
});

test("setSettings saves the changed machine settings, logs them with $CO, and refuses out-of-range values", () => {
  const sim = createSimulator();
  assert.equal(sim.getState().settings.workW, 0);   // automatic
  assert.equal(sim.getState().settings.retractLimit, 300);
  sim.send("setSettings", { values: { parkX: 100, parkY: -50, parkZ: 2 }, label: "Park position" });
  const s = sim.getState();
  assert.deepEqual([s.settings.parkX, s.settings.parkY, s.settings.parkZ], [100, -50, 2]);
  assert.ok(s.log.some(l => l.endsWith("$/Maslow_Park_X=100")));
  assert.ok(!s.log.some(l => l.includes("Maslow_Park_Z")));   // unchanged, not sent
  assert.ok(s.log.at(-1).endsWith("$CO"));
  sim.send("setSettings", { values: { scaleX: 1.5 }, label: "Scale" });
  assert.equal(sim.getState().settings.scaleX, 1);
  assert.match(sim.getState().log.at(-1), /Not sent: Scale/);
});

test("a bit pulled back out while loading ends with no tool, and the board watches for the next one", () => {
  const sim = createSimulator();
  sim.send("watchForTool");
  const pick = (text) => sim.getState().pending.options.find(o => o.label.startsWith(text)).apply();
  pick("Bit inserted");
  assert.equal(sim.getState().tool, "loading");
  pick("Bit pulled back out");
  assert.equal(sim.getState().tool, "none");
  assert.equal(sim.getState().pending.title, "Waiting for the bit");
  assert.ok(sim.getState().log.some(l => l.includes("pulled out before it seated")));
});

// Retract, then Extend, with Extend distance mm
function extending(mm) {
  const sim = createSimulator();
  sim.send("setExtendDist", { mm });
  sim.send("retract");
  sim.getState().pending.options[0].apply();
  sim.send("extend");
  assert.equal(sim.getState().maslow, 3);
  return sim;
}

test("Extend distance 0: Extend waits for Done extending, which ends it in Extended", () => {
  const sim = extending(0);
  assert.equal(sim.getState().pending, null);   // nothing ends it by itself
  sim.send("doneExtending");
  const s = sim.getState();
  assert.equal(s.maslow, 4);
  assert.equal(s.fluid, "Idle");
  assert.ok(s.log.some(l => l.endsWith("$EXTDONE")));
});

test("a set Extend distance ends by itself, or early with Done extending", () => {
  let sim = extending(1200);
  sim.getState().pending.options[0].apply();
  assert.equal(sim.getState().maslow, 4);
  assert.deepEqual(sim.getState().belts, [1200, 1200, 1200, 1200]);
  sim = extending(1200);
  sim.send("doneExtending");
  assert.equal(sim.getState().maslow, 4);
  assert.equal(sim.getState().pending, null);
});

test("Done extending when not extending is refused", () => {
  const sim = createSimulator();
  const before = sim.getState().maslow;
  sim.send("doneExtending");
  assert.equal(sim.getState().maslow, before);
  assert.ok(sim.getState().log.at(-1).endsWith("error:3"));
});

test("Stop during Extend ends in Extended, marked as stopped", () => {
  const sim = extending(0);
  sim.send("stop");
  const s = sim.getState();
  assert.equal(s.maslow, 4);
  assert.deepEqual(s.result, { step: "extend", outcome: "stopped" });
});
