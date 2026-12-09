// What Stop can do in each state (flow/stop.js), the screens a stop leads to, and the simulator following the
// firmware's $STOP. Run with `npm test`. The audit behind it: "Stop audit" in BACKLOG.md.
import { test } from "node:test";
import assert from "node:assert/strict";
import { stopActs, stoppedResult, stateAfterStop } from "./stop.js";
import { derive, freshAnswers, SCREENS } from "./screens.js";
import { createSimulator } from "../device/simulator.js";

const idle = { connected: true, linkOpen: true, maslow: 7, fluid: "Idle", spindle: "off", tool: "loaded", job: null, motion: null, op: null };

test("Stop shows only when a press does something", () => {
  assert.equal(stopActs(idle), false);                                      // Ready to cut, nothing moving
  for (const m of [0, 2, 4, 10]) assert.equal(stopActs({ ...idle, maslow: m }), false);
  for (const m of [1, 3, 5, 6, 8]) assert.equal(stopActs({ ...idle, maslow: m }), true, `belt step ${m}`);
  for (const g of ["Run", "Jog", "Home", "Hold", "Check"]) assert.equal(stopActs({ ...idle, fluid: g }), true, g);
  assert.equal(stopActs({ ...idle, fluid: "Alarm" }), false);              // the error screen's way out is Clear error
  assert.equal(stopActs({ ...idle, job: { file: "a.nc" } }), true);
  assert.equal(stopActs({ ...idle, motion: "parking" }), true);
  assert.equal(stopActs({ ...idle, spindle: "on" }), true);                // $STOP turns it off
  assert.equal(stopActs({ ...idle, spindle: "recovering" }), true);        // ends the job sooner
  assert.equal(stopActs({ ...idle, macros: { running: { id: 1 } } }), true);
  assert.equal(stopActs({ ...idle, op: { action: "retract", phase: "starting" } }), true);   // sent, not reported yet
  assert.equal(stopActs({ ...idle, op: { action: "retract", phase: "failed" } }), false);
});

test("Stop doesn't show for the spindle board's own Z moves: nothing the XY board sends halts them", () => {
  for (const tool of ["checking", "removing", "loading"]) assert.equal(stopActs({ ...idle, tool }), false, tool);
});

test("quiet reports with the socket open keep Stop; a closed socket hides it", () => {
  const quiet = { connected: false, linkOpen: true, everConnected: true };
  assert.equal(derive(quiet, freshAnswers()), "lost");
  assert.equal(stopActs(quiet), true);
  assert.equal(stopActs({ ...quiet, linkOpen: false }), false);
  assert.equal(stopActs(null), false);
});

test("$STOP leaves no calibration state in progress", () => {
  const inProgress = [1, 3, 5, 6, 8];
  for (const m of inProgress) {
    for (const recovering of [false, true]) {
      for (const previous of [0, 4, 7, 10]) {
        const to = stateAfterStop(m, { recovering, previous });
        assert.ok(!inProgress.includes(to), `state ${m} → ${to}`);
      }
    }
  }
  assert.equal(stateAfterStop(1), 0);                          // Retract: lengths lost
  assert.equal(stateAfterStop(3), 4);                          // Extend: lengths kept
  assert.equal(stateAfterStop(5), 4);                          // Apply Tension
  assert.equal(stateAfterStop(5, { recovering: true }), 0);    // Apply Tension recovering belts
  assert.equal(stateAfterStop(6), 4);                          // Find Anchors
  assert.equal(stateAfterStop(8, { previous: 7 }), 4);         // Release Tension, as a finished release
  assert.equal(stateAfterStop(8, { previous: 0 }), 0);
  for (const idle of [0, 2, 4, 7, 10]) assert.equal(stateAfterStop(idle), idle);
});

test("a stopped Extend or Find Anchors says so, instead of 'finished'", () => {
  const at4 = (result) => derive({ connected: true, maslow: 4, fluid: "Idle", result }, freshAnswers());
  assert.equal(at4(stoppedResult(3)), "extstopped");
  assert.equal(at4(stoppedResult(6)), "anchstopped");
  assert.equal(at4(null), "extended");
  for (const m of [0, 1, 2, 4, 5, 7, 8, 10]) assert.equal(stoppedResult(m), null);
  assert.equal(SCREENS.anchstopped.step, 3);
  assert.equal(SCREENS.anchstopped.moving, undefined);   // nothing moving: the step's own buttons show, not only Stop
});

// The simulator: connect it, then run each belt step and press Stop partway
test("simulator: Stop in each belt step ends where the firmware's $STOP does", () => {
  const sim = createSimulator();
  const st = () => sim.getState();
  // Drive the simulator's own questions: pick the option whose label starts with this text
  const pick = (text) => {
    const p = st().pending;
    assert.ok(p, `no question open for "${text}"`);
    const o = p.options.find(x => x.label.startsWith(text));
    assert.ok(o, `no option "${text}" in ${p.options.map(x => x.label).join(" | ")}`);
    o.apply();
  };
  sim.send("connect");
  pick("Belts retracted");
  assert.equal(st().maslow, 2);

  sim.send("retract");
  assert.equal(st().maslow, 1);
  sim.send("stop");
  assert.equal(st().maslow, 0, "Retract → Unknown");
  assert.equal(st().pending, null);

  sim.send("retract"); pick("Retract finished");
  sim.send("extend");
  assert.equal(st().maslow, 3);
  sim.send("stop");
  assert.equal(st().maslow, 4, "Extend → Extended out");
  assert.equal(derive(st(), freshAnswers()), "extstopped");

  sim.send("findAnchors");
  assert.equal(st().maslow, 6);
  sim.send("stop");
  assert.equal(st().maslow, 4, "Find Anchors → Extended out");
  assert.equal(derive(st(), freshAnswers()), "anchstopped");

  sim.send("tension");
  assert.equal(st().maslow, 5);
  sim.send("stop");
  assert.equal(st().maslow, 4, "Apply Tension → Extended out");

  sim.send("tension"); pick("Position confirmed");
  assert.equal(st().maslow, 7);
  sim.send("release");
  assert.equal(st().maslow, 8);
  sim.send("stop");
  assert.equal(st().maslow, 4, "Release Tension from Ready to cut → Extended out");
});
