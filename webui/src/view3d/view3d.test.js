// Tests for the 3D renderer's pure parts: math.js, camera.js, shapes.js, model.js, keyframes.js and toolpath.js.
// Run with `npm test` (node --test, no dependencies). The WebGL part (renderer.js, controls.js) is checked in the
// browser: the dev-only demo at /demo3d.html shows the hidden-line pass.
import { test } from "node:test";
import assert from "node:assert/strict";
import { ident, mul, translate, scale, rotate, apply, perspective, lookAt } from "./math.js";
import { VIEWS, FOV, fit, matrices, orbit, pan, zoom, eye } from "./camera.js";
import { boxLines, boxTris, cross3 } from "./shapes.js";
import { parseModel, loadModel, bounds } from "./model.js";
import { sample } from "./keyframes.js";
import { buildToolpath, runChunked, cutUpTo, pointAt } from "./toolpath.js";
import { readGcode } from "../gcode/reader.js";

const near = (a, b, tol = 1e-4, msg = "") => assert.ok(Math.abs(a - b) < tol, `${msg} expected ${b}, got ${a}`);
const nearAll = (a, b, tol, msg) => { assert.equal(a.length, b.length); a.forEach((v, i) => near(v, b[i], tol, `${msg}[${i}]`)); };
const drain = (gen) => { for (;;) { const r = gen.next(); if (r.done) return r.value; } };

test("matrices: identity, order of mul, translate, scale, rotate", () => {
  nearAll(apply(ident(), [1, 2, 3]), [1, 2, 3]);
  // b applies first: scale, then move
  nearAll(apply(mul(translate(10, 0, 0), scale(2, 2, 2)), [1, 1, 1]), [12, 2, 2]);
  nearAll(apply(mul(scale(2, 2, 2), translate(10, 0, 0)), [1, 1, 1]), [22, 2, 2]);
  nearAll(apply(rotate([0, 0, 1], Math.PI / 2), [1, 0, 0]), [0, 1, 0], 1e-6, "Z turn");
  nearAll(apply(rotate([1, 0, 0], Math.PI / 2), [0, 1, 0]), [0, 0, 1], 1e-6, "X turn");
  nearAll(apply(rotate([0, 0, 5], Math.PI), [1, 0, 0]), [-1, 0, 0], 1e-6, "axis length doesn't matter");
});

test("lookAt and perspective put the target at the centre, nearer points at smaller depth", () => {
  const v = lookAt([0, -10, 0], [0, 0, 0], [0, 0, 1]);
  nearAll(apply(v, [0, 0, 0]), [0, 0, -10]);
  nearAll(apply(v, [1, 0, 0]), [1, 0, -10], 1e-5, "X is right");
  nearAll(apply(v, [0, 0, 1]), [0, 1, -10], 1e-5, "Z is up");
  const m = mul(perspective(FOV, 1, 1, 100), v);
  const c = apply(m, [0, 0, 0]);
  near(c[0], 0); near(c[1], 0);
  assert.ok(apply(m, [0, -5, 0])[2] < c[2], "closer is less deep");
  assert.ok(Math.abs(apply(m, [0, 0, 0])[2]) < 1, "inside the clip range");
});

test("preset views: Top shows X right and Y up, Front shows Z up, Iso from the front right above", () => {
  const box = { min: { x: 0, y: 0, z: -10 }, max: { x: 100, y: 50, z: 0 } };
  const top = matrices(fit(box, 2, VIEWS.top), 2), front = matrices(fit(box, 2, VIEWS.front), 2);
  assert.ok(apply(top, [100, 25, -5])[0] > apply(top, [0, 25, -5])[0], "top: X right");
  assert.ok(apply(top, [50, 50, -5])[1] > apply(top, [50, 0, -5])[1], "top: Y up");
  assert.ok(apply(front, [50, 25, 0])[1] > apply(front, [50, 25, -10])[1], "front: Z up");
  assert.ok(apply(front, [100, 25, -5])[0] > apply(front, [0, 25, -5])[0], "front: X right");
  const e = eye(fit(box, 1, VIEWS.iso));
  assert.ok(e[0] > 50 && e[1] < 25 && e[2] > 0, `iso eye ${e}`);
});

test("fit keeps the whole box on screen, whatever the aspect", () => {
  const box = { min: { x: -200, y: -100, z: -20 }, max: { x: 300, y: 100, z: 5 } };
  for (const aspect of [0.4, 1, 2.5]) for (const view of Object.values(VIEWS)) {
    const m = matrices(fit(box, aspect, view), aspect);
    for (let i = 0; i < 8; i++) {
      const p = apply(m, [i & 1 ? 300 : -200, i & 2 ? 100 : -100, i & 4 ? 5 : -20]);
      assert.ok(p.every(v => Math.abs(v) <= 1), `aspect ${aspect}: corner ${i} at ${p}`);
    }
  }
  near(fit({ min: { x: 1, y: 1, z: 1 }, max: { x: 1, y: 1, z: 1 } }).r, 0.5, 1e-9, "a point still gets a size");
});

