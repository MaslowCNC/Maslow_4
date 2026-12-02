import { test } from "node:test";
import assert from "node:assert/strict";
import { PANELS, DEFAULT, KEY, VERSION, MIN, GAP, leaves, valid, normalize, remove, swap, move, zoneAt, neighbour, minSize, resize, at, load, save, withOptional } from "./layout.js";

const sorted = (t) => [...leaves(t)].sort();
const store = (init = {}) => {
  const m = { ...init };
  return { m, getItem: (k) => k in m ? m[k] : null, setItem: (k, v) => { m[k] = String(v); }, removeItem: (k) => { delete m[k]; } };
};

test("the default holds every panel once", () => {
  assert.ok(valid(DEFAULT));
  assert.deepEqual(sorted(DEFAULT), [...PANELS].sort());
});

test("valid rejects missing, repeated, unknown panels and bad sizes", () => {
  assert.equal(valid({ d: "row", s: [1, 1], c: ["drawing", "cards"] }), false);
  assert.equal(valid({ d: "row", s: [1, 1, 1, 1], c: ["drawing", "cards", "jog", "jog"] }), false);
  assert.equal(valid({ d: "row", s: [1, 1, 1, 1], c: ["drawing", "cards", "jog", "filez"] }), false);
  assert.equal(valid({ d: "row", s: [1, 1, 1, 1, 1], c: [...PANELS, "log"] }), false);
  assert.equal(valid({ d: "row", s: [1, 0, 1, 1], c: PANELS }), false);
  assert.equal(valid({ d: "row", s: [1, 1, 1], c: PANELS }), false);
  assert.equal(valid({ d: "diag", s: [1, 1, 1, 1], c: PANELS }), false);
  assert.equal(valid({ d: "row", s: [1, 1, 1, NaN], c: PANELS }), false);
  assert.equal(valid(null), false);
  assert.equal(valid({ d: "row", s: [1, 1, 1, 1], c: PANELS }), true);
});

test("normalize folds same-direction and single-child splits", () => {
  const t = normalize({ d: "row", s: [1, 1], c: ["a", { d: "row", s: [1, 3], c: ["b", { d: "col", s: [1], c: ["c"] }] }] });
  assert.deepEqual(t, { d: "row", c: ["a", "b", "c"], s: [1, 0.25, 0.75] });
});

test("remove collapses the split it leaves behind", () => {
  const t = remove(DEFAULT, "files");
  assert.equal(at(t, [1]), "jog");
  assert.equal(leaves(t).includes("files"), false);
  // Take the cards out too and the left column is just the drawing
  assert.equal(at(remove(t, "cards"), [0]), "drawing");
});

test("move beside a panel, and into a split of the same direction", () => {
  // Files to the left of the drawing: the drawing's column becomes a row of files and drawing
  const t = move(DEFAULT, "files", "drawing", "left");
  assert.ok(valid(t));
  assert.deepEqual(at(t, [0, 0]).c, ["files", "drawing"]);
  assert.equal(at(t, [1]), "jog");
  // The cards under the jog pad: a third item in that column, sharing the jog pad's height
  const u = move(DEFAULT, "cards", "jog", "bottom");
  assert.deepEqual(at(u, [1]).c, ["jog", "cards", "files"]);
  assert.deepEqual(at(u, [1]).s, [1.3, 1.3, 1]);
  assert.equal(at(u, [0]), "drawing");
});

test("move to the centre swaps; moving onto itself does nothing", () => {
  const t = move(DEFAULT, "jog", "drawing", "center");
  assert.equal(at(t, [0, 0]), "jog");
  assert.equal(at(t, [1, 0]), "drawing");
  assert.equal(move(DEFAULT, "jog", "jog", "left"), DEFAULT);
  assert.equal(move(DEFAULT, "nope", "jog", "left"), DEFAULT);
  assert.deepEqual(swap("a", "a", "b"), "b");
});

test("every move keeps all panels", () => {
  for (const id of PANELS) for (const target of PANELS) for (const z of ["left", "right", "top", "bottom", "center"]) {
    const t = move(DEFAULT, id, target, z);
    assert.ok(valid(t), `${id} → ${target} ${z}`);
  }
});

test("zoneAt picks the nearest edge's third, else the middle", () => {
  const r = { left: 0, top: 0, width: 300, height: 300 };
  assert.equal(zoneAt(r, 150, 150), "center");
  assert.equal(zoneAt(r, 10, 150), "left");
  assert.equal(zoneAt(r, 290, 150), "right");
  assert.equal(zoneAt(r, 150, 5), "top");
  assert.equal(zoneAt(r, 150, 295), "bottom");
});

