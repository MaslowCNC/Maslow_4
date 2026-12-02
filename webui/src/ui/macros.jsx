import { useEffect, useRef, useState } from "preact/hooks";
import { macroErrors, moveLines, splitLines, MAX_LABEL, MAX_LINES } from "../device/macros.js";

// Settings › Macros: named buttons (device/macros.js), on the board as /macros.json so every connection sees the same
// set. Add, Edit (one at a time), move up or down, Delete (asks first). Re-read when the section opens.
export function MacroSection({ ctx, busy }) {
  const { d, send } = ctx;
  const lib = d.macros || { status: "idle", list: [] };
  const [edit, setEdit] = useState(null);        // a macro being edited, or { } for a new one
  const [del, setDel] = useState(null);          // the id asking to be deleted
  useEffect(() => { if (d.connected) send("readMacros"); }, [d.connected]);
  const saving = lib.status === "saving", off = busy || saving || !d.connected || !!lib.running;
  const save = (macro) => Promise.resolve(send("saveMacro", { macro })).then((ok) => ok && setEdit(null));
  const list = lib.list;
  return <><h4>Macros</h4>
    <div class="tlib">
      <div class="tlhead"><small>Buttons that send one or more lines (G-code or $ commands), in order, stopping at the first error.
        Saved on the board, so every browser and phone sees the same set. They show in their own panel (a tab on a phone) once there is one, and are
        off whenever jogging is. A macro that moves the machine or starts the spindle shows its lines and asks first.</small></div>
      {lib.problem && <p class="note alert">{lib.problem}</p>}
      {lib.detail && <p class="note alert" role="status">{lib.detail}</p>}
      {lib.status === "reading" && !list.length && <p class="note">Reading…</p>}
      {lib.status !== "reading" && !list.length && !edit && <p class="note">No macros yet.</p>}
      <ul class="tlist">{list.map((m, i) => edit?.id === m.id
        ? <li><MacroForm key={m.id} macro={m} list={list} off={off} onCancel={() => setEdit(null)} onSave={save} /></li>
        : <li class="trow">
            <span class="tinfo"><b>{m.label}</b><span class="mono mlines">{m.lines.join("\n")}</span></span>
            <span class="tacts">
              <button class="btn ghost" type="button" aria-label={`Move ${m.label} up`} disabled={off || i === 0} onClick={() => send("moveMacro", { id: m.id, by: -1 })}>↑</button>
              <button class="btn ghost" type="button" aria-label={`Move ${m.label} down`} disabled={off || i === list.length - 1} onClick={() => send("moveMacro", { id: m.id, by: 1 })}>↓</button>
              <button class="btn ghost" type="button" disabled={off} onClick={() => { setDel(null); setEdit(m); }}>Edit</button>
              <button class="btn ghost fdanger" type="button" disabled={off} onClick={() => { setEdit(null); setDel(m.id); }}>Delete</button></span>
            {del === m.id && <div class="fpanel warn" role="alertdialog" aria-label={`Delete ${m.label}?`}>
              <p><b>Delete {m.label}?</b> It's removed from the board for every connection.</p>
              <span class="frename"><button class="btn danger" type="button" disabled={off}
                onClick={() => Promise.resolve(send("deleteMacro", { id: m.id })).then(() => setDel(null))}>Delete</button>
                <button class="btn ghost" type="button" onClick={() => setDel(null)}>Cancel</button></span></div>}
          </li>)}</ul>
      {edit && !edit.id
        ? <MacroForm macro={{}} list={list} off={off} onCancel={() => setEdit(null)} onSave={save} />
        : !edit && <div><button class="btn ghost" type="button" disabled={off} title={!d.connected ? "Waiting for the device to answer." : ""}
            onClick={() => { setDel(null); setEdit({}); }}>Add a macro</button></div>}
      {saving && <p class="note" role="status">Saving to the board…</p>}
    </div></>;
}

