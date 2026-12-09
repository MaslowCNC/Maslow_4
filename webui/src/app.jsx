import { useEffect, useMemo, useRef, useState } from "preact/hooks";
import { createSimulator } from "./device/simulator.js";
import { createMachine } from "./device/machine.js";
import { derive, freshAnswers, isSetup, SCREENS, zLost, afterToolChange } from "./flow/screens.js";
import { Desktop } from "./ui/desktop.jsx";
import { load as loadLayout, save as saveLayout, DEFAULT as DEFAULT_LAYOUT } from "./ui/layout.js";
import { Phone } from "./ui/phone.jsx";
import { Legacy, legacyAnswers } from "./ui/legacy.jsx";
import { TOLERANCE, SLED_MASS } from "./accuracy.js";
import { Settings } from "./ui/modals.jsx";
import { SimPanel } from "./ui/sim.jsx";
import { savedStream } from "./ui/device.jsx";
import { createRecorder, outcomeOf } from "./device/jobrecord.js";
import { openJobStore } from "./device/jobstore.js";
import { createJobTrace } from "./flow/jobtrace.js";
import { exampleJobs } from "./device/jobrecord.sample.js";
import { handleMessage } from "./device/jobreceiver.js";
import { addRecent, readRecent } from "./device/tools.js";
import { addFile, markDone, keepOnCard, summary, readQueue } from "./flow/jobqueue.js";
import { zJog } from "./flow/fit.js";
const JOG_END_MS = 5000;   // how long the end-of-travel warning stays without Got it
import { UnitsCtx } from "./ui/parts.jsx";

// The device behind the UI: the real machine (machine.js) or the simulator, both with the same interface
// (getState, subscribe, send). ?device=machine or ?device=sim picks one. Otherwise the page uses the machine
// when the machine serves it (a production build over http), and the simulator in development.
const choice = new URLSearchParams(location.search).get("device");
const useMachine = choice ? choice === "machine" : import.meta.env.PROD && location.protocol.startsWith("http");
const device = useMachine ? createMachine() : createSimulator();
// Records each job's motor currents while this page is open (Settings › Jobs). The simulator also shows
// example jobs (one of each outcome), never saved, so the list has something in it before a job has run.
const recorder = createRecorder({ device, store: openJobStore(), examples: device.isSimulated ? exampleJobs() : [] });
// Where the encoders say the sled went during the running job, drawn in red on the Toolpath view (flow/jobtrace.js)
const trace = createJobTrace({ device });

function useDevice() {
  const [d, setD] = useState(device.getState());
  useEffect(() => device.subscribe(setD), []);
  return d;
}

// The desktop's panel arrangement (ui/layout.js), remembered in this browser
function useLayout() {
  const [tree, setTree] = useState(() => { try { return loadLayout(localStorage); } catch { return DEFAULT_LAYOUT; } });
  const set = (t) => { setTree(t); try { saveLayout(localStorage, t); } catch { /* not remembered */ } };
  return [tree, set];
}

function useNarrow(px = 760) {
  const q = `(max-width: ${px}px)`;
  const [narrow, setNarrow] = useState(() => matchMedia(q).matches);
  useEffect(() => { const m = matchMedia(q); const on = () => setNarrow(m.matches); m.addEventListener("change", on); return () => m.removeEventListener("change", on); }, []);
  return narrow;
}

