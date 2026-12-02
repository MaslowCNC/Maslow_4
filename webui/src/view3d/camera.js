// The 3D view's orbit camera, as plain data and pure functions (tested in camera.test.js); controls.js turns
// mouse, touch and keys into these calls. A camera is { target: [x, y, z], dist, yaw, pitch, r }: it looks at
// target from dist away, yaw turns it about Z (0 = looking from +X), pitch raises it (π/2 = looking straight
// down), and r is the scene's radius, for the clip planes.
import { perspective, lookAt, mul } from "./math.js";

export const FOV = Math.PI / 6;   // vertical field of view: narrow, so the drawing looks nearly flat on the presets
const HALF = Math.PI / 2;

// Preset views: Top (X right, Y up, as the 2D drawing), Front (from −Y, Z up) and Iso (from the front right, above)
export const VIEWS = {
  top: { yaw: -HALF, pitch: HALF },
  front: { yaw: -HALF, pitch: 0 },
  iso: { yaw: -Math.PI / 4, pitch: Math.atan(1 / Math.SQRT2) }
};

// Unit vectors: from the target toward the eye, the screen's right and the screen's up
function axes({ yaw, pitch }) {
  const cy = Math.cos(yaw), sy = Math.sin(yaw), cp = Math.cos(pitch), sp = Math.sin(pitch);
  return { back: [cp * cy, cp * sy, sp], right: [-sy, cy, 0], up: [-sp * cy, -sp * sy, cp] };
}

export const eye = (cam) => { const b = axes(cam).back; return cam.target.map((t, i) => t + b[i] * cam.dist); };

// The view-projection matrix for a viewport of this aspect (width / height)
export function matrices(cam, aspect) {
  const { up } = axes(cam), r = Math.max(cam.r || 1, 1e-3);
  const near = Math.max(cam.dist - 2 * r, cam.dist / 1000, 1e-3), far = cam.dist + 2 * r;
  return mul(perspective(FOV, aspect, near, far), lookAt(eye(cam), cam.target, up));
}

// The camera that shows box ({ min: {x,y,z}, max }) whole, from a preset view or the camera's own angle
export function fit(box, aspect = 1, view = VIEWS.iso) {
  const c = ["x", "y", "z"].map(k => (box.min[k] + box.max[k]) / 2);
  const r = Math.max(Math.hypot(box.max.x - box.min.x, box.max.y - box.min.y, box.max.z - box.min.z) / 2, 0.5);
  const half = Math.min(FOV / 2, Math.atan(Math.tan(FOV / 2) * aspect));   // the narrower of the two directions
  return { target: c, dist: (r / Math.sin(half)) * 1.05, yaw: view.yaw, pitch: view.pitch, r };
}

const clamp = (v, lo, hi) => Math.min(hi, Math.max(lo, v));

// Dragging by dx, dy pixels turns the view: right turns the scene right, down tips it toward the viewer
export const orbit = (cam, dx, dy) =>
  ({ ...cam, yaw: cam.yaw - dx * 0.008, pitch: clamp(cam.pitch + dy * 0.008, -HALF, HALF) });

// Dragging by dx, dy pixels in a viewport h pixels high moves the scene with the pointer
export function pan(cam, dx, dy, h) {
  const k = (2 * cam.dist * Math.tan(FOV / 2)) / Math.max(h, 1), { right, up } = axes(cam);
  return { ...cam, target: cam.target.map((t, i) => t - right[i] * dx * k + up[i] * dy * k) };
}

// f < 1 moves closer
export const zoom = (cam, f) => ({ ...cam, dist: clamp(cam.dist * f, (cam.r || 1) / 500, (cam.r || 1) * 50) });
