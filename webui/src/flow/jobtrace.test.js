import { test } from "node:test";
import assert from "node:assert/strict";
import { actualPosition, frameCentre, createJobTrace } from "./jobtrace.js";

// The 2026-11-12 Find anchors result (BL at 0, 0), as d.frame has it
const FRAME = { tl: [45.367, 1671.618], tr: [2964.85, 1829.713], bl: [0, 0], br: [2924.499, 0] };

// Belt errors (encoder minus target) for a sled that is at pos + off instead of pos
function errorsFor(pos, off) {
  const c = frameCentre(FRAME);
  const len = (p, [ax, ay]) => Math.hypot(p.x + c.x - ax, p.y + c.y - ay);
  const actual = { x: pos.x + off.x, y: pos.y + off.y };
  return [FRAME.tl, FRAME.tr, FRAME.bl, FRAME.br].map((a) => len(actual, a) - len(pos, a));
}

test("no belt error gives the commanded position", () => {
  assert.deepEqual(actualPosition({ x: 100, y: -50, z: 2 }, [0, 0, 0, 0], FRAME), { x: 100, y: -50, z: 2 });
});

test("the belt errors give the sled's offset", () => {
  for (const [off, pos] of [[{ x: 1, y: 0 }, { x: 0, y: 0 }], [{ x: 0, y: -0.7 }, { x: -500, y: -250 }], [{ x: -0.6, y: 0.55 }, { x: -493, y: -130 }]]) {
    const p = actualPosition({ ...pos, z: 0 }, errorsFor(pos, off), FRAME);
    assert.ok(Math.abs(p.x - pos.x - off.x) < 1e-3 && Math.abs(p.y - pos.y - off.y) < 1e-3, JSON.stringify({ off, pos, p }));
  }
});

test("missing belt errors or anchors give no position", () => {
  assert.equal(actualPosition({ x: 0, y: 0, z: 0 }, [0, 0, null, 0], FRAME), null);
  assert.equal(actualPosition({ x: 0, y: 0, z: 0 }, null, FRAME), null);
  assert.equal(actualPosition({ x: 0, y: 0, z: 0 }, [0, 0, 0, 0], null), null);
});

const state = (x, job = true) => ({ pos: { x, y: 0, z: -3 }, beltError: [0, 0, 0, 0], frame: FRAME, job: job ? { file: "test.nc" } : null });

test("records only while a job runs, and keeps the trace until the next job", () => {
  const t = createJobTrace({});
  t.add(state(0, false));
  t.add(state(0)); t.add(state(5)); t.add(state(10, false));
  assert.deepEqual(t.points().map((p) => p.x), [0, 5]);
  t.add(state(20));
  assert.deepEqual(t.points().map((p) => p.x), [20]);
});

test("skips reports that didn't move; clear empties it and bumps the version", () => {
  const t = createJobTrace({});
  t.add(state(0)); t.add(state(0.01));
  assert.equal(t.points().length, 1);
  const v = t.version;
  let told = 0;
  t.subscribe(() => told++);
  t.clear();
  assert.equal(t.points().length, 0);
  assert.ok(t.version > v);
  assert.equal(told, 1);
});

test("follows the device it's given", () => {
  let fn;
  const t = createJobTrace({ device: { subscribe: (f) => { fn = f; } } });
  fn(state(0)); fn(state(3));
  assert.equal(t.points().length, 2);
});
