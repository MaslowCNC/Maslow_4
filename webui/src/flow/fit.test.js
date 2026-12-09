import { test } from "node:test";
import assert from "node:assert/strict";
import { frameBounds, workAreaBounds, jobFit, jobPlacement, jobDepth, jobHeight, zJog, stickoutInUse, DEPTH_MARGIN, Z_TRAVEL } from "./fit.js";
import { helperZ } from "./screens.js";
import { readGcode } from "../gcode/reader.js";

// A 3000 × 2100 mm frame: machine 0, 0 is its middle, so it reaches ±1500, ±1050
const frame = { tl: [0, 2100], tr: [3000, 2100], bl: [0, 0], br: [3000, 0] };
const home = { x: 0, y: 0, z: 0 };
const box = (x1, y1, x2, y2) => ({ min: { x: x1, y: y1, z: -3 }, max: { x: x2, y: y2, z: 0 } });

test("the frame is the rectangle inside the anchors, centred on machine 0, 0", () => {
  assert.deepEqual(frameBounds(frame), { minX: -1500, maxX: 1500, minY: -1050, maxY: 1050 });
  assert.equal(frameBounds(null), null);
});

test("an automatic work area is 80 % × 60 % of the frame, moved by the centre offset", () => {
  assert.deepEqual(workAreaBounds({}, frame), { minX: -1200, maxX: 1200, minY: -630, maxY: 630 });
  assert.deepEqual(workAreaBounds({ workW: 1000, workH: 500, offX: 100 }, frame), { minX: -400, maxX: 600, minY: -250, maxY: 250 });
});

test("a job inside the work area is ok", () => {
  assert.equal(jobFit(box(-200, -100, 200, 100), home, {}, frame).level, "ok");
});

test("a job outside the work area but inside the frame is a warning", () => {
  const f = jobFit(box(0, 0, 1300, 100), home, {}, frame);
  assert.equal(f.level, "outside");
  assert.match(f.text, /100 mm outside the work area/);
});

test("a job past the frame can't run, and home moves it", () => {
  assert.equal(jobFit(box(0, 0, 1600, 100), home, {}, frame).level, "pastFrame");
  assert.match(jobFit(box(0, 0, 1600, 100), home, {}, frame).text, /100 mm past the frame/);
  // From a home 500 mm to the left it fits the frame; a taller one fits the frame but not the work area
  assert.equal(jobFit(box(0, 0, 1600, 100), { x: -500, y: 0 }, {}, frame).level, "ok");
  assert.equal(jobFit(box(0, 0, 1600, 700), { x: -500, y: 0 }, {}, frame).level, "outside");
});

test("no anchors: nothing to compare with; no file: nothing to check", () => {
  assert.equal(jobFit(box(0, 0, 10, 10), home, {}, null).level, "unknown");
  assert.equal(jobFit(null, home, {}, frame), null);
});

test("placement reads from home", () => {
  assert.equal(jobPlacement(box(-150, -100, 150, 100)), "X −150 to 150, Y −100 to 100");
  assert.equal(jobPlacement(box(0, 0, 300, 200)), "X 0 to 300, Y 0 to 200");
});

// The depth check: a 19 mm stick-out, work Z 0 set from it by the Set Z helper
const deep = (z) => ({ min: { x: 0, y: 0, z }, max: { x: 10, y: 10, z: 0 } });
const wco19 = { x: 0, y: 0, z: helperZ(19) };

test("a cut deeper than the bit reaches is a warning, in the chosen unit", () => {
  const r = jobDepth(deep(-25.4), 19, null, wco19);
  assert.equal(r.level, "deep");
  assert.equal(r.by, "bit");
  assert.equal(r.reach, 19 - DEPTH_MARGIN);
  assert.match(r.text, /^The file cuts 25.4 mm deep, but the bit sticks out 19.0 mm: it can cut 16.0 mm deep, keeping 3 mm clear of the spindle.$/);
  assert.match(jobDepth(deep(-25.4), 19, null, wco19, "in").text, /cuts 1.000 in deep, but the bit sticks out 0.748 in/);
});

