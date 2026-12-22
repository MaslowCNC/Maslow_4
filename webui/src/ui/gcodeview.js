// The log's G-code tab, the pure part: which lines to draw (only the visible window, so a file of hundreds of
// thousands of lines stays one screenful of DOM) and which line the running job is on. gcodeview.jsx draws it.

/**
 * The lines to draw, 0-based, `last` exclusive: what fits in the box plus `extra` above and below, so a quick
 * scroll doesn't show a gap before the next draw.
 */
export function visibleWindow({ scrollTop, height, lineHeight, count, extra = 10 }) {
  if (!count || !(lineHeight > 0)) return { first: 0, last: 0 };
  const top = Math.max(0, Math.floor(scrollTop / lineHeight) - extra);
  const last = Math.min(count, Math.ceil((scrollTop + Math.max(0, height)) / lineHeight) + extra);
  return { first: Math.min(top, last), last };
}

const base = (p) => String(p ?? "").split("/").pop();

/**
 * The running line of the shown file, 1-based, or null: no job, a job on another file, or not started yet. The
 * report's line is the last one the firmware read, so the motion can be a few lines behind it.
 */
export function runningLine(job, gcode) {
  if (!job || !gcode || !(job.line > 0) || base(job.file) !== base(gcode.file)) return null;
  const n = gcode.lineCount ?? gcode.lines?.length ?? 0;
  return n ? Math.min(job.line, n) : null;
}

/**
 * Where to scroll so 1-based `line` is in view: null when it's already well inside the box (a margin of `margin`
 * lines from either edge), else the scrollTop that puts it a third of the way down, so the lines coming next show.
 */
export function scrollToLine(line, { scrollTop, height, lineHeight, margin = 2 }) {
  const y = (line - 1) * lineHeight;
  if (y >= scrollTop + margin * lineHeight && y + lineHeight <= scrollTop + height - margin * lineHeight) return null;
  return Math.max(0, Math.round(y - height / 3));
}
