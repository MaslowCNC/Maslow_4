// How a Find anchors that ended without new anchors is told (flow/findanchors.js), with the lines the firmware prints
// (Calibration.cpp). Run with `npm test`.
import { test } from "node:test";
import assert from "node:assert/strict";
import { watchFindAnchors, failureText, anchorsFailure } from "./findanchors.js";
import { derive, freshAnswers } from "./screens.js";
import { stoppedResult } from "./stop.js";

const screen = (maslow, result) => derive({ connected: true, maslow, fluid: "Idle", result }, freshAnswers());
const SPIRAL = "[MSG:ERR: Spiral Find Anchors stopped: BR is not being pulled out]";
const STOPPED = "[MSG:INFO: Find Anchors stopped: belt lengths kept, anchors not changed]";

test("a failed Find anchors says why, with the log line before or after the report", () => {
  const want = { step: "anchors", outcome: "failed", detail: "BR is not being pulled out" };
  const a = watchFindAnchors(() => 0);
  let r = a.line(SPIRAL, 6, null);
  assert.equal(r, null);                       // still finding: nothing has ended yet
  r = a.state(6, 4, r);
  assert.deepEqual(r, want);
  assert.equal(screen(4, r), "noanchors");
  assert.equal(anchorsFailure({ result: r }), "BR is not being pulled out");

  const b = watchFindAnchors(() => 0);
  r = b.state(6, 4, null);
  assert.deepEqual(r, { step: "anchors", outcome: "failed", detail: null });
  assert.equal(screen(4, r), "noanchors");
  assert.deepEqual(b.line(SPIRAL, 4, r), want);
});

test("the last error counts: the grid measures again after most of them", () => {
  const w = watchFindAnchors(() => 0);
  let r = w.line("[MSG:ERR: Measurement error, measurements are not within 2.5 mm of each other, trying again]", 6, null);
  r = w.line("[MSG:ERR: Critical error, measurements are not within 1.5mm of each other 8 times in a row, stopping Find Anchors]", 6, r);
  assert.equal(w.state(6, 4, r).detail, "Critical error, measurements are not within 1.5mm of each other 8 times in a row, stopping Find Anchors");
});

test("an error from long before isn't the reason, and one from long after isn't either", () => {
  let t = 0;
  const w = watchFindAnchors(() => t);
  let r = w.line("[MSG:ERR: something else]", 6, null);
  t = 60000;
  r = w.state(6, 4, r);
  assert.equal(r.detail, null);
  assert.equal(anchorsFailure({ result: r }), "");
  t = 120000;
  assert.equal(w.line("[MSG:ERR: something else again]", 4, r).detail, null);
});

test("a failing encoder ends in Unknown, and the reason is still there", () => {
  const w = watchFindAnchors(() => 0);
  let r = w.line("[MSG:ERR: Find Anchors stopped: the Top Left encoder failed 5 of 251 reads in one second 0s ago. Check its cable. The belt lengths are no longer known: once it is fixed, unhook the belts and Retract All]", 6, null);
  r = w.state(6, 0, r);
  assert.equal(screen(0, r), "unknown");
  assert.match(anchorsFailure({ result: r }), /^The Top Left encoder failed 5 of 251 reads .* Retract All$/);
});

test("Stop says stopped, from this page or another one", () => {
  const here = watchFindAnchors(() => 0);      // stop.js sets the result as Stop is pressed
  let r = here.state(6, 4, stoppedResult(6));
  r = here.line(STOPPED, 4, r);
  assert.equal(screen(4, r), "anchstopped");
  const before = watchFindAnchors(() => 0);    // another page's Stop, the line first
  r = before.state(6, 4, before.line(STOPPED, 6, null));
  assert.equal(screen(4, r), "anchstopped");
  const after = watchFindAnchors(() => 0);     // and the report first
  r = after.line(STOPPED, 4, after.state(6, 4, null));
  assert.equal(screen(4, r), "anchstopped");
  assert.equal(anchorsFailure({ result: r }), "");
});

test("anchors found, and the next step from any page, leave no failure behind", () => {
  const w = watchFindAnchors(() => 0);
  assert.equal(w.state(6, 7, null), null);
  const failed = { step: "anchors", outcome: "failed", detail: "x" };
  assert.equal(w.state(4, 6, failed), null);
  assert.equal(w.state(4, 5, failed), null);
  assert.deepEqual(w.state(4, 4, failed), failed);
  const other = { step: "extend", outcome: "stopped" };
  assert.equal(w.state(4, 5, other), other);
  assert.equal(w.line("ok", 4, other), other);
});

test("a refused start has its reason too, but not one from before it was sent", () => {
  let t = 1000;
  const w = watchFindAnchors(() => t);
  w.line("[MSG:ERR: Cannot start Find Anchors: the Top Left encoder failed 4 of 250 reads in one second 6s ago. Check its cable]", 4, null);
  t = 2000;
  assert.match(w.recent(900), /^Cannot start Find Anchors: the Top Left encoder .* Check its cable$/);
  assert.equal(w.recent(1500), null);
  t = 9000;
  assert.equal(w.recent(900), null);
});

test("the reason reads as a sentence", () => {
  assert.equal(failureText("Spiral Find Anchors stopped: the belt lengths don't fit any anchor positions: rms 3.30 mm after 1.2 laps"),
    "The belt lengths don't fit any anchor positions: rms 3.30 mm after 1.2 laps");
  assert.equal(failureText("Find Anchors recompute failed."), "Find Anchors recompute failed");
});
