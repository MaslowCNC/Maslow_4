import { useEffect, useLayoutEffect, useRef, useState } from "preact/hooks";
import { visibleWindow, runningLine, scrollToLine } from "./gcodeview.js";

// The log's G-code tab: the chosen file's lines (the text machine.js already read for the preview), numbered, with the
// running line highlighted and kept in view during a job. Only the lines in view are drawn (gcodeview.js), each row
// LH pixels high, so a file of hundreds of thousands of lines scrolls as easily as a short one.
const LH = 18;

// Log or G-code, remembered in this browser
const TAB_KEY = "maslow.logTab";
export function useLogTab() {
  const [tab, setTabState] = useState(() => { try { return localStorage.getItem(TAB_KEY) === "gcode" ? "gcode" : "log"; } catch { return "log"; } });
  const set = (t) => { setTabState(t); try { localStorage.setItem(TAB_KEY, t); } catch { /* not remembered */ } };
  return [tab, set];
}
export const LogSwitch = ({ tab, setTab }) =>
  <span class="logswitch" role="tablist" aria-label="Log or G-code">
    {[["log", "Log"], ["gcode", "G-code"]].map(([id, label]) =>
      <button type="button" role="tab" aria-selected={tab === id} class={tab === id ? "on" : ""} onClick={() => setTab(id)}>{label}</button>)}
  </span>;

export function GcodeView({ d }) {
  const g = d.gcode, ref = useRef(null), ours = useRef(-1);
  const lines = g?.status === "ready" ? g.lines || [] : null;
  const cur = lines ? runningLine(d.job, g) : null;
  const [box, setBox] = useState({ top: 0, h: 400 });
  const [follow, setFollow] = useState(true);
  const measure = (el) => setBox({ top: el.scrollTop, h: el.clientHeight });
  useLayoutEffect(() => {
    const el = ref.current;
    if (!el) return;
    measure(el);
    const ro = new ResizeObserver(() => measure(el));
    ro.observe(el);
    return () => ro.disconnect();
  }, [!!lines]);
  // A new job or another file follows the running line again
  useEffect(() => setFollow(true), [d.job?.file, g?.file]);
  useLayoutEffect(() => {
    const el = ref.current;
    if (!el || !cur || !follow) return;
    const top = scrollToLine(cur, { scrollTop: el.scrollTop, height: el.clientHeight, lineHeight: LH });
    if (top == null) return;
    el.scrollTop = top;
    ours.current = el.scrollTop;
    measure(el);
  }, [cur, follow, !!lines]);
  // A scroll we didn't make, during a job, is the user reading elsewhere: stop following until they ask again
  const onScroll = (e) => {
    const el = e.currentTarget;
    measure(el);
    if (cur && Math.abs(el.scrollTop - ours.current) > 1) setFollow(false);
  };

  if (!g) return <p class="gc-note">No file chosen. Choose one in Files to see its G-code here.</p>;
  if (g.status === "failed") return <p class="gc-note">Couldn't read {g.file}: {g.detail}</p>;
  if (!lines) return <p class="gc-note">Reading {g.file}{g.total ? ` (${Math.floor(100 * g.loaded / g.total)} %)` : ""}…</p>;
  if (!lines.length) return <p class="gc-note">{g.file} is empty.</p>;
  const { first, last } = visibleWindow({ scrollTop: box.top, height: box.h, lineHeight: LH, count: lines.length });
  const rows = [];
  for (let i = first; i < last; i++)
    rows.push(<div class={i + 1 === cur ? "on" : undefined} aria-current={i + 1 === cur ? "step" : undefined}><i>{i + 1}</i>{lines[i] || " "}</div>);
  return <div class="gcode">
    <div class="gc-scroll" ref={ref} onScroll={onScroll} tabindex="0" aria-label={`G-code of ${g.file}, ${lines.length} lines`}
      style={`--lh:${LH}px;--ln:${String(lines.length).length + 1}ch`}>
      <div class="gc-all" style={`height:${lines.length * LH}px`}>
        <div class="gc-rows" style={`transform:translateY(${first * LH}px)`}>{rows}</div>
      </div>
    </div>
    {cur && !follow && <button type="button" class="btn ghost gc-follow" onClick={() => setFollow(true)}>Follow line {cur}</button>}
  </div>;
}