function MacroForm({ macro, list, off, onSave, onCancel }) {
  const [label, setLabel] = useState(macro.label || "");
  const [text, setText] = useState((macro.lines || []).join("\n"));
  const [tried, setTried] = useState(false);
  const m = { id: macro.id, label, lines: text };
  const err = macroErrors(m, list);
  const show = (f, v) => err?.[f] && (tried || v) ? err[f] : null;
  const moves = moveLines({ lines: splitLines(text) });
  return <form class="fpanel tform" aria-label={macro.id ? `Edit ${macro.label}` : "Add a macro"} onSubmit={e => { e.preventDefault(); setTried(true); if (!err && !off) onSave(m); }}>
    <b>{macro.id ? `Edit ${macro.label}` : "Add a macro"}</b>
    <label class="tfield"><span>Label</span><input value={label} maxlength={MAX_LABEL} onInput={e => setLabel(e.currentTarget.value)} aria-invalid={!!show("label", label)} />
      {show("label", label) && <small class="bad">{show("label", label)}</small>}</label>
    <label class="tfield"><span>Lines, one per line (up to {MAX_LINES})</span>
      <textarea class="mono" rows={Math.min(10, Math.max(3, splitLines(text).length + 1))} value={text} spellcheck={false} autocapitalize="off"
        placeholder={"G21\nG0 X0 Y0"} onInput={e => setText(e.currentTarget.value)} aria-invalid={!!show("lines", text)} />
      {show("lines", text) && <small class="bad">{show("lines", text)}</small>}</label>
    <small class="note">{moves.length ? `Asks before running: ${moves.length === 1 ? "a line" : `${moves.length} lines`} ${[...new Set(moves.map(x => x.why))].join(" or ")}.`
      : "Sent as typed, in mm unless a line says G20. Nothing here moves the machine."}</small>
    <span class="frename"><button class="btn" type="submit" disabled={off}>{macro.id ? "Save" : "Add"}</button>
      <button class="btn ghost" type="button" onClick={onCancel}>Cancel</button></span>
  </form>;
}

// The Macros panel (desktop) or tab (phone), only once there's at least one macro. Off whenever jogging is (lock:
// jogLock, said here since the jog pad's cover doesn't reach it), and while one runs. A macro that moves the machine or
// starts the spindle asks first: its button turns into Run / Cancel in the same place (its lines in the tooltip).
export function MacroPanel({ d, send, lock }) {
  const lib = d.macros;
  const [ask, setAsk] = useState(null);
  if (!lib?.list?.length) return null;
  const run = lib.running, off = !!lock || !!run;
  const go = (m) => { setAsk(null); send("runMacro", { id: m.id, lines: m.lines }); };
  return <div class="macros">
    {lock && <p class="note"><b>{lock[0]}.</b> {lock[1]}</p>}
    <div class="mrow" role="group" aria-label="Macros">
      {lib.list.map(m => {
        if (ask?.id === m.id && !off) return <MacroAsk m={m} onRun={() => go(m)} onCancel={() => setAsk(null)} />;
        return <button type="button" class="btn ghost" disabled={off}
          title={run?.id === m.id ? `Running line ${run.line} of ${run.total}` : m.lines.join("\n")}
          onClick={() => (moveLines(m).length ? setAsk(m) : go(m))}>{m.label}{run?.id === m.id && ` · ${run.line}/${run.total}`}</button>;
      })}
    </div>
  </div>;
}

// A moving macro's button, asking: Run (focused) and Cancel in the button's place; Escape cancels
function MacroAsk({ m, onRun, onCancel }) {
  const runRef = useRef(null);
  useEffect(() => { runRef.current?.focus(); }, []);
  const why = [...new Set(moveLines(m).map(x => x.why))].join(" and ");
  return <span class="mask" role="group" aria-label={`Run ${m.label}? It ${why}.`} title={`${m.label} ${why}:\n${m.lines.join("\n")}`}
    onKeyDown={e => e.key === "Escape" && onCancel()}>
    <button type="button" class="btn warnbtn" ref={runRef} onClick={onRun}>Run {m.label}</button>
    <button type="button" class="btn ghost" onClick={onCancel}>Cancel</button></span>;
}
