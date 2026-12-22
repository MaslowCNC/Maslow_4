import { useState, useRef, useEffect, useMemo } from "preact/hooks";
import { SCREENS, STEP_HELP, isSetup, stepName } from "../flow/screens.js";
import { stopActs } from "../flow/stop.js";
import { ask, mainActions } from "../flow/asks.jsx";
import { prose } from "../units.js";
import { move, resize, zoneAt, neighbour, minSize, withOptional, GAP, DEFAULT } from "./layout.js";
import { MacroPanel } from "./macros.jsx";
import { Btn, BackArrow, mainButtons, AppHeader, ModePill, DetailCards, progress, Segs, StepArt, Frame, LogView, JogPad, DetailsBody, FilesBody, UploadBtn, VisReadouts, CommandBox, SaveLogBtn, jogLock } from "./parts.jsx";
import { GcodeView, LogSwitch, useLogTab } from "./gcodeview.jsx";
import { Toolpath3D } from "./view3d.jsx";

export const StopBtn = ({ send, label = "Stop" }) => <button class="btn danger" type="button" onClick={() => send("stop")}>{label}</button>;

function SetupBar({ k, ctx, onSettings }) {
  const [open, setOpen] = useState(false);
  const s = SCREENS[k], step = s.step, q = ask(k, ctx);
  const { skipped, label } = progress(step, ctx.a.ran);
  return <div class="banner gtop">
    <div class="gmeta"><span style="display:flex;align-items:center;gap:8px"><BackArrow buttons={q.buttons} /><ModePill s={s} small />{label}</span><b>{stepName(k)}</b><Segs step={step} skipped={skipped} /></div>
    <div class="gthumb"><StepArt step={step} d={ctx.d} class="" /></div>
    <span class={`gtext${q.alert ? " alert" : ""}`}>{q.text}</span>
    {q.input}
    <div class="bbtns">{mainButtons(q.buttons).map(b => <Btn b={b} />)}
      {stopActs(ctx.d) && !q.buttons.some(b => b.style === "stopping") && <StopBtn send={ctx.send} />}</div>
    {open && <div class="gmore"><div class="gbig"><StepArt step={step} d={ctx.d} class="" /><span>Placeholder: moving line art showing how to {stepName(k).toLowerCase()}</span></div>
      <div class="ghelp"><b>{stepName(k)}</b><ol>{STEP_HELP[step].map(x => <li>{prose(x, ctx.units)}</li>)}</ol></div></div>}
    <div class="gtoggle"><button type="button" aria-expanded={open} aria-label={`${open ? "Hide" : "Show"} step details`} onClick={() => setOpen(!open)}>
      <svg viewBox="0 0 16 10" width="16" height="10" aria-hidden="true"><path d="M2 2l6 6 6-6" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" /></svg></button></div>
  </div>;
}

function ModeBar({ k, ctx, onSettings }) {
  const s = SCREENS[k], q = ask(k, ctx), main = mainActions(k, ctx);
  const showStop = stopActs(ctx.d);   // only while a press does something, on any screen (flow/stop.js)
  return <div class="banner combined" style={`--tone:${s.tone}`}>
    <div class="bstate"><BackArrow buttons={q.buttons} /><ModePill s={s} />{s.sub && <span class="sub">{s.sub}</span>}</div>
    <span class={`bexplain${s.alert || q.alert ? " alert" : ""}`}>{q.text || prose(s.msg, ctx.units)}</span>
    {q.input}
    <div class="bbtns">{[...mainButtons(q.buttons), ...main].map(b => <Btn b={b} />)}{showStop && <StopBtn send={ctx.send} />}</div>
  </div>;
}

export function TopBar(props) {
  return isSetup(props.k) ? <SetupBar {...props} /> : <ModeBar {...props} />;
}

// A toggle beside the visual's tabs: an overlay on the frame drawing (on the Toolpath tab, belts and motors show as text)
const Toggle = ({ on, set, children }) =>
  <button type="button" class={`tgl${on ? " on" : ""}`} aria-pressed={on} onClick={() => set(!on)}>{children}</button>;

const TITLES = { drawing: "drawing", cards: "Status, Position and File", jog: "Jog / Home", files: "File management" };
const ARROWS = { ArrowLeft: "left", ArrowRight: "right", ArrowUp: "up", ArrowDown: "down" };
const SIDE = { left: "left", right: "right", up: "top", down: "bottom" };

