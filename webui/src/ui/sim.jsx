import { useEffect, useState } from "preact/hooks";
import { sampleGcode } from "../device/simulator.js";

// The tester stands in for the machine here. Each question is something the real firmware will report once the
// adapter replaces the simulator. It's docked, not modal, so Stop and the rest of the screen stay usable.
// It folds away while there's nothing to answer, and opens again for each new question.
// Abundance hands a file to the page with postMessage (device/jobreceiver.js). This posts the same messages from the
// page itself (localhost is an allowed origin) and logs the replies to the console. Sheets of a Cut Layout go as
// Abundance sends them: ids X, X-1, X-2, each after the previous one's ok, stopping at the first failure.
let sent = 0;
async function sendFromAbundance(sheets = 0) {
  const batch = `sim-${++sent}`;
  for (let i = 0; i < Math.max(1, sheets); i++) {
    const id = i ? `${batch}-${i}` : batch, name = sheets ? `Mini_stool-sheet-${i + 1}.gcode` : "abundance-part.nc";
    const reply = new Promise((resolve) => {
      const onReply = (e) => { if (e.data?.type === "maslow:result" && e.data.id === id) { removeEventListener("message", onReply); resolve(e.data); } };
      addEventListener("message", onReply);
    });
    postMessage({ type: "maslow:gcode", id, name, gcode: sampleGcode({ name, w: 240 - 40 * i, h: 160, depth: 6 }) }, location.origin);
    const r = await reply;
    console.info("Abundance got", r);
    if (!r.ok) return;
  }
}

export function SimPanel({ d, device }) {
  const p = d.pending;
  const [manual, setManual] = useState(null);
  useEffect(() => setManual(null), [p]);
  const open = manual ?? !!p;
  const setOpen = setManual;
  return <aside class={`simpanel${open ? "" : " closed"}${p ? " asking" : ""}`} aria-label="Simulated device">
    <button type="button" class="simhead" onClick={() => setOpen(!open)} aria-expanded={open}>
      <span>Simulated device</span>{p && !open && <em>needs an answer</em>}<span aria-hidden="true">{open ? "▾" : "▴"}</span>
    </button>
    {open && <div class="simbody">
      {p ? <>
        <b>{p.title}</b>
        <p>{p.detail}</p>
        <div class="simopts">{p.options.map((o, i) =>
          <button type="button" class={`btn ${o.tone === "bad" ? "stopping" : ""}`} onClick={() => device.answer(i)}>{o.label}</button>)}</div>
      </> : <p class="note">Nothing to answer. The device is idle or waiting for you.</p>}
      <details class="simevents"><summary>Cause an event</summary>
        <div class="simopts">
          {d.connected
            ? <button type="button" class="btn ghost" onClick={() => device.event("disconnect")}>Lose the connection</button>
            : <button type="button" class="btn ghost" onClick={() => device.event("reconnect")}>Reconnect</button>}
          <button type="button" class="btn ghost" onClick={() => device.event("emergencyStop")} disabled={!d.connected}>Press the emergency button</button>
          <button type="button" class="btn ghost" onClick={() => device.event("boardReset")} disabled={!d.connected}>Board resets</button>
          <button type="button" class="btn ghost" onClick={() => sendFromAbundance()}>Send a file from Abundance</button>
          <button type="button" class="btn ghost" onClick={() => sendFromAbundance(3)}>Send 3 sheets from Abundance</button>
          <button type="button" class="btn ghost" onClick={() => device.event("wrongTeeth")} disabled={!d.connected}>Connect with the wrong encoderTeeth</button>
          <button type="button" class="btn ghost" onClick={() => device.event("toggleInternet")}>{d.internet === false ? "Give this computer internet" : "Take this computer off the internet (the hotspot)"}</button>
          <button type="button" class="btn ghost" onClick={() => device.event("toggleVertical")}>{d.frame?.vertical ? "Lay the frame flat" : "Stand the frame vertically"}</button>
        </div>
      </details>
    </div>}
  </aside>;
}