// The workspace tolerance (mm) is a display preference, remembered in this browser only. Storage can be blocked
// (private windows), so it falls back to the default.
const TOL_KEY = "maslow.workspaceTolerance";
function useStored(key, fallback) {
  const [val, setVal] = useState(() => { try { const v = parseFloat(localStorage.getItem(key)); return v > 0 ? v : fallback; } catch { return fallback; } });
  const set = (v) => { setVal(v); try { localStorage.setItem(key, String(v)); } catch { /* not remembered */ } };
  return [val, set];
}
const useTolerance = () => useStored(TOL_KEY, TOLERANCE);
// The command box under the log (Settings › Advanced): off unless turned on, remembered in this browser
function useStoredFlag(key) {
  const [on, setOn] = useState(() => { try { return localStorage.getItem(key) === "1"; } catch { return false; } });
  const set = (v) => { setOn(v); try { localStorage.setItem(key, v ? "1" : "0"); } catch { /* not remembered */ } };
  return [on, set];
}
// The sled's mass with the router (kg), for the workspace on a vertical frame. Also per browser, until the firmware
// has a setting for it
const useSledMass = () => useStored("maslow.sledMass", SLED_MASS);
// The interface (Settings › Display): "new", or "legacy" (the old page's layout, ui/legacy.jsx). Per browser; ?look=legacy
// or ?look=new picks one for this visit without saving it.
const LOOK_KEY = "maslow.look";
const lookParam = new URLSearchParams(location.search).get("look");
function useLook() {
  const [look, setLookState] = useState(() => {
    if (lookParam === "legacy" || lookParam === "new") return lookParam;
    try { return localStorage.getItem(LOOK_KEY) === "legacy" ? "legacy" : "new"; } catch { return "new"; }
  });
  const set = (v) => { setLookState(v); try { localStorage.setItem(LOOK_KEY, v); } catch { /* not remembered */ } };
  return [look, set];
}

// Units (Settings › Display): "mm" or "in", per browser. Only what's shown and typed changes: the machine always works
// in mm and is always sent mm (units.js).
const UNITS_KEY = "maslow.units";
function useUnits() {
  const [u, setU] = useState(() => { try { return localStorage.getItem(UNITS_KEY) === "in" ? "in" : "mm"; } catch { return "mm"; } });
  const set = (v) => { setU(v); try { localStorage.setItem(UNITS_KEY, v); } catch { /* not remembered */ } };
  return [u, set];
}

// The tool library (device/tools.js) is on the board; which bit is loaded and the stick-outs typed at the Set Z step
// are per browser, since each person at the machine says what they put in
function useLoadedTool() {
  const [id, setId] = useState(() => { try { return localStorage.getItem("maslow.loadedTool") || ""; } catch { return ""; } });
  const set = (v) => { setId(v || ""); try { localStorage.setItem("maslow.loadedTool", v || ""); } catch { /* not remembered */ } };
  return [id, set];
}
function useRecentStickouts() {
  const [list, setList] = useState(() => { try { return readRecent(localStorage.getItem("maslow.stickouts")); } catch { return []; } });
  const add = (mm) => setList((prev) => {
    const next = addRecent(prev, mm);
    try { localStorage.setItem("maslow.stickouts", JSON.stringify(next)); } catch { /* not remembered */ }
    return next;
  });
  return [list, add];
}

// The job queue from Abundance (flow/jobqueue.js), remembered in this browser like the file chosen from it: each
// browser follows its own queue. The ref holds the latest, for the message handler and timers registered once.
const QUEUE_KEY = "maslow.jobQueue";
function useJobQueue() {
  const [q, setQ] = useState(() => { try { return readQueue(localStorage.getItem(QUEUE_KEY)); } catch { return null; } });
  const ref = useRef(q);
  const set = (next) => {
    if (next === ref.current) return;
    ref.current = next;
    setQ(next);
    try { next ? localStorage.setItem(QUEUE_KEY, JSON.stringify(next)) : localStorage.removeItem(QUEUE_KEY); } catch { /* not remembered */ }
  };
  return [q, set, ref];
}
// How long after a job ends a report can still say it was stopped or failed, before it counts as finished
const JOB_SETTLE_MS = 3000;