test("a cut within the stick-out less the margin is fine; deeper than that but within the stick-out isn't", () => {
  assert.equal(jobDepth(deep(-16), 19, Z_TRAVEL, wco19).level, "ok");
  assert.equal(jobDepth(deep(-3), 19, Z_TRAVEL, wco19).text, "");
  assert.equal(jobDepth(deep(-17), 19, Z_TRAVEL, wco19).level, "deep");
});

test("unknown stick-out: nothing to say, unless Z travel is known", () => {
  assert.equal(jobDepth(deep(-25.4), null, null, wco19), null);
  assert.equal(jobDepth(deep(-25.4), null, Z_TRAVEL, wco19).level, "ok");
  assert.equal(jobDepth(null, 19, Z_TRAVEL, wco19), null);
  assert.equal(jobDepth({ min: { x: 0, y: 0, z: 0 }, max: { x: 1, y: 1, z: 5 } }, 19, Z_TRAVEL, wco19), null);   // never below work Z 0
});

test("Z travel applies when it's the tighter limit, and says so", () => {
  // Z 0 set manually 90 mm down: only 10 mm of travel left below it
  const r = jobDepth(deep(-12), 19, Z_TRAVEL, { x: 0, y: 0, z: -90 });
  assert.equal(r.by, "z");
  assert.equal(r.text, "The file cuts 12.0 mm deep, but Z can only go 10.0 mm below work Z 0.");
  // From the helper's Z 0 the bit is always the tighter one
  assert.equal(jobDepth(deep(-40), 19, Z_TRAVEL, wco19).by, "bit");
});

test("the stick-out counts only while work Z 0 is still the one the helper set from it", () => {
  assert.equal(stickoutInUse(19, wco19), 19);
  assert.equal(stickoutInUse(19, { x: 0, y: 0, z: -4 }), null);   // Set Z manually since
  assert.equal(stickoutInUse(null, wco19), null);
  assert.equal(stickoutInUse(19, null), null);
});

test("an inch file's depth is checked in mm", () => {
  const g = readGcode("G20 G90\nG0 Z0.25\nG0 X0 Y0\nG1 Z-1 F10\nG1 X1\nG0 Z0.25\n");
  assert.equal(g.extent.min.z, -25.4);
  assert.equal(jobDepth(g.extent, 19, Z_TRAVEL, wco19).level, "deep");
});

test("a file that lifts Z past the top of travel is a warning; rapids count", () => {
  // Set Z (auto) with a 19 mm stick-out leaves 12 mm above work Z 0
  const g = readGcode("G21 G90\nG0 Z15\nG0 X0 Y0\nG1 Z-3 F300\nG1 X10\nG0 Z15\n");
  const r = jobHeight(g.travelExtent, wco19);
  assert.equal(r.level, "high");
  assert.equal(r.text, "The file lifts Z 15.0 mm above work Z 0, but the top of travel is 12.0 mm above it: higher would push the bit out.");
  assert.match(jobHeight(g.travelExtent, wco19, "in").text, /lifts Z 0.591 in above work Z 0, but the top of travel is 0.472 in/);
  assert.equal(jobHeight(readGcode("G0 Z5\nG1 Z-3\n").travelExtent, wco19).level, "ok");
  assert.equal(jobHeight(readGcode("G0 Z12\nG1 Z-3\n").travelExtent, wco19).level, "ok");   // right at the top is fine
  // Set Z manually low down: more room
  assert.equal(jobHeight(g.travelExtent, { x: 0, y: 0, z: -40 }).level, "ok");
  assert.equal(jobHeight(null, wco19), null);
  assert.equal(jobHeight(g.travelExtent, null), null);
});

test("zJog: Z jogs stop at the top of travel (machine Z 0) and Z_TRAVEL below it", () => {
  assert.deepEqual(zJog(5, -20), { dz: 5, end: null });           // room: whole step
  assert.deepEqual(zJog(1270, -12), { dz: 12, end: "top" });      // 50 in up: only to the beam
  assert.deepEqual(zJog(10, 0), { dz: 0, end: "top" });           // already at the top: nothing to send
  assert.deepEqual(zJog(-10, 0), { dz: -10, end: null });         // down from the top is fine
  assert.deepEqual(zJog(-20, -90), { dz: -10, end: "bottom" });   // bottom of travel
  assert.deepEqual(zJog(-5, -Z_TRAVEL), { dz: 0, end: "bottom" });
});
