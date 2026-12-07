// The chosen file's toolpath as line segments for the 3D renderer, from the moves readGcode() already made (the
// text machine.js read for the preview; nothing is read again). Plain JS, tested in toolpath.test.js.
//
// Large files: points closer than `eps` to the last one kept (by default 1/4000 of the file's size, well under a
// pixel) are merged, and the work is a generator that pauses every `chunk` moves, so the page can draw between
// chunks (runChunked) instead of freezing on a file of hundreds of thousands of lines.
import { arcPoints } from "../gcode/reader.js";

// A growing Float32Array of segments, with an optional Uint32Array beside it (one entry per segment)
function seg(withLine) {
  let a = new Float32Array(6 * 1024), l = withLine ? new Uint32Array(1024) : null, n = 0;
  return {
    add(p, q, line) {
      if (6 * (n + 1) > a.length) {
        const b = new Float32Array(a.length * 2); b.set(a); a = b;
        if (l) { const m = new Uint32Array(l.length * 2); m.set(l); l = m; }
      }
      const o = 6 * n;
      a[o] = p[0]; a[o + 1] = p[1]; a[o + 2] = p[2]; a[o + 3] = q[0]; a[o + 4] = q[1]; a[o + 5] = q[2];
      if (l) l[n] = line;
      n++;
    },
    done: () => ({ lines: a.slice(0, 6 * n), line: l && l.slice(0, n) })
  };
}

/**
 * Builds the segments, a chunk at a time: yields how far it is (0..1), returns
 * { cut: Float32Array, cutLine: Uint32Array (each cut segment's file line), rapid: Float32Array, segments: number }.
 * Cutting moves (G1/G2/G3) and rapids (G0) are kept apart, so each gets its own style. G53 moves are left out:
 * the reader doesn't know where they are in work coordinates.
 * @param moves readGcode().moves
 * @param size the file's size in mm (the travel extent's diagonal), for the merge distance and the arc steps
 */
export function* buildToolpath(moves, { size = 100, eps = size / 4000, chunk = 20000 } = {}) {
  const cut = seg(true), rapid = seg(false), arcStep = Math.max(size / 1000, 0.05);
  const pen = { cut: null, rapid: null };   // the last point kept, per style; null where a run starts afresh
  let at = null;   // where the previous move ended
  for (let i = 0; i < moves.length; i++) {
    if (i && i % chunk === 0) yield i / moves.length;
    const mv = moves[i];
    if (mv.machine) { pen.cut = pen.rapid = at = null; continue; }
    const key = mv.rapid ? "rapid" : "cut", out = mv.rapid ? rapid : cut;
    const from = [mv.from.x, mv.from.y, mv.from.z];
    // A move that doesn't start where the last one of its style left off starts a new run
    if (!pen[key] || !at || at[0] !== from[0] || at[1] !== from[1] || at[2] !== from[2]) pen[key] = from;
    pen[key === "cut" ? "rapid" : "cut"] = null;
    const pts = mv.arc ? arcPoints(mv, arcStep).slice(1) : [mv.to];
    let p = pen[key];
    for (const t of pts) {
      const q = [t.x, t.y, t.z];
      if (Math.abs(q[0] - p[0]) < eps && Math.abs(q[1] - p[1]) < eps && Math.abs(q[2] - p[2]) < eps) continue;
      out.add(p, q, mv.line); p = q;
    }
    pen[key] = p;
    at = [mv.to.x, mv.to.y, mv.to.z];
  }
  const c = cut.done(), r = rapid.done();
  return { cut: c.lines, cutLine: c.line, rapid: r.lines, segments: c.line.length + r.lines.length / 6 };
}

// Runs a generator to the end, a slice of `ms` at a time, letting the page draw between slices
export function runChunked(gen, { ms = 12, onProgress, signal } = {}) {
  return new Promise((resolve, reject) => {
    const step = () => {
      if (signal?.aborted) return reject(new Error("cancelled"));
      const end = performance.now() + ms;
      try {
        for (;;) {
          const r = gen.next();
          if (r.done) return resolve(r.value);
          if (performance.now() > end) { onProgress?.(r.value); return setTimeout(step, 0); }
        }
      } catch (e) { reject(e); }
    };
    step();
  });
}

// How many segments come from lines up to `line` (cutLine is in file order): the part of the job already cut
export function cutUpTo(cutLine, line) {
  let lo = 0, hi = cutLine.length;
  while (lo < hi) { const m = (lo + hi) >> 1; if (cutLine[m] <= line) lo = m + 1; else hi = m; }
  return lo;
}

// Where the tool is when the machine is at `line`: the end of the last move on or before it (work coordinates),
// or null before the first move. moves are in file order.
export function pointAt(moves, line) {
  let lo = 0, hi = moves.length;
  while (lo < hi) { const m = (lo + hi) >> 1; if (moves[m].line <= line) lo = m + 1; else hi = m; }
  for (let i = lo - 1; i >= 0; i--) if (!moves[i].machine) return moves[i].to;
  return null;
}
