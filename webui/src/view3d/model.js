// Line models for the 3D renderer from a file, for drawings that live outside the page (the board's flash), such as
// future setup line art. Tested in model.test.js. The format is JSON, version 1:
//
//   { "v": 1, "units": "mm",
//     "groups": [
//       { "name": "sled",                      one group per named part, so it can be moved on its own
//         "color": [0.77, 0.64, 0.84, 1],      optional, r g b a in 0..1
//         "lines": [x, y, z, x, y, z, ...],    segments: each 6 numbers are one line from one point to the next
//         "tris":  [x, y, z, ... ],            optional: triangles (9 numbers each) that hide the lines behind them
//         "fill":  [r, g, b, a] } ] }          optional: paint the triangles (else they only hide)
//
// Z is up. Round coordinates to 0.1 mm or so before writing: the file is smaller, and gzips well (the board serves
// name.json.gz for name.json). The renderer takes the groups as they come back (see renderer.js).

const nums = (a, per, what) => {
  if (a == null) return undefined;
  if (!Array.isArray(a) || a.length % per || a.some(v => typeof v !== "number")) throw new Error(`${what}: not a list of ${per}s`);
  return new Float32Array(a);
};

export function parseModel(o) {
  if (!o || o.v !== 1 || !Array.isArray(o.groups)) throw new Error("Not a line model (v 1)");
  return o.groups.map((g, i) => ({
    name: String(g.name ?? `group ${i + 1}`),
    color: g.color || [0.8, 0.8, 0.8, 1],
    lines: nums(g.lines || [], 6, `${g.name} lines`),
    tris: nums(g.tris, 9, `${g.name} triangles`),
    fill: g.fill || null
  }));
}

export async function loadModel(url, get = fetch) {
  const r = await get(url);
  if (!r.ok) throw new Error(`${url}: ${r.status}`);
  return parseModel(await r.json());
}

// The extent of a list of groups' lines and triangles: { min: {x,y,z}, max } or null
export function bounds(groups) {
  const min = { x: Infinity, y: Infinity, z: Infinity }, max = { x: -Infinity, y: -Infinity, z: -Infinity };
  for (const g of groups) for (const a of [g.lines, g.tris]) {
    if (!a) continue;
    for (let i = 0; i < a.length; i += 3) ["x", "y", "z"].forEach((k, j) => {
      if (a[i + j] < min[k]) min[k] = a[i + j];
      if (a[i + j] > max[k]) max[k] = a[i + j];
    });
  }
  return min.x <= max.x ? { min, max } : null;
}
