import { useEffect, useLayoutEffect, useMemo, useRef, useState } from "preact/hooks";
import { createRenderer } from "../view3d/renderer.js";
import { attachControls } from "../view3d/controls.js";
import { fit, VIEWS } from "../view3d/camera.js";
import { mul, scale, translate } from "../view3d/math.js";
import { boxLines, cross3 } from "../view3d/shapes.js";
import { buildToolpath, runChunked, cutUpTo, pointAt } from "../view3d/toolpath.js";
import { fmtU } from "../units.js";
import { useUnits } from "./parts.jsx";
import "./view3d.css";

// The drawing's 3D tab. View3D is the general part: any line groups (view3d/renderer.js) with a camera that turns,
// moves and zooms, preset views and Fit. Toolpath3D feeds it the chosen file.

// A colour token from the page's CSS (#rrggbb) as [r, g, b, a]
const tok = (st, name, a = 1) => {
  const h = st.getPropertyValue(name).trim().replace("#", "");
  return h.length === 6 ? [0, 2, 4].map(i => parseInt(h.slice(i, i + 2), 16) / 255).concat(a) : [0.5, 0.5, 0.5, a];
};

// The page's colours, read again when the theme (Settings › Display) changes
function usePalette(ref) {
  const [pal, setPal] = useState(null);
  useLayoutEffect(() => {
    const el = ref.current;
    if (!el) return;
    const theme = el.closest(".appshell")?.dataset.panels || "";
    if (pal?.theme === theme) return;
    const st = getComputedStyle(el);
    setPal({ theme, bg: tok(st, "--panel"), lilac: tok(st, "--lilac"), deep: tok(st, "--temp"), muted: tok(st, "--muted"),
      x: tok(st, "--danger"), y: tok(st, "--ready"), z: tok(st, "--setup"), bit: tok(st, "--ready") });
  });
  return pal;
}

/**
 * A 3D view of line groups. groups: renderer.js groups; box: what Fit and the preset views frame ({ min, max });
 * fitKey: when it changes the view fits again (a new file); bg: [r, g, b]. children are drawn over the view.
 */
export function View3D({ groups, box, fitKey, bg, label, children }) {
  const canvas = useRef(null), r = useRef(null), cam = useRef(null), scene = useRef(null);
  const [state, setState] = useState("ok");   // "ok", "none" (no WebGL) or "lost"
  const aspect = () => { const c = canvas.current; return c && c.clientHeight ? c.clientWidth / c.clientHeight : 1; };
  const show = () => cam.current && r.current?.draw({ ...scene.current, camera: cam.current });
  const set = (c) => { cam.current = c; show(); };
  useEffect(() => {
    const c = canvas.current;
    r.current = createRenderer(c, { onLost: (l) => setState(l ? "lost" : "ok") });
    if (!r.current) { setState("none"); return; }
    const off = attachControls(c, () => cam.current, set);
    return () => { off(); r.current.destroy(); r.current = null; };
  }, []);
  // A new fitKey (another file) fits the view again from Iso; a changed box (Z stretched) keeps the view
  useEffect(() => {
    if (!box) return;
    const c = cam.current;
    cam.current = c && c.key === fitKey ? { ...c, r: fit(box).r } : { ...fit(box, aspect(), VIEWS.iso), key: fitKey };
    show();
  }, [fitKey, box]);
  scene.current = { bg, groups };
  useEffect(show, [groups, bg]);
  const view = (v) => () => { if (box) set({ ...fit(box, aspect(), v || cam.current), key: fitKey }); };
  if (state === "none") return <div class="visempty">This browser has no WebGL, so there's no 3D view. The Toolpath tab shows the file in 2D.</div>;
  return <div class="v3d">
    <canvas ref={canvas} tabindex="0" role="img" aria-label={`${label}. Drag to turn, right-drag, Shift-drag or two fingers to move, wheel or pinch to zoom; arrow keys turn, Shift and arrows move, + and − zoom.`} />
    {state === "lost" && <div class="visempty v3d-lost">The 3D view paused while the graphics reset. It comes back by itself.</div>}
    <div class="v3d-bar">{children}<span class="v3d-views" role="group" aria-label="View">
      {[["Top", VIEWS.top], ["Front", VIEWS.front], ["Iso", VIEWS.iso], ["Fit", null]].map(([n, v]) =>
        <button type="button" class="tgl" onClick={view(v)} title={v ? `${n} view` : "Fit the drawing to the view"}>{n}</button>)}</span></div>
  </div>;
}

// The built toolpath for the chosen file, kept while the file stays chosen (switching tabs doesn't build it again)
let built = { g: null, value: null };
const base = (f) => String(f || "").split("/").pop();

/**
 * The chosen file in 3D: cutting moves shaded by depth (lilac at the top of the work, orange at the deepest cut),
 * rapids faint, the file's extent as a box down to the stock thickness, and the user's home as X / Y / Z axes.
 * During a job the part already cut is bright, the rest faint, and a cross marks where the running line is.
 */
