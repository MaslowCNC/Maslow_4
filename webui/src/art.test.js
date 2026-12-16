import { test } from "node:test";
import assert from "node:assert/strict";
import { toolpathFit, toolpathView, traceSvg } from "./art.js";

const g = {
  extent: { min: { x: 0, y: 0 }, max: { x: 100, y: 50 } },
  moves: [{ line: 1, from: { x: 0, y: 0 }, to: { x: 100, y: 0 } }, { line: 2, from: { x: 100, y: 0 }, to: { x: 100, y: 50 } }]
};

test("zooming scales about the view's middle, which is the file's centre unless given", () => {
  const fit = toolpathFit(g), z = toolpathFit(g, { zoom: 4 });
  assert.equal(z.k, fit.k * 4);
  assert.equal(z.X(50), fit.X(50));   // the middle stays put
  const moved = toolpathFit(g, { zoom: 4, cx: 0, cy: 0 });
  assert.equal(moved.X(0), moved.W / 2);
  assert.equal(moved.Y(0), moved.H / 2);
});

test("a zoomed view leaves out what's wholly off the drawing", () => {
  // At 64x about the bottom-left corner only the first move's start is near the view
  const svg = toolpathView(g, null, null, "mm", { zoom: 64, cx: 0, cy: 0 });
  assert.match(svg, /M205\.0 135\.0L/);
  assert.doesNotMatch(svg, /M[\d.]+ [\d.]+L[\d.]+ [\d.]+M/);   // the second move is out of view, not drawn
});

test("the trace is drawn in work coordinates, from machine ones less the work offset", () => {
  const fit = toolpathFit(g);
  const svg = traceSvg(g, [{ x: 10, y: 10 }, { x: 60, y: 10 }], { x: 10, y: 10 });
  assert.ok(svg.includes(`M${fit.X(0).toFixed(1)} ${fit.Y(0).toFixed(1)}L${fit.X(50).toFixed(1)} ${fit.Y(0).toFixed(1)}`), svg);
  assert.doesNotMatch(traceSvg(g, [{ x: 0, y: 0 }], { x: 0, y: 0 }), /<path/);
});
