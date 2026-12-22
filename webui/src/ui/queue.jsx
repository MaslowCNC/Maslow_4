import { summary, withoutFiles } from "../flow/jobqueue.js";

// The job queue (flow/jobqueue.js): the sheets Abundance sent together, cut in order. Shown above the file list
// and in the Ready to cut bar. Choosing a file here is the same as in the file list; nothing here runs a job.

// Files: the project, each sheet with done / next, a × to take one out of the queue (the file stays on the card),
// and Drop queue
export function QueueBox({ ctx, locked }) {
  const { queue, setQueue, a, setA, mark } = ctx;
  const s = summary(queue);
  if (!s) return null;
  return <section class="queue" aria-label={`Job queue: ${s.project}`}>
    <div class="fhead"><span><b>{s.project}</b> · {s.done} of {s.total} done</span>
      <button type="button" class="btn ghost small" onClick={() => setQueue(null)} title="Forget the queue. The files stay on the SD card">Drop queue</button></div>
    <ol>{queue.files.map((f, i) => {
      const done = queue.done.includes(f);
      return <li class={`${f === a.file ? "sel" : ""}${done ? " done" : ""}`}>
        <button type="button" class="qpick" disabled={locked} onClick={() => { mark(7); setA({ file: f }); }}>
          <span>{i + 1}. {f}</span><em>{done ? "done" : f === s.next ? "next" : ""}</em></button>
        <button type="button" class="qdrop" aria-label={`Take ${f} out of the queue`} title="Take it out of the queue (it stays on the SD card)"
          onClick={() => setQueue(withoutFiles(queue, [f]))}>×</button></li>;
    })}</ol>
  </section>;
}

// The Ready to cut bar: which sheet this is, or the next one when another file is chosen
export function QueueLine({ ctx }) {
  const { queue, setQueue, a, setA } = ctx;
  const s = summary(queue);
  if (!s) return null;
  const here = queue.files.indexOf(a.file) + 1;
  return <span class="qline">
    <span>{s.project}: {here ? `sheet ${here} of ${s.total}` : s.next ? `next is sheet ${s.place} of ${s.total}` : `all ${s.total} done`}
      {` · ${s.done} done, ${s.left} left`}</span>
    {!here && s.next && <button type="button" class="btn ghost small" onClick={() => setA({ file: s.next })}>Choose sheet {s.place}</button>}
    <button type="button" class="btn ghost small" onClick={() => setQueue(null)} title="Forget the queue. The files stay on the SD card">Drop queue</button>
  </span>;
}