test("neighbour finds the panel on that side", () => {
  const rects = {
    drawing: { left: 0, top: 0, right: 600, bottom: 400 }, cards: { left: 0, top: 410, right: 400, bottom: 500 },
    jog: { left: 610, top: 0, right: 900, bottom: 300 },
    files: { left: 610, top: 310, right: 900, bottom: 500 } };
  assert.equal(neighbour(rects, "drawing", "right"), "jog");
  assert.equal(neighbour(rects, "drawing", "down"), "cards");
  assert.equal(neighbour(rects, "cards", "right"), "files");
  assert.equal(neighbour(rects, "cards", "up"), "drawing");
  assert.equal(neighbour(rects, "drawing", "left"), null);
  assert.equal(neighbour(rects, "gone", "left"), null);
});

test("minSize adds along the split and takes the largest across it", () => {
  const [w, h] = minSize({ d: "row", s: [1, 1], c: ["cards", "files"] });
  assert.equal(minSize("unknown")[0] > 0, true);
  assert.equal(w, MIN.cards[0] + MIN.files[0] + GAP);
  assert.equal(h, Math.max(MIN.cards[1], MIN.files[1]));
});

test("resize moves the edge and stops at each side's minimum", () => {
  // The two columns, 800 and 400 px wide; drag the edge 100 px right
  const t = resize(DEFAULT, [], 0, 800, 400, 100);
  assert.ok(Math.abs(t.s[0] / (t.s[0] + t.s[1]) - 900 / 1200) < 1e-9);
  assert.ok(Math.abs(t.s[0] + t.s[1] - 3.2) < 1e-9);
  // Far right: the right column keeps its minimum width (the jog pad's)
  const u = resize(DEFAULT, [], 0, 800, 400, 5000);
  const right = minSize(DEFAULT.c[1])[0];
  assert.ok(Math.abs(u.s[1] / (u.s[0] + u.s[1]) * 1200 - right) < 1e-9);
  // Far left: the left column keeps its minimum
  const v = resize(DEFAULT, [], 0, 800, 400, -5000);
  assert.ok(Math.abs(v.s[0] / (v.s[0] + v.s[1]) * 1200 - minSize(DEFAULT.c[0])[0]) < 1e-9);
  // Nested: the drawing / cards edge in the left column
  const w = resize(DEFAULT, [0], 0, 400, 120, -50);
  assert.ok(Math.abs(at(w, [0]).s[0] / (at(w, [0]).s[0] + at(w, [0]).s[1]) - 350 / 520) < 1e-9);
  assert.equal(resize(DEFAULT, [], 5, 1, 1, 1), DEFAULT);
  assert.equal(resize(DEFAULT, [0, 0], 0, 1, 1, 1), DEFAULT);
});

test("load falls back to the default when the saved layout is missing, bad or out of date", () => {
  assert.equal(load(store()), DEFAULT);
  assert.equal(load(store({ [KEY]: "{not json" })), DEFAULT);
  assert.equal(load(store({ [KEY]: JSON.stringify({ v: VERSION + 1, tree: DEFAULT }) })), DEFAULT);
  // Version 1 had the log as a panel
  const v1 = { d: "row", s: [2.2, 1], c: [{ d: "col", s: [3.4, 1], c: ["drawing", "cards"] }, { d: "col", s: [2.6, 1, 1], c: ["jog", "files", "log"] }] };
  assert.equal(load(store({ [KEY]: JSON.stringify({ v: 1, tree: v1 }) })), DEFAULT);
  const renamed = JSON.parse(JSON.stringify(DEFAULT).replace('"files"', '"filelist"'));
  assert.equal(load(store({ [KEY]: JSON.stringify({ v: VERSION, tree: renamed }) })), DEFAULT);
  assert.equal(load({ getItem() { throw new Error("blocked"); } }), DEFAULT);
  assert.equal(load(undefined), DEFAULT);
});

test("save and load round-trip; saving the default forgets it; failures are quiet", () => {
  const s = store(), t = move(DEFAULT, "cards", "jog", "top");
  save(s, t);
  assert.deepEqual(load(s), t);
  save(s, DEFAULT);
  assert.equal(s.m[KEY], undefined);
  assert.doesNotThrow(() => save({ setItem() { throw new Error("full"); }, removeItem() { throw new Error("x"); } }, t));
});

test("the Macros panel is optional: shown between the jog pad and the files only while there are macros, and kept where it was moved", () => {
  const shown = withOptional(DEFAULT, { macros: true });
  assert.ok(valid(shown));
  assert.deepEqual(at(shown, [1]).c, ["jog", "macros", "files"]);
  assert.deepEqual(at(shown, [1]).s, [2.6, 0.5, 0.5]);   // the jog pad keeps its space
  assert.equal(withOptional(DEFAULT, { macros: false }), DEFAULT);
  assert.deepEqual(leaves(withOptional(shown, { macros: false })), leaves(DEFAULT));
  // Moved beside the drawing and saved: it stays there, and a saved tree holding it loads
  const moved = move(shown, "macros", "drawing", "left");
  assert.equal(withOptional(moved, { macros: true }), moved);
  const st = store();
  save(st, moved);
  assert.deepEqual(load(st), normalize(moved));
  assert.equal(valid({ d: "row", s: [1, 1, 1, 1, 1, 1], c: [...PANELS, "macros", "macros"] }), false);
});
