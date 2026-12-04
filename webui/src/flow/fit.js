// Does the chosen job fit? Its extent (work coordinates, from the G-code reader) is placed at the user's home (WCO)
// and compared, in machine coordinates, with:
//   - the work area: Settings › Frame and belts (0 = automatic, 80 % × 60 % of the frame), centred on the frame's
//     centre plus the centre offset, as the current UI's getWorkAreaBounds() does;
//   - the frame: the rectangle inside the four anchors, centred on machine 0, 0. Past it the sled can't go.
// Plain JS, no UI code. Tests: fit.test.js. Below: the depth check (jobDepth).

import { effectiveWorkArea } from "../device/settings.js";
import { fmt, fmtU, fmtProse } from "../units.js";
import { helperZ } from "./screens.js";

// Rounding slack, as the current UI's WORK_AREA_BOUNDS_EPSILON_MM
const EPS = 0.5;

// The rectangle inside the anchors, in machine coordinates (machine 0, 0 is the middle of the anchors)
export function frameBounds(frame) {
  if (!frame) return null;
  const xs = [frame.tl[0], frame.tr[0], frame.bl[0], frame.br[0]], ys = [frame.tl[1], frame.tr[1], frame.bl[1], frame.br[1]];
  const cx = (Math.min(...xs) + Math.max(...xs)) / 2, cy = (Math.min(...ys) + Math.max(...ys)) / 2;
  return {
    minX: Math.max(frame.tl[0], frame.bl[0]) - cx, maxX: Math.min(frame.tr[0], frame.br[0]) - cx,
    minY: Math.max(frame.bl[1], frame.br[1]) - cy, maxY: Math.min(frame.tl[1], frame.tr[1]) - cy,
  };
}

export function workAreaBounds(settings = {}, frame) {
  const a = effectiveWorkArea({ workW: settings.workW ?? 0, workH: settings.workH ?? 0 }, frame);
  if (!(a.w > 0) || !(a.h > 0)) return null;
  const ox = settings.offX ?? 0, oy = settings.offY ?? 0;
  return { minX: ox - a.w / 2, maxX: ox + a.w / 2, minY: oy - a.h / 2, maxY: oy + a.h / 2 };
}

const inside = (j, b) => j.minX >= b.minX - EPS && j.maxX <= b.maxX + EPS && j.minY >= b.minY - EPS && j.maxY <= b.maxY + EPS;

// How far the job goes past b, in mm, on its worst side
const past = (j, b) => Math.max(b.minX - j.minX, j.maxX - b.maxX, b.minY - j.minY, j.maxY - b.maxY, 0);

// extent: { min: {x, y}, max: {x, y} } in work coordinates; wco: the home's machine position.
// Returns null when there's nothing to check, else { level, text, job }:
//   level "ok": inside the work area; "outside": outside the work area but inside the frame (allowed, warned);
//   "pastFrame": past the frame, where the machine can't go (Run is blocked); "unknown": no anchors yet.
export function jobFit(extent, wco, settings, frame, unit = "mm") {
  if (!extent || !wco) return null;
  const job = { minX: extent.min.x + wco.x, maxX: extent.max.x + wco.x, minY: extent.min.y + wco.y, maxY: extent.max.y + wco.y };
  const fb = frameBounds(frame);
  if (!fb) return { level: "unknown", text: "", job };
  if (!inside(job, fb)) {
    return { level: "pastFrame", job,
      text: `The job goes ${fmtU(past(job, fb), unit, "size")} past the frame, where the machine can't reach.` };
  }
  const wa = workAreaBounds(settings, frame);
  if (wa && !inside(job, wa)) {
    return { level: "outside", job,
      text: `The job goes ${fmtU(past(job, wa), unit, "size")} outside the work area, where cuts are less accurate.` };
  }
  return { level: "ok", text: "", job };
}

// Where the job sits from home (work coordinates), for the File card: "X −150 to 150, Y −100 to 100"
export function jobPlacement(extent, unit = "mm") {
  if (!extent) return "";
  const n = (v) => fmt(v, unit, "size").replace("-", "−");
  return `X ${n(extent.min.x)} to ${n(extent.max.x)}, Y ${n(extent.min.y)} to ${n(extent.max.y)}`;
}