// While arranging, a cover over each panel: drag it onto another panel (its edge to sit beside it, its middle to swap).
// From the keyboard, an arrow swaps with the panel on that side, Shift + arrow moves past it.
const Cover = ({ id, dock }) =>
  <button type="button" class="arrange" aria-label={`Move the ${TITLES[id]} panel`} title="Drag onto another panel: an edge to sit beside it, the middle to swap. Arrow keys swap with a neighbour; Shift + arrow moves past it."
    onPointerDown={(e) => dock.grab(id, e)} onKeyDown={(e) => dock.key(id, e)}>
    <svg viewBox="0 0 24 24" width="28" height="28" aria-hidden="true"><path d="M12 2v20M2 12h20M12 2l-3 3M12 2l3 3M12 22l-3-3M12 22l3-3M2 12l3-3M2 12l3 3M22 12l-3-3M22 12l-3 3" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" /></svg>
  </button>;

// The gap between two panels (or groups of them). While arranging, drag it, or focus it and use the arrow keys, to resize.
function Edge({ node, path, i, dock }) {
  const row = node.d === "row";
  if (!dock.on) return <div class="edge" aria-hidden="true" />;
  const share = Math.round(100 * node.s[i] / (node.s[i] + node.s[i + 1]));
  return <div class={`edge on ${row ? "v" : "h"}`} role="separator" tabindex="0" aria-orientation={row ? "vertical" : "horizontal"}
    aria-label={`Resize: ${row ? "width" : "height"}`} aria-valuenow={share} aria-valuemin="0" aria-valuemax="100"
    onPointerDown={(e) => dock.pull(path, i, row, e)} onKeyDown={(e) => dock.nudge(path, i, row, e)} />;
}

// One split of the layout tree as a CSS grid: its children, with a gap (a resize edge while arranging) between each
function Split({ n, path, panels, dock }) {
  if (typeof n === "string") return panels[n];
  const along = n.d === "row" ? 0 : 1;
  const tracks = n.c.map((c, i) => `minmax(${minSize(c)[along]}px, ${n.s[i]}fr)`).join(` ${GAP}px `);
  return <div class="split" style={n.d === "row" ? `grid-template-columns:${tracks}` : `grid-template-rows:${tracks}`}>
    {n.c.flatMap((c, i) => [i > 0 && <Edge node={n} path={path} i={i - 1} dock={dock} />, <Split n={c} path={[...path, i]} panels={panels} dock={dock} />])}
  </div>;
}

// The ⋮ menu right of Settings: turns arranging the panels on and off, and resets them
function LayoutMenu({ on, setOn, reset, isDefault }) {
  const [open, setOpen] = useState(false);
  const ref = useRef(null);
  useEffect(() => {
    if (!open) return;
    const away = (e) => { if (!ref.current?.contains(e.target)) setOpen(false); };
    const esc = (e) => { if (e.key === "Escape") { setOpen(false); ref.current?.querySelector(".gear")?.focus(); } };
    addEventListener("pointerdown", away); addEventListener("keydown", esc);
    return () => { removeEventListener("pointerdown", away); removeEventListener("keydown", esc); };
  }, [open]);
  return <span class="lmenu" ref={ref}>
    {on && <button type="button" class="btn sm" onClick={() => setOn(false)}>Done arranging</button>}
    <button type="button" class={`gear${on ? " lit" : ""}`} aria-label="Layout" aria-haspopup="menu" aria-expanded={open} onClick={() => setOpen(!open)}>
      <svg viewBox="0 0 4 16" width="4" height="16" aria-hidden="true"><circle cx="2" cy="2" r="1.6" fill="currentColor" /><circle cx="2" cy="8" r="1.6" fill="currentColor" /><circle cx="2" cy="14" r="1.6" fill="currentColor" /></svg></button>
    {open && <div class="lpop" role="menu">
      <button type="button" role="menuitemcheckbox" aria-checked={on} onClick={() => { setOn(!on); setOpen(false); }}>
        <span class="lcheck" aria-hidden="true">{on ? "✓" : ""}</span>Rearrange panels</button>
      <button type="button" role="menuitem" disabled={isDefault} onClick={() => { reset(); setOpen(false); }}>
        <span class="lcheck" aria-hidden="true" />Reset layout</button>
    </div>}
  </span>;
}

