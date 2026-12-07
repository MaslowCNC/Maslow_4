import { createContext } from "preact";
import { useState, useRef, useLayoutEffect, useEffect, useContext } from "preact/hooks";
import { fmt, fmtU, prose, parseLength, numMode, JOG_STEPS, JOG_DEFAULT, unitName } from "../units.js";
import { jobPlacement, zJog } from "../flow/fit.js";
import { zWarnings } from "../flow/asks.jsx";
import { downloadLog } from "./logfile.js";
import { adcToMilliamps } from "../device/jobrecord.js";
import { STEPS, SCREENS, isSetup } from "../flow/screens.js";
import { activity } from "../flow/activity.js";
import { stepArt, visSvg, frameMap, toolpathSvg, toolpathView, toolpathFit, traceSvg, TOOLPATH_W, TOOLPATH_H, workspaceCaption, currentColour, MAX_CURRENT_MA } from "../art.js";
import { makeFrame, accuracyMap, safeRect, checkJob, startRing, TOLERANCE, SLED_MASS } from "../accuracy.js";
import logo from "../assets/maslow-logo.webp";
import { UpdateNotice } from "./device.jsx";
import { QueueBox } from "./queue.jsx";

// The units the page shows (Settings › Display): "mm" or "in". App provides it; values in state stay mm (units.js).
export const UnitsCtx = createContext("mm");
export const useUnits = () => useContext(UnitsCtx);

// A top-bar button. b.temp marks one that exists only until the firmware rewrite is finished: it shows orange,
// tagged "Temporary", and its tooltip says what it's waiting for. Every stopgap like this should use it.
export const Btn = ({ b }) => <button class={`btn ${b.style}${b.temp ? " temp" : ""}`} type="button" onClick={b.onClick}
  disabled={b.disabled} title={b.temp ? `Temporary: ${b.temp}` : b.title}>{b.label}{b.temp && <span class="temptag">Temporary</span>}</button>;

// The step's Back (a button with back: true from ask()), as a small arrow at the left of the bar
export const BackArrow = ({ buttons }) => {
  const b = buttons.find(x => x.back);
  return b ? <button class="backarrow" type="button" aria-label={b.label} title={b.label} disabled={b.disabled} onClick={b.onClick}>
    <svg viewBox="0 0 10 16" width="9" height="14" aria-hidden="true"><path d="M8 2L2 8l6 6" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" /></svg></button> : null;
};
export const mainButtons = (buttons) => buttons.filter(b => !b.back);

export const Svg = ({ html, class: c }) => <span class={c} dangerouslySetInnerHTML={{ __html: html }} />;

export const ModePill = ({ s, small }) =>
  <span class="mode" style={`--tone:${s.tone}${small ? ";font-size:13px" : ""}`}>{s.mode}</span>;

export function Conn({ d }) {
  const [label, c] = !d.connected ? (d.everConnected ? ["Not responding", "var(--danger)"] : ["Connecting", "var(--warn)"])
    : d.hotspot ? ["Hotspot", "var(--warn)"] : [d.readOnly ? "Connected, read-only" : "Connected", "var(--ready)"];
  return <span class="conn" style={`--c:${c}`}><i></i>{label}</span>;
}

// Setup progress: steps before the current one are done, or skipped if the device was already past them
export function progress(step, ran) {
  const skipped = STEPS.map((_, i) => i < step && !ran.includes(i));
  const n = skipped.filter(Boolean).length;
  return { skipped, label: `${step}/${STEPS.length} done${n ? `, ${n} skipped` : ""}` };
}
export const Segs = ({ step, skipped }) =>
  <div class="segs">{STEPS.map((_, i) => <i class={skipped[i] ? "skip" : i < step ? "done" : i === step ? "now" : ""} />)}</div>;

export const StepArt = ({ step, d, class: c = "art" }) =>
  <div class={c}><Svg html={prose(stepArt(step), useUnits())} /></div>;