test("orbit, pan and zoom", () => {
  const c = fit({ min: { x: 0, y: 0, z: 0 }, max: { x: 10, y: 10, z: 0 } }, 1, VIEWS.iso);
  const o = orbit(c, 100, 0);
  assert.ok(o.yaw < c.yaw && o.pitch === c.pitch);
  assert.equal(orbit(c, 0, -100000).pitch, -Math.PI / 2, "pitch stops at straight up");
  assert.equal(orbit(c, 0, 100000).pitch, Math.PI / 2, "and straight down");
  // Panning moves the target in the screen plane, so the target's screen point follows the pointer
  const top = fit({ min: { x: 0, y: 0, z: 0 }, max: { x: 10, y: 10, z: 0 } }, 1, VIEWS.top), p = pan(top, 50, 0, 500);
  assert.ok(p.target[0] < top.target[0], "dragging right moves the view left over the work");
  near(p.target[2], top.target[2]);
  const before = apply(matrices(top, 1), [5, 5, 0])[0], after = apply(matrices(p, 1), [5, 5, 0])[0];
  near(after - before, 50 / 250, 1e-3, "50 px of 500 is 0.2 of clip space");
  assert.ok(zoom(c, 0.5).dist < c.dist);
  assert.ok(zoom(c, 1e-9).dist > 0, "zoom has limits");
});

test("box shapes: 12 edges, 12 triangles that face out, a 3-line cross", () => {
  const a = { x: 0, y: 0, z: 0 }, b = { x: 2, y: 3, z: 4 };
  assert.equal(boxLines(a, b).length, 12 * 6);
  const t = boxTris(a, b);
  assert.equal(t.length, 12 * 9);
  // Each triangle's normal points away from the box's centre (counter-clockwise from outside)
  for (let i = 0; i < t.length; i += 9) {
    const p = [0, 1, 2].map(k => [t[i + 3 * k], t[i + 3 * k + 1], t[i + 3 * k + 2]]);
    const u = p[1].map((v, j) => v - p[0][j]), v = p[2].map((x, j) => x - p[0][j]);
    const n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]];
    const mid = p.reduce((s, q) => s.map((x, j) => x + q[j] / 3), [0, 0, 0]).map((x, j) => x - [1, 1.5, 2][j]);
    assert.ok(n[0] * mid[0] + n[1] * mid[1] + n[2] * mid[2] > 0, `triangle ${i / 9} faces out`);
  }
  assert.deepEqual([...cross3(2)].slice(0, 6), [-1, 0, 0, 1, 0, 0]);
});

test("hidden-line pass: a box hides a line behind it from the front view", () => {
  // What the depth test does: the line behind the box is deeper than the box's front face where they overlap
  const box = { min: { x: -1, y: -1, z: -1 }, max: { x: 1, y: 1, z: 1 } };
  const m = matrices(fit({ min: { x: -1, y: -1, z: -1 }, max: { x: 1, y: 3, z: 1 } }, 1, VIEWS.front), 1);
  const face = apply(m, [0, -1, 0]), behind = apply(m, [0, 3, 0]);
  near(face[0], behind[0], 1e-6); assert.ok(behind[2] > face[2], "behind the front face, so hidden");
  assert.equal(boxTris(box.min, box.max).length / 9, 12);
});

test("model files: parse, check and bound", async () => {
  const g = parseModel({ v: 1, groups: [{ name: "sled", lines: [0, 0, 0, 1, 2, 3], tris: [0, 0, 0, 1, 0, 0, 0, 1, 0], fill: [0, 0, 0, 1] }, { lines: [] }] });
  assert.equal(g[0].name, "sled");
  assert.ok(g[0].lines instanceof Float32Array && g[0].tris.length === 9);
  assert.equal(g[1].name, "group 2");
  assert.equal(g[1].tris, undefined);
  assert.deepEqual(bounds(g), { min: { x: 0, y: 0, z: 0 }, max: { x: 1, y: 2, z: 3 } });
  assert.equal(bounds([{ lines: new Float32Array() }]), null);
  assert.throws(() => parseModel({ v: 2, groups: [] }), /v 1/);
  assert.throws(() => parseModel({ v: 1, groups: [{ name: "x", lines: [1, 2, 3] }] }), /6s/);
  assert.throws(() => parseModel({ v: 1, groups: [{ name: "x", lines: [1, 2, 3, 4, 5, "6"] }] }), /6s/);
  const fake = async (url) => ({ ok: url === "/art.json", status: 404, json: async () => ({ v: 1, groups: [{ name: "a", lines: [0, 0, 0, 0, 0, 1] }] }) });
  assert.equal((await loadModel("/art.json", fake))[0].name, "a");
  await assert.rejects(loadModel("/missing.json", fake), /404/);
});

