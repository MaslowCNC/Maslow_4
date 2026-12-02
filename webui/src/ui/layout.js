// The desktop's panel arrangement: a tree of splits, kept pure so it can be tested without a browser.
// A leaf is a panel id; a split is { d: "row" | "col", c: [children], s: [sizes] }, where "row" lays its children
// side by side and "col" stacks them. Sizes are relative weights (CSS fr). Each split has two or more children,
// and a split never holds a split of its own direction (normalize() folds those in).

export const PANELS = ["drawing", "cards", "jog", "files"];
// Panels that show only when they have something: Macros, once at least one is saved (withOptional)
export const OPTIONAL = ["macros"];

// The smallest a panel may get, in px, so nothing collapses to zero
export const MIN = { drawing: [360, 240], cards: [260, 96], jog: [260, 220], files: [220, 120], macros: [220, 90] };
export const GAP = 10;          // px between panels (the resize handle sits in it)

export const DEFAULT = { d: "row", s: [2.2, 1], c: [
  { d: "col", s: [3.4, 1], c: ["drawing", "cards"] },
  { d: "col", s: [2.6, 1], c: ["jog", "files"] }] };

export const KEY = "maslow.layout";
export const VERSION = 2;          // 2: the log went back to an overlay on the drawing

const isSplit = (n) => n && typeof n === "object";

export function leaves(n) { return isSplit(n) ? n.c.flatMap(leaves) : [n]; }

// A saved tree is used only if it is well formed and holds exactly today's panels, each once
export function valid(n, ids = PANELS) {
  const ok = (n) => typeof n === "string" || (isSplit(n) && (n.d === "row" || n.d === "col") && Array.isArray(n.c) && Array.isArray(n.s)
    && n.c.length >= 2 && n.s.length === n.c.length && n.s.every(x => typeof x === "number" && isFinite(x) && x > 0) && n.c.every(ok));
  if (!ok(n)) return false;
  const l = leaves(n);
  return new Set(l).size === l.length && ids.every(id => l.includes(id)) && l.every(id => ids.includes(id) || OPTIONAL.includes(id));
}

// Fold single-child splits away and splits of the parent's direction into the parent (their sizes scaled to the slot)
export function normalize(n) {
  if (!isSplit(n)) return n;
  const c = [], s = [];
  n.c.forEach((child, i) => {
    const x = normalize(child);
    if (isSplit(x) && x.d === n.d) {
      const sum = x.s.reduce((p, q) => p + q, 0);
      x.c.forEach((cc, j) => { c.push(cc); s.push(n.s[i] * x.s[j] / sum); });
    } else { c.push(x); s.push(n.s[i]); }
  });
  return c.length === 1 ? c[0] : { d: n.d, c, s };
}

export function remove(n, id) {
  if (!isSplit(n)) return n === id ? null : n;
  const c = [], s = [];
  n.c.forEach((child, i) => { const x = remove(child, id); if (x !== null) { c.push(x); s.push(n.s[i]); } });
  return c.length === 0 ? null : normalize({ d: n.d, c, s });
}

export function swap(n, a, b) {
  if (!isSplit(n)) return n === a ? b : n === b ? a : n;
  return { ...n, c: n.c.map(x => swap(x, a, b)) };
}

// Where a panel dropped on another lands: beside it (left / right / top / bottom), or in its place (center: swap)
export function move(tree, id, target, zone) {
  if (id === target || !leaves(tree).includes(id) || !leaves(tree).includes(target)) return tree;
  if (zone === "center") return swap(tree, id, target);
  return place(remove(tree, id), id, target, zone);
}

// A panel not in the tree, put beside target. share: the part of target's space it takes.
function place(tree, id, target, zone, share = 0.5) {
  const d = zone === "left" || zone === "right" ? "row" : "col";
  const before = zone === "left" || zone === "top";
  const put = (n) => {
    if (n === target) return { d, s: (before ? [share, 1 - share] : [1 - share, share]).map(x => x * 2), c: before ? [id, target] : [target, id] };
    if (!isSplit(n)) return n;
    const i = n.c.indexOf(target);
    // Beside a panel in a split of the same direction: a new sibling, sharing that panel's space
    if (i >= 0 && n.d === d) {
      const c = [...n.c], s = [...n.s], part = s[i] * share;
      s[i] -= part; c.splice(before ? i : i + 1, 0, id); s.splice(before ? i : i + 1, 0, part);
      return { ...n, c, s };
    }
    return { ...n, c: n.c.map(put) };
  };
  return normalize(put(tree));
}