// Moving and resizing panels (the arrangement itself is in ./layout.js, remembered per browser by the app)
function useDock(layout, setLayout, on) {
  const [live, setLive] = useState(null);   // the tree while a drag is under way
  const [drop, setDrop] = useState(null);   // { id, target, zone, box } while moving a panel
  const board = useRef(null), focus = useRef(null);
  const tree = live || layout;
  useEffect(() => { if (focus.current) { board.current?.querySelector(focus.current)?.focus(); focus.current = null; } });
  const rects = () => Object.fromEntries([...board.current.querySelectorAll("[data-panel]")].map(el => [el.dataset.panel, el.getBoundingClientRect()]));
  // The two tracks either side of an edge, in px
  const sizes = (edge, row) => {
    const a = edge.previousElementSibling.getBoundingClientRect(), b = edge.nextElementSibling.getBoundingClientRect();
    return row ? [a.width, b.width] : [a.height, b.height];
  };
  return {
    tree, drop, board, on,
    grab(id, e) {
      if (e.button !== 0) return;
      e.preventDefault();
      const handle = e.currentTarget;
      handle.setPointerCapture(e.pointerId);
      let last = { id };
      const show = (v) => { last = v; setDrop(v); };
      const onMove = (ev) => {
        const el = document.elementFromPoint(ev.clientX, ev.clientY)?.closest("[data-panel]");
        if (!el || !board.current.contains(el) || el.dataset.panel === id) return show({ id });
        const r = el.getBoundingClientRect(), b = board.current.getBoundingClientRect(), zone = zoneAt(r, ev.clientX, ev.clientY);
        const box = { left: r.left - b.left + board.current.scrollLeft, top: r.top - b.top + board.current.scrollTop, width: r.width, height: r.height };
        if (zone === "left" || zone === "right") box.width /= 2;
        if (zone === "top" || zone === "bottom") box.height /= 2;
        if (zone === "right") box.left += box.width;
        if (zone === "bottom") box.top += box.height;
        show({ id, target: el.dataset.panel, zone, box });
      };
      let done = false;
      const end = (cancel) => {
        if (done) return;
        done = true;
        removeEventListener("pointermove", onMove); removeEventListener("pointerup", onUp);
        removeEventListener("pointercancel", onCancel); removeEventListener("keydown", onKey, true);
        try { handle.releasePointerCapture(e.pointerId); } catch { /* already released */ }
        setDrop(null);
        if (!cancel && last.target) setLayout(move(tree, id, last.target, last.zone));
      };
      const onUp = () => end(false), onCancel = () => end(true);
      const onKey = (ev) => { if (ev.key === "Escape") { ev.preventDefault(); ev.stopPropagation(); end(true); } };
      // On the window, so the drag ends even if the handle is redrawn under the pointer
      addEventListener("pointermove", onMove); addEventListener("pointerup", onUp);
      addEventListener("pointercancel", onCancel); addEventListener("keydown", onKey, true);
      setDrop({ id });
    },
    key(id, e) {
      const dir = ARROWS[e.key];
      if (!dir) return;
      e.preventDefault();
      const nb = neighbour(rects(), id, dir);
      if (!nb) return;
      focus.current = `[data-panel="${id}"] .arrange`;
      setLayout(move(tree, id, nb, e.shiftKey ? SIDE[dir] : "center"));
    },
    pull(path, i, row, e) {
      if (e.button !== 0) return;
      e.preventDefault();
      const edge = e.currentTarget, [a, b] = sizes(edge, row), start = row ? e.clientX : e.clientY, base = tree;
      edge.setPointerCapture(e.pointerId);
      let next = base;
      const onMove = (ev) => { next = resize(base, path, i, a, b, (row ? ev.clientX : ev.clientY) - start); setLive(next); };
      const onUp = () => {
        removeEventListener("pointermove", onMove); removeEventListener("pointerup", onUp); removeEventListener("pointercancel", onUp);
        setLive(null); if (next !== base) setLayout(next);
      };
      addEventListener("pointermove", onMove); addEventListener("pointerup", onUp); addEventListener("pointercancel", onUp);
    },
    nudge(path, i, row, e) {
      const step = { [row ? "ArrowLeft" : "ArrowUp"]: -1, [row ? "ArrowRight" : "ArrowDown"]: 1 }[e.key];
      if (!step) return;
      e.preventDefault();
      const [a, b] = sizes(e.currentTarget, row);
      setLayout(resize(tree, path, i, a, b, step * (e.shiftKey ? 80 : 20)));
    }
  };
}

