// The job queue: the files Abundance sends together (one per sheet of a Cut Layout) are cut in the order they arrived.
// The receiver (device/jobreceiver.js) handles each message on its own and its replies don't change; this is an extra
// layer in the page. Nothing here starts a job: after a job from the queue finishes, the page only chooses the next
// file, and the user presses Run as for any file.
//
// How a batch is recognised (docs/protocol.md section 7): Abundance gives the first file of a batch the id X, and the
// following ones X-1, X-2, … (the file's 0-based place in the batch). So a message joins the queue when its id is the
// queue's batch id followed by -n. Anything else starts a new queue, which replaces the old one.
//
// A queue: { v, batch: the first file's id, files: [names, in arrival order], done: [names finished] }.
// It shows as a queue only with two files or more: a single file is the file, as before.

export const QUEUE_VERSION = 1;

/** The place n (1, 2, …) of an id in the batch, or null when the id isn't part of it. */
export function placeIn(batch, id) {
  if (batch == null || id == null) return null;
  const b = String(batch), s = String(id);
  if (!s.startsWith(`${b}-`)) return null;
  const n = s.slice(b.length + 1);
  return /^[1-9]\d*$/.test(n) ? Number(n) : null;
}

/** The queue after a file arrives: { queue, joined } (joined: it's the second file or later of the queue's batch). */
export function addFile(queue, id, name) {
  if (queue && placeIn(queue.batch, id) != null) {
    // The same name again (sent twice) keeps its place and counts as not done yet
    const files = queue.files.includes(name) ? queue.files : [...queue.files, name];
    return { queue: { ...queue, files, done: queue.done.filter((f) => f !== name) }, joined: true };
  }
  return { queue: { v: QUEUE_VERSION, batch: id ?? null, files: [name], done: [] }, joined: false };
}

export const isQueue = (queue) => !!queue && queue.files.length > 1;

/** The first file not done yet, or null. */
export const nextFile = (queue) => queue?.files.find((f) => !queue.done.includes(f)) ?? null;

/** A file finished: it's done. A file that isn't in the queue changes nothing (the same queue comes back). */
export function markDone(queue, name) {
  if (!queue?.files.includes(name) || queue.done.includes(name)) return queue;
  return { ...queue, done: [...queue.done, name] };
}

/** Without these files (removed by the user, or no longer on the SD card). Null once it isn't a queue any more. */
export function withoutFiles(queue, names) {
  if (!queue) return null;
  const files = queue.files.filter((f) => !names.includes(f));
  if (files.length === queue.files.length) return queue;
  return files.length > 1 ? { ...queue, files, done: queue.done.filter((f) => files.includes(f)) } : null;
}

/** Drop the files that aren't on the card any more. onCard: the names listed on the SD card. */
export const keepOnCard = (queue, onCard) => withoutFiles(queue, (queue?.files || []).filter((f) => !onCard.includes(f)));

const stem = (name) => String(name).replace(/\.[^.]*$/, "").replace(/[-_ ]*sheet[-_ ]*\d+$/i, "");

/** The project's name, from the files' shared name: Mini_stool-sheet-1.gcode, Mini_stool-sheet-2.gcode → Mini_stool. */
export function projectName(files) {
  const stems = (files || []).map(stem);
  if (!stems.length) return "";
  let common = stems[0];
  for (const s of stems) while (!s.startsWith(common)) common = common.slice(0, -1);
  return common.replace(/[-_ .]+$/, "") || "Abundance project";
}

/** What the page shows: { project, total, done, left, next, place (1-based, of next) }, or null if it isn't a queue. */
export function summary(queue) {
  if (!isQueue(queue)) return null;
  const next = nextFile(queue);
  return { project: projectName(queue.files), total: queue.files.length, done: queue.done.length,
    left: queue.files.length - queue.done.length, next, place: next ? queue.files.indexOf(next) + 1 : null };
}

/** A queue read back from storage, or null when it's missing, from another version or unreadable. */
export function readQueue(text) {
  try {
    const q = JSON.parse(text);
    const names = (x) => Array.isArray(x) && x.every((f) => typeof f === "string");
    return q?.v === QUEUE_VERSION && names(q.files) && names(q.done) ? q : null;
  } catch { return null; }
}
