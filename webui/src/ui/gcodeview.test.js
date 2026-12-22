import { test } from "node:test";
import assert from "node:assert/strict";
import { visibleWindow, runningLine, scrollToLine } from "./gcodeview.js";

test("the window is the lines in view plus a few either side", () => {
  assert.deepEqual(visibleWindow({ scrollTop: 0, height: 100, lineHeight: 10, count: 1000, extra: 5 }), { first: 0, last: 15 });
  assert.deepEqual(visibleWindow({ scrollTop: 500, height: 100, lineHeight: 10, count: 1000, extra: 5 }), { first: 45, last: 65 });
  assert.deepEqual(visibleWindow({ scrollTop: 9950, height: 100, lineHeight: 10, count: 1000, extra: 5 }), { first: 990, last: 1000 });
});

test("a huge file still draws only a screenful", () => {
  const w = visibleWindow({ scrollTop: 18 * 250000, height: 600, lineHeight: 18, count: 500000 });
  assert.equal(w.first, 249990);
  assert.ok(w.last - w.first < 60);
});

test("no lines, or no line height yet, draws nothing", () => {
  assert.deepEqual(visibleWindow({ scrollTop: 0, height: 100, lineHeight: 10, count: 0 }), { first: 0, last: 0 });
  assert.deepEqual(visibleWindow({ scrollTop: 0, height: 100, lineHeight: 0, count: 50 }), { first: 0, last: 0 });
});

test("the running line belongs to the shown file only", () => {
  const g = { file: "part.nc", lineCount: 300 };
  assert.equal(runningLine({ file: "part.nc", line: 42 }, g), 42);
  assert.equal(runningLine({ file: "/sd/part.nc", line: 42 }, { file: "/part.nc", lineCount: 300 }), 42);
  assert.equal(runningLine({ file: "other.nc", line: 42 }, g), null);
  assert.equal(runningLine({ file: "part.nc", line: 0 }, g), null);
  assert.equal(runningLine(null, g), null);
  assert.equal(runningLine({ file: "part.nc", line: 5 }, null), null);
});

test("a line past the end of the file is the last line", () => {
  assert.equal(runningLine({ file: "a.nc", line: 900 }, { file: "a.nc", lineCount: 300 }), 300);
});

test("scrolling to a line leaves it alone when it's in view, else puts it a third of the way down", () => {
  const box = { scrollTop: 100, height: 200, lineHeight: 10 };
  assert.equal(scrollToLine(20, box), null);            // y 190, inside 120..280
  assert.equal(scrollToLine(5, box), 0);                // above the box, near the top: clamped
  assert.equal(scrollToLine(1, box), 0);
  assert.equal(scrollToLine(500, box), Math.round(4990 - 200 / 3));
  assert.notEqual(scrollToLine(29, box), null);         // inside the box but within the bottom margin
});