export function Desktop({ k, ctx, onSettings, overlay }) {
  const s = SCREENS[k];
  const [logOpen, setLogOpen] = useState(true);
  const [logTab, setLogTab] = useLogTab();
  const [view, setView] = useState("frame");
  const [showBelts, setShowBelts] = useState(false);
  const [showMotors, setShowMotors] = useState(false);
  const [showWorkspace, setShowWorkspace] = useState(true);
  const [arranging, setArranging] = useState(false);
  // The Macros panel shows only while there are macros (layout.js, withOptional)
  const hasMacros = !!ctx.d.macros?.list?.length;
  const layout = useMemo(() => withOptional(ctx.layout, { macros: hasMacros }), [ctx.layout, hasMacros]);
  const dock = useDock(layout, ctx.setLayout, arranging);
  const P = (id, cls, children) =>
    <section class={`panel${cls ? ` ${cls}` : ""}${dock.drop?.id === id ? " moving" : ""}`} data-panel={id}>{children}{arranging && <Cover id={id} dock={dock} />}</section>;
  const panels = {
    // The drawing (Frame or Toolpath, with the log, the workspace and the belt and motor readouts when toggled)
    drawing: P("drawing", "vis merged", <><div class="tabs" role="tablist" aria-label="Drawing">
        {[["frame", "Frame"], ["toolpath", "Toolpath"], ["3d", "3D"]].map(([id, label]) =>
          <button type="button" role="tab" class={`vtab${view === id ? " on" : ""}`} aria-selected={view === id} onClick={() => setView(id)}>{label}</button>)}
        <span class="tabs-gap" />
        <Toggle on={showBelts} set={setShowBelts}>Belts</Toggle><Toggle on={showMotors} set={setShowMotors}>Motors</Toggle>
        <Toggle on={showWorkspace} set={setShowWorkspace}>Workspace</Toggle></div>
      <div class="visbody">
        {view === "3d" ? <Toolpath3D d={ctx.d} />
          : <Frame k={k} d={ctx.d} view={view} showLengths={showBelts} showCurrents={showMotors} showWorkspace={showWorkspace} tolerance={ctx.tolerance} sledMass={ctx.sledMass} trace={ctx.trace} />}
        {view !== "frame" && <VisReadouts d={ctx.d} belts={showBelts} motors={showMotors} />}
        <span class="viscap">{s.nopos && s.moving ? "Position isn't live while the belts move" : s.stale ? "Last known position" : ""}</span>
        <div class="inset" style={logOpen ? "" : "bottom:auto"}><div class="ph"><span class="logtitle"><LogSwitch tab={logTab} setTab={setLogTab} />{logTab === "log" && <SaveLogBtn d={ctx.d} />}</span><button type="button" class="linkbtn" onClick={() => setLogOpen(!logOpen)}>{logOpen ? "collapse ▾" : "expand ▸"}</button></div>
          {logOpen && <div class="pb logbody">{logTab === "gcode" ? <GcodeView d={ctx.d} /> : <><LogView d={ctx.d} />{ctx.commandBox && <CommandBox d={ctx.d} send={ctx.send} />}</>}</div>}</div>
      </div></>),
    cards: P("cards", "cardpanel", <div class="viscards"><DetailCards k={k} d={ctx.d} a={ctx.a} /></div>),
    jog: P("jog", "", <><div class="ph">Jog / Home<small></small></div><div class="pb"><JogPad k={k} d={ctx.d} send={ctx.send} /></div></>),
    macros: P("macros", "", <><div class="ph">Macros<small></small></div><div class="pb"><MacroPanel d={ctx.d} send={ctx.send} lock={jogLock(k, ctx.d)} /></div></>),
    files: P("files", "", <><div class="ph">File management<UploadBtn k={k} {...ctx} /></div><div class="pb"><FilesBody k={k} {...ctx} /></div></>)
  };
  const [mw, mh] = minSize(dock.tree);
  return <div class="screen app">
    {/* One card on top: the app header, a thin line, then the setup guide or the mode bar. It never moves: the
        panels below can be arranged (the ⋮ menu, ./layout.js) */}
    <div class="topbox" style={`--tone:${isSetup(k) ? "var(--setup)" : s.tone}`}>
      <AppHeader k={k} d={ctx.d} onSettings={onSettings} openSettings={ctx.openSettings} notice={ctx.notice} setNotice={ctx.setNotice}>
        <LayoutMenu on={arranging} setOn={setArranging} reset={ctx.resetLayout} isDefault={ctx.layout === DEFAULT} /></AppHeader>
      <TopBar k={k} ctx={ctx} onSettings={onSettings} />
    </div>
    <div class={`board dock${arranging ? " arranging" : ""}${dock.drop ? " dragging" : ""}`} ref={dock.board}>
      <div class="dockroot" style={`min-width:${mw}px;min-height:${mh}px`}><Split n={dock.tree} path={[]} panels={panels} dock={dock} /></div>
      {dock.drop?.box && <div class={`dropzone ${dock.drop.zone}`} style={Object.entries(dock.drop.box).map(([p, v]) => `${p}:${v}px`).join(";")} aria-hidden="true" />}
    </div>
    {overlay}
  </div>;
}
