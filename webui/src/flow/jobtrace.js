// Where the machine thinks it went during a job, for the red trace over the Toolpath view (the current UI's
// ESP3D-WEBUI/www/js/job-trace.js).
//
// Each status report carries the commanded position (MPos, from the step counters: the planned path at that moment)
// and each belt's position error (BE: encoder minus target, mm). A belt that is e mm longer than its target puts the
// sled about e mm further from that anchor, so the encoder-implied position is MPos plus the least-squares XY offset
// that explains the four belt errors. This is what the encoders say, not what the bit did: anything after the spools
// (belt stretch, sled friction, tilt) is invisible here.
//
// Points are machine coordinates (mm). A trace starts when a job starts and stays until the next one, or until
// clear(). Nothing is added to the firmware: MPos and BE are in every report, and the device puts them in its state
// as pos and beltError; the anchors are d.frame.

const MAX_POINTS = 200000;   // ~3 h of reports at 50 ms; the oldest are dropped beyond this
const MIN_STEP_MM = 0.02;    // skip reports that didn't move, so a pause doesn't pile up points

/** Where the anchor diagonals cross: machine 0, 0 (MaslowKinematics::calculateCenter). frame: { tl, tr, bl, br: [x, y] }. */
export function frameCentre(f) {
  const A = (f.tr[1] - f.bl[1]) / (f.tr[0] - f.bl[0]);
  const B = (f.br[1] - f.tl[1]) / (f.br[0] - f.tl[0]);
  const x = (f.br[1] - B * f.br[0] + A * f.tr[0] - f.tr[1]) / (A - B);
  return { x, y: A * (x - f.tr[0]) + f.tr[1] };
}

/**
 * The encoder-implied position for one report, or null if the inputs can't give one. pos: { x, y, z } machine
 * position, mm; errors: [TL, TR, BL, BR] belt errors, mm (encoder minus target); frame: { tl, tr, bl, br: [x, y] }.
 */
export function actualPosition(pos, errors, frame) {
  if (!pos || !errors || !frame) return null;
  if (!errors.every(Number.isFinite) || ![pos.x, pos.y].every(Number.isFinite)) return null;
  const c = frameCentre(frame);
  const px = pos.x + c.x, py = pos.y + c.y;
  // Normal equations of u_i · d = e_i, u_i the unit vector from anchor i to the sled
  let sxx = 0, sxy = 0, syy = 0, bx = 0, by = 0;
  [frame.tl, frame.tr, frame.bl, frame.br].forEach(([ax, ay], i) => {
    const dx = px - ax, dy = py - ay, len = Math.hypot(dx, dy);
    const ux = dx / len, uy = dy / len;
    sxx += ux * ux; sxy += ux * uy; syy += uy * uy;
    bx += ux * errors[i]; by += uy * errors[i];
  });
  const det = sxx * syy - sxy * sxy;
  if (!Number.isFinite(det) || Math.abs(det) < 1e-9) return null;
  return { x: pos.x + (syy * bx - sxy * by) / det, y: pos.y + (sxx * by - sxy * bx) / det, z: pos.z };
}

/**
 * Records the trace from the device's state. points() is the trace so far (machine coordinates); version goes up with
 * every change, so a drawing can tell when to redraw. subscribe(fn) calls fn on each change.
 */
export function createJobTrace({ device }) {
  let points = [], version = 0, running = false;
  const listeners = new Set();
  const changed = () => { version++; listeners.forEach((fn) => fn()); };
  const clear = () => { points = []; changed(); };
  const add = (d) => {
    const now = !!d.job;
    if (now && !running) points = [];   // a new job (or a Continue) starts a new trace
    running = now;
    if (!now) return;
    const p = actualPosition(d.pos, d.beltError, d.frame);
    if (!p) return;
    const last = points[points.length - 1];
    if (last && Math.hypot(p.x - last.x, p.y - last.y, p.z - last.z) < MIN_STEP_MM) return;
    points.push(p);
    if (points.length > MAX_POINTS) points.splice(0, MAX_POINTS / 10);
    changed();
  };
  if (device) device.subscribe(add);
  return {
    add, clear,
    points: () => points,
    get version() { return version; },
    subscribe(fn) { listeners.add(fn); return () => listeners.delete(fn); }
  };
}