// view: "frame" (the frame, the belts and the sled, with the file's toolpath on it) or "toolpath" (the chosen file
// alone, fitted to the drawing, with the bit as a small circle).
// showLengths / showCurrents (the Belts and Motors toggles), on the frame view: each belt labelled with its live
// length, and a ring at each anchor for its motor's current. The toolpath view has no belts or anchors to draw them
// on, so there they show as text instead (VisReadouts).
// showWorkspace: the area where cuts land within the tolerance (mm, Settings → Frame and belts) and whether the
// chosen job fits it (the Workspace toggle), from the anchors. The outline is drawn on the frame view; the caption
// shows on both.
// trace: the job trace (flow/jobtrace.js), drawn in red over the toolpath view; without it the view has no trace.
export const Frame = ({ k, d, view = "frame", showLengths = false, showCurrents = false, showWorkspace = false, tolerance = TOLERANCE, sledMass = SLED_MASS, trace = null }) => {
  const s = SCREENS[k], u = useUnits();
  const acc = accuracyFor(d, tolerance, sledMass);
  const cap = showWorkspace ? workspaceCaption(acc.overlay, u) : null;
  const caption = cap && <span class="wscap" style={{ color: cap.colour }}>{cap.text}</span>;
  if (view === "toolpath") {
    const st = d.gcode?.status;
    return <>{st === "ready" && d.gcode.extent ? <ToolpathPane d={d} work={s.nopos ? null : workPos(d)} unit={u} trace={trace} />
      : <div class="visempty">{st === "reading" ? "Reading the file…" : st === "failed" ? `Couldn't read the file: ${d.gcode.detail || "unknown error"}`
        : st === "ready" ? "This file has no cutting moves to show" : "Choose a file to see its toolpath"}</div>}{caption}</>;
  }
  const lengths = showLengths ? d.belts.map((v, i) => d.maslow === 0 || d.beltUnknown?.[i] ? null : v) : null;
  const mc = d.motorCurrent;
  const currents = showCurrents ? (mc ? [mc.tl, mc.tr, mc.bl, mc.br].map(adcToMilliamps) : [null, null, null, null]) : null;
  return <><Svg class="framesvg" html={visSvg(k, s, d.pos, d.wco, lengths, currents, showWorkspace ? acc.overlay : null, acc.size,
    toolpathFor(d, acc.size), u)} />{caption}</>;
};

// Belt lengths and motor currents as text, under the Belts and Motors toggles, on the Toolpath tab. A length is unknown before the machine
// knows it (Maslow state 0, or "?" in the report's BL); currents are in mA from the report's MC.
const CORNERS = ["TL", "TR", "BL", "BR"];
export function VisReadouts({ d, belts, motors }) {
  if (!belts && !motors) return null;
  const mc = d.motorCurrent;
  const mA = mc ? [mc.tl, mc.tr, mc.bl, mc.br].map(adcToMilliamps) : [null, null, null, null];
  return <div class="readouts">
    {belts && <div class="ro"><span>Belts</span><dl>{d.belts.map((v, i) => {
      const unknown = d.maslow === 0 || d.beltUnknown?.[i] || v == null;
      return <><dt>{CORNERS[i]}</dt><dd>{unknown ? "?" : `${v.toFixed(1)} mm`}</dd></>;
    })}</dl></div>}
    {motors && <div class="ro"><span>Motors</span><dl>{mA.map((v, i) => <><dt>{CORNERS[i]}</dt>
      <dd>{v == null ? "–" : <><i style={{ background: currentColour(Math.min(100, v / MAX_CURRENT_MA * 100)) }} />{Math.round(v)} mA</>}</dd></>)}</dl></div>}
  </div>;
}

// The Toolpath view, kept until the file, the bit's position (to a tenth of a mm), the zoom or the running line
// change; the running line redraws at most once a second, as a big file's path is large.
let viewCache = { g: null, key: null, done: null, at: 0, value: "" };
function toolpathViewFor(d, work, unit, view) {
  const g = d.gcode;
  const base = (f) => String(f || "").split("/").pop();
  const done = d.job && base(d.job.file) === base(g.file) ? d.job.line : null;
  const key = JSON.stringify([work && work.x.toFixed(1), work && work.y.toFixed(1), done == null, unit, view]);
  const now = Date.now();
  if (g !== viewCache.g || key !== viewCache.key || (done !== viewCache.done && now - viewCache.at >= 1000)) {
    viewCache = { g, key, done, at: now, value: toolpathView(g, work, done, unit, view) };
  }
  return viewCache.value;
}

