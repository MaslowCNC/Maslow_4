// Dev-only demo of the 3D renderer (src/view3d), at http://localhost:<port>/demo/demo3d.html with the dev server
// running. Not part of the board build (Vite builds index.html only). It shows:
// - the hidden-line pass: a box given as lines plus triangles hides the lines behind it (toggle "Hidden lines");
// - a model loaded from a file, as line art would come from the board's flash (demo-model.json, model.js format);
// - a group moved by keyframes (keyframes.js), drawn only while it moves.
import { createRenderer } from "../src/view3d/renderer.js";
import { attachControls } from "../src/view3d/controls.js";
import { fit, VIEWS } from "../src/view3d/camera.js";
import { boxLines, boxTris } from "../src/view3d/shapes.js";
import { loadModel, bounds } from "../src/view3d/model.js";
import { sample } from "../src/view3d/keyframes.js";

const canvas = document.getElementById("c"), note = document.getElementById("note");
const r = createRenderer(canvas);
if (!r) note.textContent = "No WebGL in this browser";

const lilac = [0.77, 0.64, 0.84, 1], bg = [0.137, 0.157, 0.196];
const a = { x: -20, y: -20, z: 0 }, b = { x: 20, y: 20, z: 30 };
const body = { name: "box", lines: boxLines(a, b), tris: boxTris(a, b), fill: null, color: lilac };
const lidA = { x: -20, y: -20, z: 30 }, lidB = { x: 20, y: 20, z: 34 };
const lid = { name: "lid", lines: boxLines(lidA, lidB), tris: boxTris(lidA, lidB), fill: null, color: [0.94, 0.53, 0.24, 1] };
// A grid of lines through and behind the box: the part inside or behind it should vanish with hidden lines on
const g = [];
for (let i = -60; i <= 60; i += 10) g.push(i, -60, 10, i, 60, 10, -60, i, 10, 60, i, 10);
const grid = { name: "grid", lines: new Float32Array(g), color: [0.67, 0.64, 0.7, 0.8] };
const groups = [body, lid, grid];
let cam = fit(bounds(groups), canvas.clientWidth / canvas.clientHeight, VIEWS.iso);
const draw = () => r?.draw({ bg, camera: cam, groups });
attachControls(canvas, () => cam, (c) => { cam = c; draw(); });

// The lid opens on a hinge along its back edge, then closes
const track = [{ t: 0, turn: 0, axis: [1, 0, 0], about: [0, 20, 30] }, { t: 1, turn: -1.4 }, { t: 2, turn: -1.4 }, { t: 3, turn: 0 }];
document.getElementById("play").onclick = () => {
  const t0 = performance.now();
  const step = () => {
    const t = (performance.now() - t0) / 1000;
    lid.matrix = sample(track, t); draw();
    if (t < 3) requestAnimationFrame(step);
  };
  step();
};
const toggle = (id, fn) => { const el = document.getElementById(id); el.onclick = () => { const on = el.getAttribute("aria-pressed") !== "true"; el.setAttribute("aria-pressed", on); fn(on); draw(); }; };
toggle("hidden", (on) => { for (const x of [body, lid]) x.tris = on ? boxTris(...(x === body ? [a, b] : [lidA, lidB])) : undefined; });
toggle("fill", (on) => { for (const x of [body, lid]) x.fill = on ? [0.2, 0.24, 0.3, 1] : null; });

// A model from a file, beside the box
loadModel(new URL("./demo-model.json", import.meta.url)).then((m) => {
  for (const x of m) x.matrix = new Float32Array([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 70, 0, 0, 1]);
  groups.push(...m);
  note.textContent = `Loaded demo-model.json: ${m.map(x => x.name).join(", ")}`;
  draw();
}, (e) => { note.textContent = `Model: ${e.message}`; });
draw();
