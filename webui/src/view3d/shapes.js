// Small shapes for the 3D renderer, as flat arrays of coordinates: lines are pairs of points (gl.LINES),
// triangles are triples (gl.TRIANGLES). Box corners are { x, y, z }. Tested in shapes.test.js.

const corners = (a, b) => [0, 1, 2, 3, 4, 5, 6, 7].map(i => [i & 1 ? b.x : a.x, i & 2 ? b.y : a.y, i & 4 ? b.z : a.z]);
const flat = (pts, idx) => new Float32Array(idx.flatMap(i => pts[i]));

// The 12 edges of the box from a to b
export const boxLines = (a, b) =>
  flat(corners(a, b), [0, 1, 2, 3, 4, 5, 6, 7, 0, 2, 1, 3, 4, 6, 5, 7, 0, 4, 1, 5, 2, 6, 3, 7]);

// The box's 6 faces as 12 triangles, for the hidden-line pass (lines behind the box are hidden)
export const boxTris = (a, b) =>
  flat(corners(a, b), [0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5]);

// A 3D cross of three lines, `size` long, centred on the origin (move it with the group's matrix)
export const cross3 = (size) => {
  const h = size / 2;
  return new Float32Array([-h, 0, 0, h, 0, 0, 0, -h, 0, 0, h, 0, 0, 0, -h, 0, 0, h]);
};