// The Toolpath view with its zoom and the red job trace, as the current UI's preview has them. + and − zoom 2× about
// the middle of the view, up to 1024×; while zoomed in, dragging moves the view. Back at 1×, or with another file,
// the file is fitted again. The trace (flow/jobtrace.js) is its own layer, redrawn at most 4 times a second while a
// job adds to it; the bin clears it.
const MAX_ZOOM = 1024, TRACE_MS = 250;
function ToolpathPane({ d, work, unit, trace }) {
  const g = d.gcode;
  const [zoom, setZoom] = useState(null);    // { g, zoom, cx, cy }: cx, cy the view's middle, work coordinates
  const [drag, setDrag] = useState(null);    // { x, y, dx, dy }: the pointer's start and how far it has moved, px
  const [, setTick] = useState(0);
  const box = useRef(null);
  // Redraw the trace as it grows, but not on every report
  useEffect(() => {
    if (!trace) return;
    let timer = null;
    const off = trace.subscribe(() => { timer ??= setTimeout(() => { timer = null; setTick((n) => n + 1); }, TRACE_MS); });
    return () => { off(); clearTimeout(timer); };
  }, [trace]);
  const z = zoom && zoom.g === g ? zoom : null;
  const view = z ? { zoom: z.zoom, cx: z.cx, cy: z.cy } : null;
  const fit = toolpathFit(g, view);
  const by = (f) => {
    const next = Math.min(MAX_ZOOM, Math.max(1, (view?.zoom || 1) * f));
    setZoom(next === 1 ? null : { g, zoom: next, cx: fit.cx, cy: fit.cy });
  };
  // Drawing units per pixel: the SVG fits the box keeping its shape (preserveAspectRatio meet)
  const scale = () => { const el = box.current; return el ? Math.min(el.clientWidth / TOOLPATH_W, el.clientHeight / TOOLPATH_H) || 1 : 1; };
  const down = (e) => {
    if (!z || e.button) return;
    e.currentTarget.setPointerCapture(e.pointerId);
    setDrag({ x: e.clientX, y: e.clientY, dx: 0, dy: 0 });
  };
  const move = (e) => { if (drag) setDrag({ ...drag, dx: e.clientX - drag.x, dy: e.clientY - drag.y }); };
  const up = () => {
    if (!drag) return;
    const k = fit.k * scale();
    if (drag.dx || drag.dy) setZoom({ ...z, cx: z.cx - drag.dx / k, cy: z.cy + drag.dy / k });
    setDrag(null);
  };
  const pts = trace ? trace.points() : [];
  const layer = drag ? `transform:translate(${drag.dx}px,${drag.dy}px)` : "";
  return <div class={`tpview${z ? " zoomed" : ""}${drag ? " dragging" : ""}`} ref={box}
    onPointerDown={down} onPointerMove={move} onPointerUp={up} onPointerCancel={up}>
    <div class="tplayers" style={layer}>
      <Svg class="framesvg" html={toolpathViewFor(d, work, unit, view)} />
      {pts.length > 1 && <Svg class="framesvg tptrace" html={traceSvg(g, pts, d.wco, view)} />}
    </div>
    <div class="tpzoom" role="group" aria-label="Zoom" onPointerDown={(e) => e.stopPropagation()}>
      <button type="button" class="tgl" title="Zoom in" aria-label="Zoom in" disabled={(view?.zoom || 1) >= MAX_ZOOM} onClick={() => by(2)}>+</button>
      <button type="button" class="tgl" title="Zoom out" aria-label="Zoom out" disabled={!z} onClick={() => by(0.5)}>−</button>
      {trace && pts.length > 0 && <button type="button" class="tgl" title="Clear movement trace" aria-label="Clear movement trace" onClick={() => trace.clear()}>
        <svg viewBox="0 0 24 24" width="14" height="14" aria-hidden="true"><path d="M4 7h16M9 7V4h6v3M6 7l1 13h10l1-13M10 11v6M14 11v6" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" /></svg></button>}
      <span class="tpzoomx">{z ? z.zoom : 1}×</span>
    </div>
  </div>;
}

// The chosen file's toolpath, kept until the file, the work offset or the scale change. While its job runs, the moves
// up to the running line show as cut; that part is redrawn at most once a second, as a big file's path is large.
let pathCache = { key: null, g: null, done: null, at: 0, value: "" };
function toolpathFor(d, size) {
  const g = d.gcode?.status === "ready" ? d.gcode : null;
  if (!g) return "";
  const base = (f) => String(f || "").split("/").pop();   // the job's file is a bare name; the chosen file may be a path
  const done = d.job && base(d.job.file) === base(g.file) ? d.job.line : null;
  const key = JSON.stringify([d.wco.x, d.wco.y, size, done == null]);
  const now = Date.now();
  if (g !== pathCache.g || key !== pathCache.key || (done !== pathCache.done && now - pathCache.at >= 1000)) {
    const { mapX, mapY } = frameMap(size);
    pathCache = { key, g, done, at: now, value: toolpathSvg(g.moves, d.wco, mapX, mapY, done, true) };
  }
  return pathCache.value;
}

// The accuracy map takes a few ms, so it's kept until the anchors, the spoil board, the tolerance, the board or (on a
// vertical frame) the sled's weight change
let accCache = { key: null, value: null };
function accuracyFor(d, tol, mass) {
  const f = d.frame;
  // The real machine reports the anchors a moment after connecting: until then there's nothing to work out
  if (!f) return { size: null, overlay: { note: "The workspace needs the anchors" } };
  const ring = startRing(d.machine), key = JSON.stringify([f, d.workArea?.spoil, tol, ring, f.vertical && mass]);
  if (key !== accCache.key) {
    const frame = f && makeFrame({ ...f, spoil: d.workArea?.spoil ?? 0, ring, vertical: !!f.vertical, mass });
    const map = frame && accuracyMap(frame);
    accCache = { key, value: { frame, map, rect: map && safeRect(map, tol) } };
  }
  const { frame, map, rect } = accCache.value;
  const size = frame ? { w: frame.width, h: frame.height } : null;
  if (!frame) return { size, overlay: { note: "The workspace needs the anchors" } };
  // On a vertical frame even the centre can need more than the motors hold
  if (!map) return { size, overlay: { note: `A ${mass} kg sled is more than the motors hold, even at the centre` } };
  const hanging = f.vertical ? mass : null;
  // The job's extent is in work coordinates; machine = work + WCO
  const e = d.gcode?.status === "ready" ? d.gcode.extent : null, w = d.wco;
  const job = e && e.max.x > e.min.x && e.max.y > e.min.y
    ? checkJob(map, { min: { x: e.min.x + w.x, y: e.min.y + w.y }, max: { x: e.max.x + w.x, y: e.max.y + w.y } }, tol) : null;
  return { size, overlay: { tol, rect, job, hanging } };
}

// Work position (from the user's home) and machine position (from the anchors). WPos = MPos − WCO.
export const workPos = (d) => ({ x: d.pos.x - d.wco.x, y: d.pos.y - d.wco.y, z: d.pos.z - d.wco.z });
export function PosReadout({ d, nopos, stale }) {
  const w = workPos(d), m = d.pos, u = useUnits(), f3 = (v) => fmt(v, u, "position");
  const row = (label, p) => <div class="posrow"><span>{label}</span><b><i>X</i>{nopos ? "–" : f3(p.x)}</b><b><i>Y</i>{nopos ? "–" : f3(p.y)}</b><b><i>Z</i>{nopos ? "–" : f3(p.z)}</b></div>;
  return <div class={`posgrid${stale ? " stale" : ""}`} title={`Positions in ${u === "in" ? "inches" : "mm"}`}>{row("Work", w)}{row("Machine", m)}</div>;
}

// The log, kept scrolled to the newest line unless the user has scrolled up to read
export function LogView({ d }) {
  const ref = useRef(null), atEnd = useRef(true);
  useLayoutEffect(() => { const el = ref.current; if (el && atEnd.current) el.scrollTop = el.scrollHeight; }, [d.log]);
  const onScroll = (e) => { const el = e.currentTarget; atEnd.current = el.scrollHeight - el.scrollTop - el.clientHeight < 24; };
  return <pre class="log" ref={ref} onScroll={onScroll}>{d.log.slice(-60).join("\n") || "No messages yet"}</pre>;
}

// The command box: one line, sent to the machine as typed (the current UI's Commands panel). Replies show in the
// log. Up and down step through the lines sent before, kept for the page (both layouts share them).
const sentLines = [];
export function CommandBox({ d, send }) {
  const [text, setText] = useState("");
  const [at, setAt] = useState(-1);   // index into sentLines while stepping through them; -1 = a new line
  const submit = (e) => {
    e.preventDefault();
    const line = text.trim();
    if (!line) return;
    if (sentLines.at(-1) !== line) sentLines.push(line);
    if (sentLines.length > 40) sentLines.shift();
    send("command", { line });
    setText(""); setAt(-1);
  };
  const onKeyDown = (e) => {
    if (e.key !== "ArrowUp" && e.key !== "ArrowDown") return;
    if (!sentLines.length) return;
    e.preventDefault();
    const i = e.key === "ArrowUp" ? (at < 0 ? sentLines.length - 1 : Math.max(0, at - 1))
      : (at < 0 ? -1 : at + 1 >= sentLines.length ? -1 : at + 1);
    setAt(i); setText(i < 0 ? "" : sentLines[i]);
  };
  const why = "Sent to the machine as typed, with no checks: motion and calibration commands run too. Up and down arrows recall earlier lines.";
  return <form class="cmdbox" onSubmit={submit} title={why}>
    <input type="text" class="mono" value={text} placeholder="Command, sent as typed ($I, $SS…)" aria-label="Command to send to the machine, as typed"
      autocomplete="off" autocapitalize="off" spellcheck={false} enterkeyhint="send"
      onInput={e => { setText(e.currentTarget.value); setAt(-1); }} onKeyDown={onKeyDown} />
    <button class="btn ghost" type="submit" disabled={!d.connected || !text.trim()} title={d.connected ? "Send" : "Not connected"}>Send</button>
  </form>;
}

// Save the log to a text file, for support (the current UI's Save Serial)
const SaveIcon = () => <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
  <path d="M12 4v11M7 10l5 5 5-5M5 20h14" /></svg>;
export const SaveLogBtn = ({ d }) =>
  <button type="button" class="iconbtn sm" disabled={!d.log.length} aria-label="Save the log to a file" title="Save the log to a text file"
    onClick={() => downloadLog(d.log, { machine: d.machine })}><SaveIcon /></button>;

// Jogging needs anchors and a confirmed position, and nothing else moving
export function jogLock(k, d) {
  const s = SCREENS[k];
  if (!d.connected) return ["Not connected", "Jogging is off until the device answers."];
  if (k === "wifi") return ["Not connected", "Jogging unlocks once the device is on your network."];
  if (k === "cutting") return ["Job running", "Stop the job to jog."];
  if (s.mode === "Error") return ["Motion is disabled", "Clear the error first."];
  if (s.moving) return ["Moving", `${s.sub || s.mode}. Wait for it to finish, or press Stop.`];
  if (s.nopos) return ["Position not known", "Jogging needs anchors and a confirmed position."];
  return null;
}

// A button whose action the device may not support yet (d.notYet): then it's disabled and says why
const NotYetBtn = ({ d, id, label, send, title }) => <button class="btn ghost" type="button" disabled={!!d.notYet?.[id]}
  title={d.notYet?.[id] || title} onClick={() => send(id)}>{label}</button>;

// Spindle on / off (Mini only). It follows the spindle speed the machine reports, so a job or Stop shows here too.
// Turning it on needs the machine idle with no job; turning it off is refused only during a job (Stop ends the job
// and turns the spindle off). Off while the belts move. It lives in Settings › Tool and Z; the header's
// "Spindle running" tag shows it from every screen, and Stop (always visible) turns it off too.
export function spindleLock(k, d) {
  const s = SCREENS[k];
  if (d.notYet?.spindleOn) return d.notYet.spindleOn;
  if (!d.connected) return "Waiting for the device to answer";
  if (d.job || s.mode === "Job") return "The job controls the spindle. Press Stop to end it";
  if (d.spindle === "on") return null;   // turning it off is always allowed outside a job
  if (s.mode === "Error" || d.fluid === "Alarm") return "Clear the error first";
  if (s.moving || d.fluid !== "Idle") return "Not while the machine is moving";
  return null;
}
export function SpindleBtn({ k, d, send }) {
  const on = d.spindle === "on", why = spindleLock(k, d);
  return <button class={`btn spinbtn${on ? " on" : " ghost"}`} type="button" disabled={!!why} aria-pressed={on}
    title={why || (on ? "The spindle is running. Press to stop it (M5)" : "Start the spindle at 12,000 RPM (M3)")}
    onClick={() => send(on ? "spindleOff" : "spindleOn")}>{on && <i class="spindot" aria-hidden="true" />}{on ? "Spindle off" : "Spindle on"}</button>;
}

// Chunky jog arrows: one shape, turned for each direction (0° points up)
const Arrow = ({ deg }) => <svg class="jarrow" viewBox="0 0 24 24" width="22" height="22" aria-hidden="true" style={`transform:rotate(${deg}deg)`}>
  <path d="M12 3 L21 13 H15.5 V21 H8.5 V13 H3 Z" fill="currentColor" stroke="currentColor" stroke-width="1.5" stroke-linejoin="round" /></svg>;
const House = () => <svg viewBox="0 0 24 24" width="24" height="24" aria-hidden="true" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round">
  <path d="M3 11.5 12 4l9 7.5" /><path d="M5.5 10v9.5h4.5V14h4v5.5h4.5V10" /></svg>;

// The XY jog directions: [dx, dy, arrow angle, axis label]. The straight ones say which way the machine moves.
const JOG_DIRS = [[-1, 1, -45, ""], [0, 1, 0, "+Y"], [1, 1, 45, ""], [-1, 0, -90, "−X"], null, [1, 0, 90, "+X"],
  [-1, -1, -135, ""], [0, -1, 180, "−Y"], [1, -1, 135, ""]];
const DIR_NAMES = ["Up left", "Up", "Up right", "Left", "", "Right", "Down left", "Down", "Down right"];


// A jog step box: [text, setText, the step in mm (0 when it isn't a positive length)]. Starts at the unit's default and
// goes back to it when the units change, so a step typed in mm never jogs as inches.
export function useJogStep(u, axis) {
  const [text, setText] = useState(String(JOG_DEFAULT[u][axis]));
  const first = useRef(true);
  useEffect(() => { if (first.current) { first.current = false; return; } setText(String(JOG_DEFAULT[u][axis])); }, [u]);
  const mm = parseLength(text, u);
  return [text, setText, mm > 0 ? mm : 0];
}
// The step presets, offered as each step box's list
export const JogSteps = ({ u }) => <datalist id="jogsteps">{JOG_STEPS[u].map(v => <option value={String(v)} />)}</datalist>;

export function JogPad({ k, d, send }) {
  // One XY step: the user's own value, typed in the page's units (10 mm or 0.5 in to start; presets in the box's list).
  // Z has its own step, typed between Z+ and Z−. Both are sent as mm.
  const u = useUnits();
  const [step, setStep, size] = useJogStep(u, "xy");
  const [zStep, setZStep, zMm] = useJogStep(u, "z");
  const lock = jogLock(k, d);
  const j = (dx, dy) => send("jog", { dx: dx * size, dy: dy * size, dz: 0 });
  // Z on the Mini stops at the ends of travel: app.jsx cuts the step short and the top bar says why
  const jz = dir => send("jog", { dx: 0, dy: 0, dz: dir * zMm });
  // At an end of travel the button that way is grayed out (Mini only), so it's clear Z can't go further. aria-disabled, not
  // disabled: a disabled button gets no hover, so its tooltip (why it's gray) would never show. A press still goes to send,
  // which sends nothing and shows the end-of-travel warning: every try to go past the end says why it didn't move
  const mini = d.toolSteps !== false, atTop = mini && !zJog(1, d.pos.z).dz, atBottom = mini && !zJog(-1, d.pos.z).dz;
  return <div class="jogwrap"><JogSteps u={u} />
    <div class="jogtop">
      <label class="chipin on"><span>Step</span><input type="text" inputmode={numMode(u)} list="jogsteps" value={step} aria-label={`XY step size in ${unitName(u)}`}
        onInput={e => setStep(e.currentTarget.value)} /><span>{u}</span></label>
      <NotYetBtn d={d} id="rehomeZ" label="Reset Z" send={send}
        title="Raises the spindle to the light beam and makes that machine Z 0. Set Z again afterwards." />
      <NotYetBtn d={d} id="park" label="Park" send={send} />
    </div>
    <div class="compass">
      <div class="xy">{JOG_DIRS.map((v, i) => v
        ? <button type="button" aria-label={`${DIR_NAMES[i]} ${step} ${u}`} disabled={!size} onClick={() => j(v[0], v[1])}>
            <Arrow deg={v[2]} />{v[3] && <span class="jlabel">{v[3]}</span>}</button>
        : <button type="button" class="home" aria-label="Go to your home (work 0, 0)" title="Go to your home (work 0, 0)"
            onClick={() => send("jog", { dx: d.wco.x - d.pos.x, dy: d.wco.y - d.pos.y })}><House /></button>)}
      </div>
      <div class="zcol">
        <button type="button" class="z" aria-label={`Z up ${zStep} ${u}`} disabled={!zMm} aria-disabled={atTop}
          title={atTop ? "Top of travel: Z is at the light beam. Higher would push the bit out" : undefined} onClick={() => jz(1)}><Arrow deg={0} /><span class="jlabel">+Z</span></button>
        {/* Z's home: work Z 0, the Z that Set Z set (G0). Reset Z, above, is the spindle board's homing to the beam */}
        <button type="button" class="z home" aria-label="Move Z to your home (work Z 0)" title="Move Z to your home (work Z 0)"
          disabled={!!lock} onClick={() => send("zToWork")}><House /><span class="jlabel">Z 0</span></button>
        <button type="button" class="z" aria-label={`Z down ${zStep} ${u}`} disabled={!zMm} aria-disabled={atBottom}
          title={atBottom ? "Bottom of travel: Z can't go lower" : undefined} onClick={() => jz(-1)}><Arrow deg={180} /><span class="jlabel">−Z</span></button>
        <label class="zstep"><input type="text" inputmode={numMode(u)} list="jogsteps" value={zStep} aria-label={`Z step size in ${unitName(u)}`}
          onInput={e => setZStep(e.currentTarget.value)} /><span>{u}</span></label>
      </div>
    </div>
    <PosReadout d={d} nopos={!!lock && SCREENS[k].nopos} />
    {/* Reset Z finds the top of travel (the spindle's light beam); Set Z makes where the bit is now work Z 0 */}
    {/* One click: home is where the machine is now. Typing a home, and Reset home, are in Settings › Home */}
    <div class="row"><NotYetBtn d={d} id="setHomeXY" label="Set home XY" send={send} />
      <NotYetBtn d={d} id="setZ" label="Set Z" send={send} /></div>
    {lock && <div class="locked"><div><b>{lock[0]}</b><span>{lock[1]}</span></div></div>}
  </div>;
}

const BELT_NAMES = ["TL", "TR", "BL", "BR"];
// The app header, above the setup or mode bar on every screen: the Maslow logo, the machine this page is
// connected to, the connection, and Settings. These live only here.
// The activity indicator: what's running (flow/activity.js), with a bar when its length is known and a spinner when it
// isn't. `same` hides the label when the mode bar beside it already says it (the phone).
export function Activity({ k, d, same }) {
  const a = activity(k, d);
  if (!a) return null;
  const pct = a.frac == null ? null : Math.round(100 * a.frac);
  const text = [!(same && a.label === same) && a.label, a.detail, pct != null && `${pct} %`].filter(Boolean).join(" · ");
  return <span class={`acttag${text ? "" : " bare"}`} role="status" aria-label={`${a.label}${a.detail ? `, ${a.detail}` : ""}${pct != null ? `, ${pct} %` : ", running"}`} title={a.label}>
    {pct == null ? <i class="actspin" aria-hidden="true" /> : <i class="actbar" aria-hidden="true"><b style={`width:${pct}%`} /></i>}
    {text && <span class="actlabel">{text}</span>}</span>;
}

export function AppHeader({ k, d, onSettings, openSettings, notice, setNotice, children }) {
  return <header class="apphead">
    <img class="logo" src={logo} alt="Maslow" />
    <MachineTag d={d} />
    {k && <Activity k={k} d={d} />}
    {d.spindle === "on" && <span class="spintag" role="status"><i class="spindot" aria-hidden="true" />Spindle running</span>}
    {notice && <span class={`noticetag${notice.bad ? " bad" : ""}`} role="status">{notice.text}
      <button type="button" aria-label="Dismiss" onClick={() => setNotice(null)}>×</button></span>}
    {openSettings && <UpdateNotice d={d} openSettings={openSettings} />}
    <span class="apphead-gap" />
    <Conn d={d} />
    <button class="gear" type="button" aria-label="Settings" onClick={onSettings}>⚙</button>
    {children}
  </header>;
}

// The machine this page is connected to, as a small tag ("Maslow Mini")
export const MachineTag = ({ d }) => d.machine ? <span class="machinetag" title="The machine this page is connected to">{d.machine}</span> : null;

// The File card: the running job's progress, or what the chosen file will cut
function FileCard({ d, a }) {
  const u = useUnits();
  if (d.job) {
    const pct = Number(d.job.total) > 0 ? Math.min(100, Math.round(100 * d.job.line / d.job.total)) : null;
    return <div class="mini"><span>File</span><b class="fname">{d.job.file}</b>
      <div class="bar"><i style={`width:${pct ?? 0}%`}></i></div>
      <small>line {d.job.line} / {d.job.total} · {pct == null ? "counting the file's lines…" : `${pct}% of the lines`}</small></div>;
  }
  const name = a.file;
  if (!name) return <div class="mini"><span>File</span><p class="note" style="margin:0">No file chosen yet</p></div>;
  const f = d.files.find(x => x.name === name) || {};
  const g = d.gcode?.file === name ? d.gcode : null;
  const e = g?.status === "ready" && g.extent;
  const size = e ? `${fmt(e.max.x - e.min.x, u, "size")} × ${fmtU(e.max.y - e.min.y, u, "size")} · ${jobPlacement(e, u)}`
    : f.w ? `${fmt(f.w, u, "size")} × ${fmtU(f.h, u, "size")}` : null;
  const depth = e ? `${fmtU(Math.max(0, -e.min.z), u, "fine")} deep` : f.depth != null ? `${fmtU(f.depth, u, "fine")} deep` : null;
  const extra = [size, depth, f.minutes ? `about ${f.minutes} min` : null, g?.lineCount ? `${g.lineCount.toLocaleString()} lines` : null].filter(Boolean);
  const zWarn = !!zWarnings(d, a, u);
  return <div class="mini"><span>File</span><b class="fname">{name}</b>
    <small>{g?.status === "reading" ? "reading the file…" : g?.status === "failed" ? `couldn't read it: ${g.detail || ""}` : extra.join(" · ") || f.size}</small>
    {zWarn && <p class="alert">Check Z: the file goes too deep or too high for this bit</p>}</div>;
}

// Belt lengths and motor currents, live from the status report. Desktop shows them as toggled overlays on the
// visuals (they'll become a graphic overlay later); the phone shows them as tabs in Details.
export function BeltsView({ k, d }) {
  const s = SCREENS[k];
  if (d.maslow === 0) return <p class="note">Belt lengths aren't known yet.</p>;
  return <div class={`belts${s.stale ? " stale" : ""}`}>{d.belts.map((v, i) => <><span>{BELT_NAMES[i]}</span><span class="bar"><i style={`width:${Math.min(100, v / 15)}%`}></i></span><span>{v.toFixed(1)} mm</span></>)}</div>;
}
export function MotorsView({ k, d }) {
  const s = SCREENS[k];
  if (!d.motorCurrent) return <p class="note">Motor currents show here when the machine reports them.</p>;
  // MC is raw ADC 0–4095; the current UI converts it to mA this way (docs/protocol.md)
  const mA = (adc) => Math.round(1000 * 3.3 * adc / 4095 / 1.5);
  const mc = d.motorCurrent;
  return <div class={`belts${s.stale ? " stale" : ""}`}>{[mc.tl, mc.tr, mc.bl, mc.br].map((v, i) => <><span>{BELT_NAMES[i]}</span><span class="bar"><i style={`width:${Math.min(100, mA(v) / 20)}%`}></i></span><span>{mA(v)} mA</span></>)}</div>;
}

// MC is raw ADC 0–4095, converted to mA as the current UI does (docs/protocol.md); the job recorder uses it too
export { adcToMilliamps };

// The Status, Position and File cards
export function DetailCards({ k, d, a }) {
  const s = SCREENS[k], u = useUnits();
  return <div class="minis">
    <div class="mini"><span>Status</span><p class={s.alert ? "alert" : ""}>{prose(s.msg, u)}</p></div>
    <div class="mini"><span>Position · {u}</span><PosReadout d={d} nopos={s.nopos} stale={s.stale} /></div>
    <FileCard d={d} a={a} />
  </div>;
}

// Details on a phone: the cards, then Belts and Motors as tabs
export function DetailsBody({ k, d, a }) {
  const [tab, setTab] = useState("belts");
  const s = SCREENS[k];
  return <>
    <DetailCards k={k} d={d} a={a} />
    <div class="dstats">
      <div class="dtabs" role="tablist">{[["belts", "Belts"], ["motors", "Motors"]].map(([id, n]) =>
        <button type="button" role="tab" aria-selected={id === tab} onClick={() => setTab(id)}>{n}</button>)}
        <span class={`dlive${s.stale ? " off" : ""}`}>{s.stale ? "out of date" : ""}</span></div>
      <div class="dbody">{tab === "belts" ? <BeltsView k={k} d={d} /> : <MotorsView k={k} d={d} />}</div>
    </div>
  </>;
}

const UploadIcon = () => <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
  <path d="M12 15V4M7 9l5-5 5 5M4 15v4a1 1 0 0 0 1 1h14a1 1 0 0 0 1-1v-4" /></svg>;
const TrashIcon = () => <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
  <path d="M4 7h16M10 11v6M14 11v6M6 7l1 12a1 1 0 0 0 1 1h8a1 1 0 0 0 1-1l1-12M9 7V4h6v3" /></svg>;

// The upload icon, for the File management header (desktop) or the top of the Files section (phone)
export function UploadBtn({ k, a, setA, send, mark }) {
  const locked = SCREENS[k].mode === "Job";
  return <button type="button" class="iconbtn" aria-label="Upload a file" title={locked ? "You can't upload during a job" : "Upload a file"} disabled={locked}
    onClick={() => Promise.resolve(send("uploadFile")).then(f => { if (f && (a.file || isSetup(k))) { mark(7); setA({ file: f }); } })}><UploadIcon /></button>;
}

export function FilesBody({ k, d, a, setA, send, mark, queue, setQueue, upload = false }) {
  const locked = SCREENS[k].mode === "Job";
  // Deleting can't be undone, so the trash asks once: the first press arms it ("Delete"), the second deletes
  const [armed, setArmed] = useState(null);
  const del = name => {
    if (armed !== name) { setArmed(name); return; }
    setArmed(null);
    if (a.file === name) setA({ file: null });
    send("deleteFile", { name });
  };
  return <>
    {upload && <div class="fhead"><span>{d.files.length} file{d.files.length === 1 ? "" : "s"} on the SD card</span>
      <UploadBtn k={k} a={a} setA={setA} send={send} mark={mark} /></div>}
    <QueueBox ctx={{ queue, setQueue, a, setA, mark }} locked={locked} />
    {!d.files.length && <p class="note">No files yet. Upload one with the upload icon.</p>}
    <ul class="files">{d.files.map(f => {
      const running = d.job?.file === f.name;
      return <li class={`${f.name === a.file ? "sel" : ""}${armed === f.name ? " armed" : ""}`} onMouseLeave={() => armed === f.name && setArmed(null)}>
        <button type="button" class="fbtn" disabled={locked} onClick={() => { mark(7); setA({ file: f.name }); }}>
          <span>{f.name}</span><span>{f.size}</span></button>
        <button type="button" class="ftrash" disabled={locked || running} onBlur={() => armed === f.name && setArmed(null)}
          aria-label={armed === f.name ? `Confirm: delete ${f.name}` : `Delete ${f.name}`} title={armed === f.name ? "Press again to delete" : "Delete this file"}
          onClick={() => del(f.name)}><TrashIcon />{armed === f.name && <span>Delete</span>}</button>
      </li>;
    })}</ul>
    {locked && <p class="note">You can't change or delete files during a job.</p>}
    {d.sd && <p class="note sdspace" title="From the SD card's file list">SD card: {d.sd.used} used of {d.sd.total}{d.sd.percent != null && ` (${d.sd.percent} %)`}</p>}
  </>;
}
