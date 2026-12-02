import { test } from "node:test";
import assert from "node:assert/strict";
import { placeIn, addFile, isQueue, nextFile, markDone, withoutFiles, keepOnCard, projectName, summary, readQueue } from "./jobqueue.js";

// Three sheets, as Abundance sends them: X, X-1, X-2
const batch = (id = "1733150000000", names = ["Mini_stool-sheet-1.gcode", "Mini_stool-sheet-2.gcode", "Mini_stool-sheet-3.gcode"]) =>
  names.reduce((q, name, i) => addFile(q, i ? `${id}-${i}` : id, name).queue, null);

test("placeIn reads the -n after the batch id", () => {
  assert.equal(placeIn("abc", "abc-1"), 1);
  assert.equal(placeIn("abc", "abc-12"), 12);
  assert.equal(placeIn(1733, "1733-2"), 2);
  assert.equal(placeIn("a-b", "a-b-1"), 1);   // a batch id with dashes of its own
  for (const id of ["abc", "abc-", "abc-0", "abc-01", "abc-x", "abcd-1", "ab-1", null]) assert.equal(placeIn("abc", id), null, id);
  assert.equal(placeIn(null, "abc-1"), null);
});

test("files of one batch form a queue in arrival order; the first file is next", () => {
  const q = batch();
  assert.deepEqual(q.files, ["Mini_stool-sheet-1.gcode", "Mini_stool-sheet-2.gcode", "Mini_stool-sheet-3.gcode"]);
  assert.equal(q.batch, "1733150000000");
  assert.ok(isQueue(q));
  assert.equal(nextFile(q), "Mini_stool-sheet-1.gcode");
});

test("joined is false for the first file and true for the rest", () => {
  const a = addFile(null, "X", "a.nc");
  assert.equal(a.joined, false);
  const b = addFile(a.queue, "X-1", "b.nc");
  assert.equal(b.joined, true);
});

test("a single file isn't a queue", () => {
  const q = addFile(null, "X", "part.gcode").queue;
  assert.equal(isQueue(q), false);
  assert.equal(summary(q), null);
});

test("a new batch, or a file on its own, replaces the queue", () => {
  const q = batch();
  const r = addFile(q, "Y", "Table-sheet-1.gcode");
  assert.equal(r.joined, false);
  assert.deepEqual(r.queue.files, ["Table-sheet-1.gcode"]);
  assert.equal(addFile(q, "1733150000000", "again.gcode").queue.files.length, 1);   // the batch id itself starts over
});

test("the same file sent again keeps its place and isn't done any more", () => {
  let q = markDone(batch(), "Mini_stool-sheet-2.gcode");
  q = addFile(q, "1733150000000-1", "Mini_stool-sheet-2.gcode").queue;
  assert.equal(q.files.length, 3);
  assert.deepEqual(q.done, []);
});

test("finishing files moves next along; the end has no next", () => {
  let q = batch();
  q = markDone(q, "Mini_stool-sheet-1.gcode");
  assert.equal(nextFile(q), "Mini_stool-sheet-2.gcode");
  assert.deepEqual(summary(q), { project: "Mini_stool", total: 3, done: 1, left: 2, next: "Mini_stool-sheet-2.gcode", place: 2 });
  q = markDone(markDone(q, "Mini_stool-sheet-3.gcode"), "Mini_stool-sheet-2.gcode");
  assert.equal(nextFile(q), null);
  assert.deepEqual(summary(q), { project: "Mini_stool", total: 3, done: 3, left: 0, next: null, place: null });
});

test("out of order: next is the first one not done", () => {
  const q = markDone(batch(), "Mini_stool-sheet-2.gcode");
  assert.equal(nextFile(q), "Mini_stool-sheet-1.gcode");
  assert.equal(markDone(q, "other.nc"), q);
  assert.equal(markDone(q, "Mini_stool-sheet-2.gcode"), q);
});

test("removing files; under two left it isn't a queue", () => {
  const q = markDone(batch(), "Mini_stool-sheet-1.gcode");
  const r = withoutFiles(q, ["Mini_stool-sheet-1.gcode"]);
  assert.deepEqual(r.files, ["Mini_stool-sheet-2.gcode", "Mini_stool-sheet-3.gcode"]);
  assert.deepEqual(r.done, []);
  assert.equal(withoutFiles(q, ["nope.nc"]), q);
  assert.equal(withoutFiles(r, ["Mini_stool-sheet-2.gcode"]), null);
  assert.equal(withoutFiles(null, ["x"]), null);
});

test("files no longer on the SD card leave the queue", () => {
  const q = batch();
  assert.equal(keepOnCard(q, [...q.files, "other.nc"]), q);
  assert.deepEqual(keepOnCard(q, ["Mini_stool-sheet-1.gcode", "Mini_stool-sheet-3.gcode"]).files, ["Mini_stool-sheet-1.gcode", "Mini_stool-sheet-3.gcode"]);
  assert.equal(keepOnCard(q, []), null);
});

test("the project name is the files' shared stem", () => {
  assert.equal(projectName(["Mini_stool-sheet-1.gcode", "Mini_stool-sheet-2.gcode"]), "Mini_stool");
  assert.equal(projectName(["Shelf unit-sheet-1.gcode", "Shelf unit-sheet-12.gcode"]), "Shelf unit");
  assert.equal(projectName(["Chair back.nc", "Chair seat.nc"]), "Chair");
  assert.equal(projectName(["Part.gcode"]), "Part");
  assert.equal(projectName(["a.nc", "b.nc"]), "Abundance project");
  assert.equal(projectName([]), "");
});

test("readQueue takes only a stored queue of this version", () => {
  const q = batch();
  assert.deepEqual(readQueue(JSON.stringify(q)), q);
  for (const t of [null, "", "{", "null", JSON.stringify({ ...q, v: 2 }), JSON.stringify({ ...q, files: [1] }), JSON.stringify({ ...q, done: null })]) {
    assert.equal(readQueue(t), null, t);
  }
});
