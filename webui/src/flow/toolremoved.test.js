// Taking the tool out after setup: Ready to cut goes back to the tool step, which asks to load a bit or to continue
// with no tool. Driven through the simulator, with the answers the page keeps (as app.jsx does). Run with `npm test`.
import { test } from "node:test";
import assert from "node:assert/strict";
import { createSimulator } from "../device/simulator.js";
import { toolFields } from "../device/machine.js";
import { derive, freshAnswers, afterToolChange } from "./screens.js";

const answers = (patch = {}) => ({ ...freshAnswers(), ...patch });
const pick = (sim, label) => sim.getState().pending.options.find(o => o.label.startsWith(label)).apply();

// The page: the simulator's state, the answers, and the effect app.jsx runs when the tool state changes
function page() {
  const sim = createSimulator();
  let a = freshAnswers(), tool = null;
  const sync = () => { const d = sim.getState(); if (d.tool !== tool) { tool = d.tool; const p = afterToolChange(tool, a); if (p) a = { ...a, ...p }; } };
  sim.subscribe?.(sync);
  return {
    sim, screen: () => { sync(); return derive(sim.getState(), a); },
    setA: (patch) => { a = { ...a, ...patch }; }, get a() { return a; }
  };
}

// Connected and tensioned, a bit found, Z set, work piece secured and a file chosen: Ready to cut
function readyToCut() {
  const p = page();
  p.sim.send("connect");
  pick(p.sim, "Still tensioned");
  p.sim.send("toolCheck");
  pick(p.sim, "Beam broken");
  assert.equal(p.screen(), "setz");
  p.setA({ zDone: true, secured: true, file: p.sim.getState().files[0].name });
  assert.equal(p.screen(), "ready");
  return p;
}

test("Remove tool on Ready to cut goes back to the tool step", () => {
  const p = readyToCut();
  p.sim.send("removeTool");
  assert.equal(p.screen(), "toolfreeing");
  pick(p.sim, "Bit out");
  assert.equal(p.screen(), "toolload");
  assert.equal(p.a.zDone, false);      // the Z set for the old bit is forgotten
  assert.equal(p.a.secured, true);     // the work piece and file stay
});

test("Continue with no tool is the confirmation, and it goes back to Ready to cut", () => {
  const p = readyToCut();
  p.sim.send("removeTool"); pick(p.sim, "Bit out");
  assert.equal(p.screen(), "toolload");
  p.setA({ zDone: true, noTool: true });   // the toolload ask's Continue with no tool
  assert.equal(p.screen(), "ready");
});

test("Loading a bit again asks Set Z for it, then Ready to cut", () => {
  const p = readyToCut();
  p.sim.send("removeTool"); pick(p.sim, "Bit out");
  p.sim.send("watchForTool"); pick(p.sim, "Bit inserted");
  assert.equal(p.screen(), "toolseating");
  pick(p.sim, "Bit seated");
  assert.equal(p.screen(), "setz");
  p.setA({ zDone: true });
  assert.equal(p.screen(), "ready");
});

test("a bit put in after Continue with no tool asks Set Z for it", () => {
  const p = readyToCut();
  p.sim.send("removeTool"); pick(p.sim, "Bit out");
  p.setA({ zDone: true, noTool: true });
  p.sim.send("watchForTool"); pick(p.sim, "Bit inserted");
  assert.equal(p.screen(), "toolseating");
  pick(p.sim, "Bit seated");
  assert.equal(p.screen(), "setz");
});

// derive() alone, from the report: Ready to cut never shows an empty spindle the user didn't confirm
const mini = (ts, extra = {}) => ({ connected: true, maslow: 7, fluid: "Idle", ...toolFields(ts, 0), ...extra });
const done = { zDone: true, secured: true, file: "a.nc" };
test("derive: no bit after Set Z is the tool step, until Continue with no tool", () => {
  assert.equal(derive(mini(3), answers(done)), "ready");
  assert.equal(derive(mini(6), answers(done)), "toolfreeing");
  assert.equal(derive(mini(4), answers(done)), "toolload");
  assert.equal(derive(mini(5), answers(done)), "toolseating");
  assert.equal(derive(mini(4), answers({ ...done, noTool: true })), "ready");
  // a stopped job too: no Continue or Run from the start without a bit or the confirmation
  assert.equal(derive(mini(4, { lastJob: { result: "stopped", line: 10 } }), answers(done)), "toolload");
  // the 4.1 (no TS) is unchanged
  assert.equal(derive(mini(null), answers(done)), "ready");
});