export function App() {
  const d = useDevice();
  const [a, setAnswers] = useState(freshAnswers);
  const [modal, setModal] = useState(null);           // { name: "settings", section }
  const [theme, setTheme] = useState("dark");
  const [tolerance, setTolerance] = useTolerance();
  const [sledMass, setSledMass] = useSledMass();
  const [commandBox, setCommandBox] = useStoredFlag("maslow.commandBox");
  const [look, setLook] = useLook();
  const [units, setUnits] = useUnits();
  const [toolId, setToolId] = useLoadedTool();
  const [recentStickouts, addStickout] = useRecentStickouts();
  const narrow = useNarrow();
  const [layout, setLayout] = useLayout();
  const [notice, setNotice] = useState(null);         // { text, bad }: a file received from Abundance, in the header
  const zAim = useRef(null);                          // { z, at }: where the last Z jog sent machine Z
  const [jogEnd, setJogEnd] = useState(null);         // "top" / "bottom": the last Z jog stopped at an end of travel
  // That shows as a warning of its own (the ztravel screen) until Got it, the next action, or a few seconds pass
  useEffect(() => { if (!jogEnd) return; const t = setTimeout(() => setJogEnd(null), JOG_END_MS); return () => clearTimeout(t); }, [jogEnd]);
  const [queue, setQueue, queueRef] = useJobQueue();

  const setA = (patch) => setAnswers(prev => ({ ...prev, ...patch }));
  const mark = (step) => setAnswers(prev => prev.ran.includes(step) ? prev : { ...prev, ran: [...prev.ran, step] });
  // Reset Z (rehomeZ) clears the work Z offset (the firmware zeroes Z at the seated bit), so the page asks for Set Z again.
  // The other answers (work piece, file) stay. A bit already in the beam homes at once, so the report may never show
  // homing: this page's own Reset Z counts too, from any button. It forgets the Z answers (zLost, screens.js).
  // On the Set Z step, Set Z from the jog pad counts too (on a phone the jog pad is on its own tab), once the report shows it
  const send = (action, payload) => {
    // A Z jog on the Mini stops at the top of travel (the beam: higher pushes the bit out) and Z_TRAVEL below it
    // (fit.js zJog). The top bar says so until the next action. The 4.1's Z has no beam: it jogs as typed.
    // Quick presses go out before the report shows the last jog's end, so the step counts from where the last jog sent Z
    // while one is still moving (or was just sent), not from the reported Z.
    let end = null;
    if (action === "jog" && payload?.dz && d.toolSteps !== false) {
      const now = Date.now(), aim = zAim.current;
      const z = aim && (d.fluid === "Jog" || now - aim.at < 1500) ? aim.z : d.pos.z;
      const r = zJog(payload.dz, z);
      end = r.end && { end: r.end, at: now }; payload = { ...payload, dz: r.dz };   // a new object each time restarts the timer
      if (r.dz) zAim.current = { z: z + r.dz, at: now };
    }
    setJogEnd(end);
    if (action !== "jog") zAim.current = null;   // anything else may move Z (Z 0, Reset Z, a job): count from the report again
    if (action === "jog" && end && !payload.dz && !payload.dx && !payload.dy) return;
    if (action === "rehomeZ" && !d.notYet?.rehomeZ) setA(zLost);
    // Check the tool (Settings › State) goes back to the tool steps. The Mini reports the bit itself (TS), so when
    // the board already knows (a bit, or none) the page only forgets its Z answer: no bit leads to Load the tool.
    // When it doesn't know, raising Z through the beam (Reset Z) is the check.
    if (action === "toolCheck") {
      setA(zLost);
      if (d.tool === "none" || d.tool === "loaded") return;
      if (d.tool === "needsHoming" && !d.notYet?.rehomeZ) return device.send("rehomeZ");
    }
    if (action === "setZ" && k === "setz") setA({ zTarget: d.pos.z });
    return device.send(action, payload);
  };
  // The legacy UI works like the old page: it never asks the page-only questions (retract checked, tool and Z, work piece
  // secure), so derive() goes from tension straight to Ready to cut once a file is chosen
  const ans = look === "legacy" ? legacyAnswers(a, d) : a;
  // A Z jog stopped at an end of travel shows as its own warning, unless something more urgent is showing
  const k0 = derive(d, ans), k = jogEnd && !SCREENS[k0].alert && k0 !== "cutting" ? "ztravel" : k0;
  const openSettings = (section) => setModal({ name: "settings", section });
  const ctx = { d, a: ans, notice, setNotice, jogEnd: jogEnd?.end, clearJogEnd: () => setJogEnd(null), setA, send, mark, tolerance, setTolerance, sledMass, setSledMass, commandBox, setCommandBox, openSettings, recorder, trace, units, setUnits,
    toolId, setToolId, recentStickouts, addStickout, queue, setQueue, layout, setLayout, resetLayout: () => setLayout(DEFAULT_LAYOUT) };

  useEffect(() => { send("connect"); }, []);
  // Once the board's firmware version is known, check GitHub once per page load for a newer release in the chosen
  // stream (Settings › Device), for the top bar's notice. Never installs; with no internet it says nothing.
  const checked = useRef(false);
  useEffect(() => {
    if (checked.current || !d.connected || !d.fwVersion || d.update?.check) return;
    checked.current = true;
    send("checkUpdates", { stream: savedStream(), quiet: true });
  }, [d.connected, d.fwVersion]);
  // A G-code file from Abundance (device/jobreceiver.js, docs/protocol.md §7): uploaded to the SD card and chosen as
  // the job file, as Upload does. Never run. Refused while a job runs or the machine moves, or before it's connected.
  const live = useRef();
  live.current = { d };
  useEffect(() => {
    const onMessage = (event) => handleMessage(event, {
      ready: () => live.current.d.connected && !live.current.d.closed,
      state: () => ({ job: live.current.d.job, grbl: live.current.d.fluid }),
      upload: async (file) => {
        try {
          return await device.send("receiveFile", { file });
        } catch (err) {
          setNotice({ text: `Could not receive ${file.name}: ${err.detail || err.reason}`, bad: true });
          throw err;
        }
      },
      notify: (name, why) => setNotice({ text: `Could not receive ${name}: ${why.detail}`, bad: true }),
      // A file whose id is the previous one's batch id and -n joins its queue (flow/jobqueue.js): the first file of
      // the batch stays chosen. Anything else is chosen, as before, and may start a new queue.
      received: ({ name }) => {
        const { queue: q, joined } = addFile(queueRef.current, event.data.id, name);
        setQueue(q);
        if (joined) return setNotice({ text: `Received ${q.files.length} files from Abundance: ${summary(q).project}` });
        mark(7); setA({ file: name }); setNotice({ text: `Received ${name} from Abundance` });
      }
    });
    addEventListener("message", onMessage);
    return () => removeEventListener("message", onMessage);
  }, []);
  // A job from the queue that finished (not stopped, faulted or cut off) is done, and the next file is chosen and
  // offered. Never run: the user presses Run. The end counts once JOB_SETTLE_MS pass with no report saying otherwise.
  const ending = useRef(null);   // { file, ok, timer } while a job's end settles
  const jobFile = useRef(null);
  useEffect(() => {
    if (d.job) { jobFile.current = d.job.file; if (ending.current) { clearTimeout(ending.current.timer); ending.current = null; } return; }
    if (jobFile.current) {
      const end = { file: jobFile.current, ok: true };
      jobFile.current = null;
      ending.current = end;
      end.timer = setTimeout(() => {
        if (ending.current !== end) return;
        ending.current = null;
        if (!end.ok) return;
        const q = markDone(queueRef.current, end.file);
        if (q === queueRef.current) return;
        setQueue(q);
        const s = summary(q);
        if (!s) return;
        if (!s.next) return setNotice({ text: `All ${s.total} sheets of ${s.project} are done` });
        setA({ file: s.next });
        setNotice({ text: `Next: sheet ${s.place} of ${s.total} (${s.next}). Press Run when it's ready` });
      }, JOB_SETTLE_MS);
    }
    const e = ending.current;
    if (e && (!d.connected || d.spindle === "recovering" || outcomeOf(d).kind !== "finished")) e.ok = false;
  }, [d]);
  // A file deleted from the SD card leaves the queue (once the card has been listed)
  useEffect(() => { if (d.sd && queueRef.current) setQueue(keepOnCard(queueRef.current, d.files.map(f => f.name))); }, [d.files, d.sd]);
  // The device reads the chosen file (for the preview and Trace boundary) whenever the choice changes
  useEffect(() => { send("chooseFile", { file: a.file }); }, [a.file]);
  // A (re)connection means the device may have changed: setup starts again from what the machine reports
  useEffect(() => { setAnswers(freshAnswers()); }, [d.connectId]);
  // Once the position is confirmed, the device checks for a tool on its own
  useEffect(() => { if (k === "tcheck" && d.tool === "unknown" && !d.pending) send("toolCheck"); }, [k, d.tool, d.pending]);
  // Waiting for the bit to be put back in: the board watches the beam by itself
  // (the legacy UI has no Load the tool step, so there it's whenever the belts are ready and no job runs)
  const waitingForBit = k === "toolload" || (look === "legacy" && d.connected && d.maslow === 7 && !d.job);
  useEffect(() => { if (waitingForBit && (d.tool === "removed" || d.tool === "none") && !d.pending) send("watchForTool"); }, [waitingForBit, d.tool, d.pending]);
  // Set Z (here, or the helper lowering the bit to the work) is done once the report shows the work offset it asked
  // for and the bit there: work Z 0
  useEffect(() => {
    const near = (v) => Math.abs(v - a.zTarget) < 0.005;
    if (a.zTarget != null && !a.zDone && near(d.wco.z) && near(d.pos.z)) { mark(4); mark(5); setA({ zDone: true, zTarget: null }); }
  }, [d.wco.z, d.pos.z, a.zTarget]);
  // Reset Z from another connection, when the report shows it homing (TS 2)
  useEffect(() => { if (d.tool === "checking" && a.zDone) setA(zLost); }, [d.tool]);
  // A bit taken out or put in after Set Z, from any button or connection (screens.js afterToolChange)
  useEffect(() => { const patch = afterToolChange(d.tool, a); if (patch) setA(patch); }, [d.tool]);
  // A new retract, from whichever button, needs a new check by eye
  useEffect(() => { if (d.maslow === 1) setA({ retractChecked: false }); }, [d.maslow]);
  // Tension is back on after releasing it to secure the work piece
  useEffect(() => { if (d.maslow === 7 && a.securing) setA({ securing: false }); }, [d.maslow]);
  // A job starting means any earlier stop or fault has been dealt with, so the next one shows again
  useEffect(() => { if (d.job) setA({ stoppedSeen: false, faultSeen: false }); }, [!!d.job]);

  // Stop is in the top bar, which pop-ups don't cover, so they don't carry their own
  const mprops = { ctx, compact: narrow, stacked: narrow && look !== "legacy", stop: false };
  const overlay = modal?.name === "settings"
    ? <Settings key={modal.section} k={k} {...mprops} section={modal.section} theme={theme} setTheme={setTheme} look={look} setLook={setLook} onClose={() => setModal(null)} />
    : null;
  const props = { k, ctx, onSettings: () => openSettings(), overlay, closeOverlay: () => setModal(null) };
  return <UnitsCtx.Provider value={units}><div class={`appshell${narrow ? " narrow" : ""}`} data-panels={theme}>
    {look === "legacy" ? <Legacy {...props} narrow={narrow} onNewUI={() => setLook("new")} /> : narrow ? <Phone {...props} /> : <Desktop {...props} />}
    {device.isSimulated && <SimPanel d={d} device={device} />}
  </div></UnitsCtx.Provider>;
}
