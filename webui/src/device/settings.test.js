import { test } from "node:test";
import assert from "node:assert/strict";
import { settingError, effectiveWorkArea, parseBeltPidPreset, beltPidPresetOf, beltPidWrites, beltPidError, beltPidAfter, BELT_PID_CUSTOM } from "./settings.js";

test("settingError checks numbers against the firmware's ranges", () => {
  assert.equal(settingError("workW", 0), null);
  assert.equal(settingError("parkZ", 101), "Between -100 and 100");
  assert.equal(settingError("scaleY", NaN), "Enter a number");
  assert.equal(settingError("retractForce", 1300.5), "Enter a whole number");
});

test("a work area of 0 is 80 % × 60 % of the frame, as the firmware works it out", () => {
  const frame = { tl: [0, 2100], tr: [3000, 2100], bl: [0, 0], br: [3000, 0] };
  assert.deepEqual(effectiveWorkArea({ workW: 0, workH: 1000 }, frame), { w: 2400, h: 1000, auto: { w: true, h: false } });
  assert.equal(effectiveWorkArea({ workW: 0, workH: 0 }, null).w, null);
});

test("the belt PID preset reads back as a number or a name", () => {
  assert.equal(parseBeltPidPreset("1"), 1);
  assert.equal(parseBeltPidPreset("M4 Recommended"), 1);
  assert.equal(parseBeltPidPreset(" legacy "), 0);
  assert.equal(parseBeltPidPreset("Best"), null);
});

test("belt PID gains match a preset or are Custom", () => {
  assert.equal(beltPidPresetOf({ p: 300, i: 300, v: 20 }), 1);
  assert.equal(beltPidPresetOf({ p: 300, i: 0, v: 0 }), 0);
  assert.equal(beltPidPresetOf({ p: 250, i: 0, v: 0 }), BELT_PID_CUSTOM);
});

test("a belt PID preset is one write; Custom sends only the gains that changed", () => {
  const have = { preset: 0, p: 300, i: 0, v: 0 };
  assert.deepEqual(beltPidWrites({ preset: 1, p: 300, i: 300, v: 20 }, have), [["Maslow_Belt_PID", 1]]);
  assert.deepEqual(beltPidWrites({ preset: 0, p: 300, i: 0, v: 0 }, have), []);
  assert.deepEqual(beltPidWrites({ preset: 2, p: 300, i: 100, v: 0 }, have), [["Maslow_Belt_PID_I", 100]]);
  // Custom with Legacy's own gains still has to switch the preset
  assert.deepEqual(beltPidWrites({ preset: 2, p: 300, i: 0, v: 0 }, have), [["Maslow_Belt_PID", 2]]);
  assert.deepEqual(beltPidWrites({ preset: 2, p: 300, i: 0, v: 0 }, { ...have, preset: 2 }), []);
});

test("belt PID gains are checked only for Custom", () => {
  assert.equal(beltPidError({ preset: 1, p: NaN, i: NaN, v: NaN }), null);
  assert.equal(beltPidError({ preset: 2, p: 300, i: 300, v: 101 }), "V: between 0 and 100");
  assert.equal(beltPidError({ preset: 2, p: 300, i: NaN, v: 0 }), "I: enter a number");
  assert.equal(beltPidError({ preset: 7, p: 0, i: 0, v: 0 }), "Choose a preset");
});

test("setting a belt PID preset fills in its gains; setting a gain makes it Custom", () => {
  const have = { preset: 0, p: 300, i: 0, v: 0 };
  assert.deepEqual(beltPidAfter(have, "Maslow_Belt_PID", "1"), { preset: 1, p: 300, i: 300, v: 20 });
  assert.deepEqual(beltPidAfter(have, "Maslow_Belt_PID_V", "5"), { preset: 2, p: 300, i: 0, v: 5 });
  assert.deepEqual(beltPidAfter(have, "Maslow_Scale_X", "1"), have);
});
