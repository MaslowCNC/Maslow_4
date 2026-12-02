// Mouse, touch and keys for the 3D view, as calls to camera.js. get() returns the camera, set(cam) shows a new one.
//   one finger or the left button: turn; right or middle button, Shift + drag or two fingers: move; the wheel or a
//   pinch: zoom. Keys (on the focused view): arrows turn, Shift + arrows move, + and − zoom.
// Returns a function that removes the listeners.
import { orbit, pan, zoom } from "./camera.js";

export function attachControls(el, get, set) {
  const pts = new Map();   // pointer id → { x, y }
  let mode = null, last = null;
  const mid = () => { const p = [...pts.values()]; return { x: (p[0].x + p[1].x) / 2, y: (p[0].y + p[1].y) / 2, d: Math.hypot(p[0].x - p[1].x, p[0].y - p[1].y) }; };
  const down = (e) => {
    try { el.setPointerCapture(e.pointerId); } catch { /* not a live pointer */ }
    el.focus();
    pts.set(e.pointerId, { x: e.clientX, y: e.clientY });
    if (pts.size === 2) { mode = "two"; last = mid(); return; }
    mode = e.button === 1 || e.button === 2 || e.shiftKey ? "pan" : "orbit";
    last = { x: e.clientX, y: e.clientY };
  };
  const move = (e) => {
    if (!pts.has(e.pointerId)) return;
    pts.set(e.pointerId, { x: e.clientX, y: e.clientY });
    const h = el.clientHeight;
    if (mode === "two" && pts.size === 2) {
      const m = mid();
      let c = pan(get(), m.x - last.x, m.y - last.y, h);
      if (last.d > 0 && m.d > 0) c = zoom(c, last.d / m.d);
      last = m; set(c);
    } else if (mode === "orbit" || mode === "pan") {
      const dx = e.clientX - last.x, dy = e.clientY - last.y;
      last = { x: e.clientX, y: e.clientY };
      set(mode === "pan" ? pan(get(), dx, dy, h) : orbit(get(), dx, dy));
    }
  };
  const up = (e) => {
    pts.delete(e.pointerId);
    // Lifting one of two fingers carries on turning with the other, from where it is
    if (pts.size === 1) { mode = "orbit"; last = [...pts.values()][0]; } else if (!pts.size) mode = null;
  };
  const wheel = (e) => { e.preventDefault(); set(zoom(get(), Math.exp(Math.max(-1, Math.min(1, e.deltaY / 300))))); };
  const key = (e) => {
    const step = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1] }[e.key];
    let c = null;
    if (step) c = e.shiftKey ? pan(get(), step[0] * 40, step[1] * 40, el.clientHeight) : orbit(get(), step[0] * 30, step[1] * 30);
    else if (e.key === "+" || e.key === "=") c = zoom(get(), 0.8);
    else if (e.key === "-" || e.key === "_") c = zoom(get(), 1.25);
    if (c) { e.preventDefault(); set(c); }
  };
  const menu = (e) => e.preventDefault();
  const on = [["pointerdown", down], ["pointermove", move], ["pointerup", up], ["pointercancel", up], ["wheel", wheel], ["keydown", key], ["contextmenu", menu]];
  on.forEach(([n, f]) => el.addEventListener(n, f, n === "wheel" ? { passive: false } : undefined));
  return () => on.forEach(([n, f]) => el.removeEventListener(n, f));
}