// The tree as shown: the optional Macros panel taken out when there are no macros, and put above File management (half
// its space, so the jog pad keeps all of its own) when there are and the saved arrangement doesn't place it yet
export function withOptional(tree, { macros }) {
  const has = leaves(tree).includes("macros");
  if (!macros) return has ? remove(tree, "macros") : tree;
  return has ? tree : place(tree, "macros", "files", "top", 1 / 2);
}

// Which drop zone a point is in: the outer third nearest an edge, or the middle
export function zoneAt(rect, x, y) {
  const fx = (x - rect.left) / rect.width, fy = (y - rect.top) / rect.height;
  const near = Math.min(fx, 1 - fx, fy, 1 - fy);
  if (near > 1 / 3) return "center";
  return near === fx ? "left" : near === 1 - fx ? "right" : near === fy ? "top" : "bottom";
}

// For the keyboard: the nearest panel on the given side ("left" / "right" / "up" / "down") of panel id, from each
// panel's on-screen rectangle ({ id: { left, top, right, bottom } }). Panels that overlap it across that axis win.
export function neighbour(rects, id, dir) {
  const r = rects[id];
  if (!r) return null;
  const horiz = dir === "left" || dir === "right";
  // How far past this panel's edge the other one starts (negative: not on that side)
  const gap = (q) => dir === "right" ? q.left - r.right : dir === "left" ? r.left - q.right : dir === "down" ? q.top - r.bottom : r.top - q.bottom;
  const across = (q) => horiz ? (q.top + q.bottom) / 2 - (r.top + r.bottom) / 2 : (q.left + q.right) / 2 - (r.left + r.right) / 2;
  let best = null, bestScore = Infinity;
  for (const [k, q] of Object.entries(rects)) {
    if (k === id || gap(q) < -2) continue;
    const overlap = horiz ? Math.min(r.bottom, q.bottom) - Math.max(r.top, q.top) : Math.min(r.right, q.right) - Math.max(r.left, q.left);
    const score = gap(q) + (overlap > 0 ? 0 : 10000) + Math.abs(across(q)) / 100;
    if (score < bestScore) { best = k; bestScore = score; }
  }
  return best;
}

// The smallest size of a subtree, [width, height] in px
export function minSize(n) {
  if (!isSplit(n)) return MIN[n] || [120, 80];
  const m = n.c.map(minSize), along = n.d === "row" ? 0 : 1;
  const out = [0, 0];
  out[along] = m.reduce((p, q) => p + q[along], 0) + GAP * (m.length - 1);
  out[1 - along] = Math.max(...m.map(q => q[1 - along]));
  return out;
}

// Dragging the edge between children i and i + 1 of the split at `path` by dx px. a and b are their sizes in px
// now; each stays at least its minimum. Returns the new tree (same tree when nothing changes).
export function resize(tree, path, i, a, b, dx) {
  const node = at(tree, path);
  if (!isSplit(node) || i < 0 || i + 1 >= node.c.length) return tree;
  const along = node.d === "row" ? 0 : 1;
  const minA = minSize(node.c[i])[along], minB = minSize(node.c[i + 1])[along];
  const total = a + b;
  if (total <= 0) return tree;
  const na = Math.max(Math.min(a + dx, total - minB), Math.min(minA, total - minB));
  if (na === a) return tree;
  const w = node.s[i] + node.s[i + 1], s = [...node.s];
  s[i] = w * na / total; s[i + 1] = w - s[i];
  return set(tree, path, { ...node, s });
}

export function at(n, path) { return path.reduce((x, k) => isSplit(x) ? x.c[k] : undefined, n); }
function set(n, path, v) {
  if (!path.length) return v;
  const [k, ...rest] = path, c = [...n.c];
  c[k] = set(c[k], rest, v);
  return { ...n, c };
}

// The saved arrangement, or the default when there is none, it can't be read, or it is out of date (another version,
// a panel renamed, added or removed)
export function load(storage) {
  try {
    const raw = storage?.getItem(KEY);
    if (!raw) return DEFAULT;
    const saved = JSON.parse(raw);
    if (saved?.v === VERSION && valid(saved.tree)) return normalize(saved.tree);
  } catch { /* not readable: the default */ }
  return DEFAULT;
}

export function save(storage, tree) {
  try {
    if (tree === DEFAULT) storage?.removeItem(KEY);
    else storage?.setItem(KEY, JSON.stringify({ v: VERSION, tree }));
  } catch { /* not remembered */ }
}