// Can the loaded bit reach the file's deepest cut? The depth is how far the deepest cutting move goes below work Z 0
// (the reader's extent.min.z, always mm whatever the file's G20 / G21; rapids are left out). It's checked against:
//   - the bit: its stick-out (socket face to tip) less DEPTH_MARGIN, so the socket and collet nut stay clear of the
//     work. Known only when Set Z (auto) set work Z 0 from it: the stick-out typed or taken from the tool library;
//   - Z travel (Maslow Mini): machine Z 0 is the top of travel and Z goes Z_TRAVEL below it, so from work Z 0 the bit
//     can go Z_TRAVEL + wco.z deeper. Seat to work is 31 mm, so that's at least 69 mm plus the stick-out: the bit is
//     almost always the tighter limit, but a Z 0 set manually low down can make Z travel the one.
// A warning, never a block: the bit may be longer than recorded. Unknown stick-out and no Z travel: nothing to say.
// 3 mm: the stick-out is measured from the socket face, the lowest part of the spindle around the bit, and a cut
// right at the full stick-out would rub that face on the work (or on chips left on it).
export const DEPTH_MARGIN = 3;
// The Mini's Z max_travel_mm (firmware/FluidNC/data/maslow-mini.yaml); soft limits are off, so nothing else stops it
export const Z_TRAVEL = 100;

// The stick-out work Z 0 was set from, or null: a.stickout counts only while the work offset is still the one the
// Set Z helper made from it (Set Z manually or Reset Z since then changes it)
export const stickoutInUse = (stickout, wco) =>
  stickout > 0 && wco && Math.abs(wco.z - helperZ(stickout)) < 0.005 ? stickout : null;

// extent: the reader's; stickout: stickoutInUse(), or null; zTravel: the room below machine Z 0 (Z_TRAVEL on a Mini),
// or null; wco: the work offset. Returns null when there's nothing to check, else { level: "ok" | "deep", depth, reach,
// by: "bit" | "z", text }
export function jobDepth(extent, stickout, zTravel, wco, unit = "mm") {
  if (!extent || !(extent.min.z < 0)) return null;
  const depth = -extent.min.z, limits = [];
  if (stickout > 0) limits.push({ by: "bit", reach: stickout - DEPTH_MARGIN });
  if (zTravel > 0 && wco) limits.push({ by: "z", reach: zTravel + wco.z });
  if (!limits.length) return null;
  const { by, reach } = limits.reduce((m, l) => (l.reach < m.reach ? l : m));
  if (depth <= reach + 0.05) return { level: "ok", depth, reach, by, text: "" };
  const D = fmtU(depth, unit, "fine");
  return { level: "deep", depth, reach, by, text: by === "bit"
    ? `The file cuts ${D} deep, but the bit sticks out ${fmtU(stickout, unit, "fine")}: it can cut ${fmtU(Math.max(0, reach), unit, "fine")} deep, keeping ${fmtProse(DEPTH_MARGIN, unit)} clear of the spindle.`
    : `The file cuts ${D} deep, but Z can only go ${fmtU(Math.max(0, reach), unit, "fine")} below work Z 0.` };
}

// Does the file lift Z higher than the Mini can go? Machine Z 0 is where Reset Z stopped at the top-of-travel beam,
// and raising past it is how Remove tool pushes the bit out (spindle/src/main.cpp, UnloadingTool), so the room above
// work Z 0 is −wco.z: 31 mm less the stick-out after Set Z (auto), and known after Set Z manually too. The file's
// highest Z counts rapids (travelExtent), since a CAM "safe height" is usually a rapid. A warning, like the depth one.
// Returns null when there's nothing to check, else { level: "ok" | "high", height, room, text }
export function jobHeight(travelExtent, wco, unit = "mm") {
  if (!travelExtent || !wco || !(travelExtent.max.z > 0)) return null;
  const height = travelExtent.max.z, room = Math.max(0, -wco.z);
  if (height <= room + 0.05) return { level: "ok", height, room, text: "" };
  return { level: "high", height, room,
    text: `The file lifts Z ${fmtU(height, unit, "fine")} above work Z 0, but the top of travel is ${fmtU(room, unit, "fine")} above it: higher would push the bit out.` };
}

// The jog pad's Z limit (Mini): machine Z 0 is the top of travel, where Reset Z stopped at the light beam. Raising
// past it is the move Remove tool uses to push the bit out, and nothing below the page stops it (soft limits are off).
// So a Z jog is cut short at machine Z 0, and at Z_TRAVEL below it. The XY board then never records a Z the spindle
// board can't reach. Returns the step to send (mm) and which end it stopped at (null when it's whole).
export function zJog(dz, posZ) {
  const z = Math.min(0, Math.max(-Z_TRAVEL, posZ + dz));
  const step = +(z - posZ).toFixed(3);
  return { dz: Math.abs(step) < 0.001 ? 0 : step, end: z === posZ + dz ? null : dz > 0 ? "top" : "bottom" };
}