test("keyframes: holds before and after, eases between, turns about a point", () => {
  const track = [{ t: 0, move: [0, 0, 0] }, { t: 2, move: [10, 0, 0] }];
  nearAll(apply(sample(track, -1), [0, 0, 0]), [0, 0, 0]);
  nearAll(apply(sample(track, 1), [0, 0, 0]), [5, 0, 0], 1e-5, "half way");
  assert.ok(apply(sample(track, 0.5), [0, 0, 0])[0] < 2.5, "eases in");
  nearAll(apply(sample(track, 5), [0, 0, 0]), [10, 0, 0]);
  const arm = [{ t: 0, turn: 0, axis: [0, 0, 1], about: [1, 0, 0] }, { t: 1, turn: Math.PI / 2 }];
  nearAll(apply(sample(arm, 1), [2, 0, 0]), [1, 1, 0], 1e-5, "turns about (1, 0, 0)");
  nearAll(apply(sample([], 1), [3, 4, 5]), [3, 4, 5]);
});

const G = `G21 G90
G0 Z5
G0 X0 Y0
G1 Z-1 F300
G1 X10
G1 X10.00001
G2 X20 Y0 I5 J0
G0 Z5
G53 G0 Z0
G0 X0 Y10
G1 Z-2
G1 Y20`;

test("toolpath: cuts and rapids apart, arcs as points, each cut segment knows its line", () => {
  const g = readGcode(G);
  const r = drain(buildToolpath(g.moves, { size: 30 }));
  // Cut segments: plunge, X10, (the 0.00001 step is merged), the arc's pieces, then plunge and Y20 after the G53 move
  assert.ok(r.cut.length / 6 > 4);
  assert.equal(r.cutLine.length, r.cut.length / 6);
  assert.deepEqual([...r.cutLine.slice(0, 2)], [4, 5]);
  assert.ok(!r.cutLine.includes(6), "the tiny move is merged into the next");
  assert.ok(r.cutLine.filter(l => l === 7).length > 3, "the arc is several segments");
  const arcEnd = r.cut.slice(6 * r.cutLine.lastIndexOf(7) + 3, 6 * r.cutLine.lastIndexOf(7) + 6);
  nearAll([...arcEnd], [20, 0, -1], 1e-4, "the arc ends where it should");
  // The arc rises above Y 0 (clockwise from X10 to X20 about X15): its highest point is near Y 5
  let maxY = 0;
  r.cutLine.forEach((l, i) => { if (l === 7) maxY = Math.max(maxY, r.cut[6 * i + 1], r.cut[6 * i + 4]); });
  near(maxY, 5, 0.05);
  assert.equal(r.rapid.length / 6, 3, "Z5 (X0 Y0 goes nowhere), the lift, X0 Y10; the G53 move is left out");
  assert.deepEqual([...r.rapid.slice(6, 12)], [20, 0, -1, 20, 0, 5], "the lift after the arc");
  assert.equal(r.segments, r.cut.length / 6 + 3);
});

test("toolpath: the cut part and the tool's point for a running line", () => {
  const g = readGcode(G);
  const r = drain(buildToolpath(g.moves, { size: 30 }));
  assert.equal(cutUpTo(r.cutLine, 0), 0);
  assert.equal(cutUpTo(r.cutLine, 5), 2);
  assert.equal(cutUpTo(r.cutLine, 999), r.cutLine.length);
  assert.equal(pointAt(g.moves, 1), null);
  assert.deepEqual(pointAt(g.moves, 5), { x: 10, y: 0, z: -1 });
  assert.deepEqual(pointAt(g.moves, 9), { x: 20, y: 0, z: 5 }, "a G53 move is skipped");
  assert.deepEqual(pointAt(g.moves, 99), { x: 0, y: 20, z: -2 });
});

test("toolpath: a big file is built in chunks and merged where points crowd", async () => {
  // 200,000 lines of tiny zig-zags, 0.01 mm apart along X over 2,000 mm
  const lines = ["G0 Z5", "G0 X0 Y0", "G1 Z-1"];
  for (let i = 0; i < 200000; i++) lines.push(`G1 X${(i * 0.01).toFixed(2)} Y${i % 2 ? 0.002 : 0}`);
  const g = readGcode(lines.join("\n"));
  let steps = 0;
  const t0 = performance.now();
  const r = await runChunked(buildToolpath(g.moves, { size: 2000, chunk: 5000 }), { ms: 5, onProgress: () => steps++ });
  const ms = performance.now() - t0;
  assert.ok(steps > 0, "paused at least once");
  assert.ok(r.cut.length / 6 < 50000, `merged to ${r.cut.length / 6} segments`);
  assert.ok(ms < 5000, `took ${ms} ms`);
  const all = drain(buildToolpath(g.moves, { size: 2000, eps: 0 }));
  assert.equal(all.cut.length / 6, 200001, "with no merging every move is a segment (and the plunge)");
});

test("runChunked stops when cancelled", async () => {
  const ac = new AbortController();
  function* forever() { for (;;) yield 0; }
  const p = runChunked(forever(), { ms: 1, signal: ac.signal });
  ac.abort();
  await assert.rejects(p, /cancelled/);
});