export function Toolpath3D({ d }) {
  const u = useUnits(), wrap = useRef(null), pal = usePalette(wrap);
  const g = d.gcode?.status === "ready" && d.gcode.moves?.length ? d.gcode : null;
  const [tp, setTp] = useState(() => (built.g === g ? built.value : null));
  const [pct, setPct] = useState(0);
  const [zx, setZx] = useState(1);   // Z exaggeration
  const [rapids, setRapids] = useState(true);
  useEffect(() => {
    if (!g) return;
    if (built.g === g) { setTp(built.value); return; }
    setTp(null); setPct(0);
    const e = g.travelExtent, ac = new AbortController(), t0 = performance.now();
    const size = e ? Math.hypot(e.max.x - e.min.x, e.max.y - e.min.y, e.max.z - e.min.z) || 1 : 1;
    runChunked(buildToolpath(g.moves, { size }), { signal: ac.signal, onProgress: setPct }).then((v) => {
      v.ms = Math.round(performance.now() - t0);
      built = { g, value: v }; setTp(v);
    }, () => { /* cancelled: another file */ });
    return () => ac.abort();
  }, [g]);

  const e = g?.extent || g?.travelExtent;
  const depth = e ? Math.min(e.min.z, 0) : 0, bottom = Math.min(depth, -(d.stock || 0));
  // The scene's fixed parts: rebuilt only for a new file, a new theme or Z exaggeration
  const fixed = useMemo(() => {
    if (!tp || !pal || !e) return null;
    const zs = scale(1, 1, zx), size = Math.max(e.max.x - e.min.x, e.max.y - e.min.y, 1);
    const tint = depth < 0 ? { z: [0, depth], color: pal.deep } : null, faint = (c) => [c[0], c[1], c[2], 0.28];
    const a = size / 8;
    return {
      zs, tint, faintTint: tint && { ...tint, color: faint(pal.deep) }, faintCut: faint(pal.lilac),
      box: { min: { ...e.min, z: Math.min(bottom, e.min.z) * zx }, max: { ...e.max, z: Math.max(e.max.z, 0) * zx } },
      cut: { name: "cut", lines: tp.cut, color: pal.lilac, tint, matrix: zs },
      rapid: { name: "rapids", lines: tp.rapid, color: [...pal.muted.slice(0, 3), 0.3], matrix: zs },
      stock: { name: "extent", lines: boxLines({ x: e.min.x, y: e.min.y, z: bottom }, { x: e.max.x, y: e.max.y, z: 0 }), color: [...pal.muted.slice(0, 3), 0.6], matrix: zs },
      home: { name: "home", lines: new Float32Array([0, 0, 0, a, 0, 0, 0, 0, 0, 0, a, 0, 0, 0, 0, 0, 0, a]), color: pal.x,
        ranges: [{ start: 0, count: 1, color: pal.x }, { start: 1, count: 1, color: pal.y }, { start: 2, count: 1, color: pal.z }] },
      bitLines: cross3(a * 0.6)
    };
  }, [tp, pal, zx, bottom]);

  // The running job's line, when it's this file
  const line = fixed && d.job && base(d.job.file) === base(g.file) && d.job.line > 0 ? d.job.line : null;
  const done = line == null ? null : cutUpTo(tp.cutLine, line);
  const at = line == null ? null : pointAt(g.moves, line);
  const groups = useMemo(() => {
    if (!fixed) return null;
    const n = tp.cutLine.length, f = fixed;
    const cut = done == null ? f.cut
      : { ...f.cut, ranges: [{ start: 0, count: done }, { start: done, count: n - done, color: f.faintCut, tint: f.faintTint }] };
    const bit = at && { name: "bit", lines: f.bitLines, color: pal.bit, matrix: mul(f.zs, translate(at.x, at.y, at.z)) };
    return [f.stock, f.home, rapids && f.rapid, cut, bit];
  }, [fixed, done, at?.x, at?.y, at?.z, rapids]);

  const st = d.gcode?.status;
  let body;
  if (!g) body = <div class="visempty">{st === "reading" ? "Reading the file…" : st === "failed" ? `Couldn't read the file: ${d.gcode.detail || "unknown error"}`
    : st === "ready" ? "This file has no moves to show" : "Choose a file to see its toolpath in 3D"}</div>;
  else if (!groups) body = <div class="visempty">Preparing the 3D view… {Math.round(pct * 100)} %</div>;
  else body = <View3D groups={groups} box={fixed.box} fitKey={g} bg={pal.bg} label={`3D view of ${base(g.file)}`}>
    {depth < 0 && <span class="v3d-depth" title={`${tp.segments.toLocaleString()} segments, built in ${tp.ms} ms`}>0<i />{fmtU(depth, u)}</span>}
    <button type="button" class={`tgl${rapids ? " on" : ""}`} aria-pressed={rapids} onClick={() => setRapids(!rapids)} title="Show rapid moves (G0)">Rapids</button>
    <button type="button" class={`tgl${zx > 1 ? " on" : ""}`} aria-pressed={zx > 1} onClick={() => setZx(zx > 1 ? 1 : 5)} title="Stretch depth 5 times, to see shallow cuts">Z ×5</button>
  </View3D>;
  return <div class="v3d-wrap" ref={wrap}>{body}</div>;
}
