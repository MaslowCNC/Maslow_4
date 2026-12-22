// The screen the UI shows comes from two things (see "Architecture" in ESP3D-WEBUI/REWRITE.md):
// what the device reports, and what the user has answered or confirmed on this page. derive() is that rule.

export const STEPS = ["Retract belts", "Extend belts", "Apply tension", "Find anchors",
  "Check the tool", "Set Z", "Secure the work piece", "Choose a job file"];

// Answers the user gives on this page. They reset whenever the page (re)connects, because the device may have
// changed in the meantime: setup starts again from whatever the machine reports.
export const freshAnswers = () => ({
  retractChecked: false,
  zDone: false, noTool: false, stickout: null, zTarget: null, bitPick: null, secured: false, securing: false,
  file: null, stoppedSeen: false, contLine: null, faultSeen: false, ran: []
});

// The Set Z helper's guess at the geometry: a seated bit's socket face sits this far above the work surface, so the
// tip is (SEAT_TO_WORK − stick-out) above it. Measured on the Mini on 2026-11-25 (ISSUES-LOG.md, issue 25). The sled rides on
// the work, so the spoil board and stock thickness don't change it.
export const SEAT_TO_WORK = 31;
// The work Z 0 the helper sets, in machine Z: the board makes machine Z 0 where the bit seated, so the work
// surface is (SEAT_TO_WORK − stick-out) below that
export const helperZ = (stickout) => +(stickout - SEAT_TO_WORK).toFixed(3);

export const T = { setup: "var(--setup)", ready: "var(--ready)", job: "var(--job)", error: "var(--danger)", wait: "var(--muted)" };

// Mode and subheader for each screen, as in the UI modes table. `step` is the setup step it belongs to.
// nopos: no trustworthy position yet. moving: the device is moving, so jogging is locked.
export const SCREENS = {
  connecting: { mode: "Connecting", tone: T.wait, sub: "", msg: "Waiting for the device to report its state", stale: true },
  lost: { mode: "Error", tone: T.error, sub: "Not responding", alert: true, stale: true, msg: "No reply from the device. Values shown are out of date" },
  // A Z jog stopped at an end of travel (app.jsx): a warning of its own for a few seconds, then back to where the page was.
  // Not an error, so jogging stays on (a jog the other way is the way out).
  ztravel: { mode: "Warning", tone: T.error, sub: "End of Z travel", alert: true, msg: "Z is at the end of its travel" },
  incident: { mode: "Error", tone: T.error, sub: "Needs your attention", alert: true, nopos: true, msg: "Something happened that you need to know about" },
  othertab: { mode: "Error", tone: T.error, sub: "Connected in another tab", alert: true, stale: true, msg: "This machine is now connected in another tab of this browser. Only one tab per browser can be connected" },
  toomany: { mode: "Error", tone: T.error, sub: "Too many connections", alert: true, stale: true, msg: "The machine has 4 connections, and a newer one took this tab's place. Close tabs or devices you aren't using, then reconnect" },
  wifi: { mode: "Connecting", tone: T.wait, sub: "WiFi setup", nopos: true, msg: "Connected through the Maslow hotspot. Choose a network for the machine to join, or keep using the hotspot" },
  unknown: { mode: "Setup", tone: T.setup, sub: "Belt lengths unknown", step: 0, nopos: true, msg: "No saved belt lengths, or a retract was stopped. Start by retracting the belts" },
  recover: { mode: "Setup", tone: T.setup, sub: "Some belt lengths known", step: 2, nopos: true, msg: "Some belt lengths were restored at boot. Apply tension can recover the rest" },
  norecover: { mode: "Setup", tone: T.setup, sub: "Belt lengths can't be recovered", step: 0, nopos: true, alert: true, msg: "Apply tension couldn't recover the belt lengths. Retract all the belts and extend them again" },
  retracting: { mode: "Setup", tone: T.setup, sub: "Retracting belts", step: 0, nopos: true, moving: true, msg: "Winding each belt in until it meets resistance" },
  retracted: { mode: "Setup", tone: T.setup, sub: "Belts retracted", step: 0, nopos: true, msg: "Retract finished. Check each arm by eye before extending" },
  toextend: { mode: "Setup", tone: T.setup, sub: "Belts retracted", step: 1, nopos: true, msg: "All four belts are fully wound in. Press Extend belts when you're ready" },
  extending: { mode: "Setup", tone: T.setup, sub: "Extending belts", step: 1, nopos: true, moving: true, msg: "Pull each belt out and attach it to its anchor. Press Done when all four are attached" },
  extstopped: { mode: "Setup", tone: T.setup, sub: "Extending stopped", step: 1, nopos: true, msg: "Extending was stopped. The belt lengths are still known, so you can extend again or retract" },
  extended: { mode: "Setup", tone: T.setup, sub: "Belts extended", step: 2, nopos: true, msg: "All four belts are attached to their anchors. Apply tension next" },
  restored: { mode: "Setup", tone: T.setup, sub: "Belts extended", step: 2, nopos: true, msg: "Belt lengths restored from the encoders. A reboot always releases tension, so apply it again" },
  tensioning: { mode: "Setup", tone: T.setup, sub: "Applying tension", step: 2, nopos: true, moving: true, msg: "Taking up slack, then checking the position against the anchors" },
  notattached: { mode: "Setup", tone: T.setup, sub: "A belt may not be attached", step: 2, nopos: true, alert: true, msg: "A belt wound in more than 300 mm while applying tension. Check every belt is hooked to its anchor" },
  tensionfail: { mode: "Setup", tone: T.setup, sub: "Couldn't confirm the position", step: 3, nopos: true, alert: true, msg: "The belt lengths don't match the saved anchors, so the anchors may have moved. Find anchors next" },
  anchors: { mode: "Setup", tone: T.setup, sub: "Finding anchor points", step: 3, nopos: true, moving: true, msg: "Measuring the frame. This takes several minutes" },
  anchstopped: { mode: "Setup", tone: T.setup, sub: "Find anchors stopped", step: 3, nopos: true, msg: "Find anchors was stopped. The belt lengths are kept and the anchors weren't changed, so you can run it again" },
  noanchors: { mode: "Error", tone: T.error, sub: "Can't find anchors", step: 3, nopos: true, alert: true, msg: "Find anchors didn't finish. Check each belt is hooked to its anchor, then try again" },
  tcheck: { mode: "Setup", tone: T.setup, sub: "Checking for a tool", step: 4, moving: true, msg: "Position confirmed. Raising the spindle through the light beam to see if a bit is loaded" },
  setz: { mode: "Setup", tone: T.setup, sub: "Set Z", step: 5, msg: "A bit is loaded. Pick it to set Z from its stick-out, set Z manually, or remove the tool" },
  toolfreeing: { mode: "Setup", tone: T.setup, sub: "Removing the tool", name: "Remove the tool", step: 5, moving: true, msg: "Raising the spindle until the bit clears the light beam" },
  toolload: { mode: "Setup", tone: T.setup, sub: "Load the tool", name: "Load the tool", step: 5, msg: "No bit loaded. Put a bit in: the device detects it when it breaks the light beam. Or continue with no tool" },
  toolseating: { mode: "Setup", tone: T.setup, sub: "Loading the tool", name: "Load the tool", step: 5, moving: true, msg: "The bit broke the light beam. The spindle pulls it down until it's seated" },
  secure: { mode: "Setup", tone: T.setup, sub: "Secure the work piece", step: 6, msg: "Make sure the work piece is clamped down" },
  releasing: { mode: "Setup", tone: T.setup, sub: "Tension released", step: 6, nopos: true, msg: "The belts are slack so you can reach the work piece. Apply tension again once it's secure" },
  choosefile: { mode: "Setup", tone: T.setup, sub: "Choose a job file", step: 7, msg: "Tool, Z and work piece are ready. Choose what to cut" },
  ready: { mode: "Ready to cut", tone: T.ready, sub: "", msg: "Set home XY, trace the boundary if you like, then run" },
  tracing: { mode: "Ready to cut", tone: T.ready, sub: "Tracing the boundary", moving: true, msg: "Moving around the edge of the job with Z raised" },
  parking: { mode: "Ready to cut", tone: T.ready, sub: "Parking", moving: true, msg: "Moving to the park position" },
  stopped: { mode: "Ready to cut", tone: T.ready, sub: "Job stopped", msg: "The job stopped. Spindle off, Z left where it was. Progress is saved, so you can continue from there" },
  cutting: { mode: "Job", tone: T.job, sub: "Cutting", msg: "The job is running" },
  success: { mode: "Job", tone: T.job, sub: "Success", moving: true, msg: "The job finished. Parking next" },
  spindle: { mode: "Job", tone: T.job, sub: "Spindle fault: recovering", alert: true, moving: true, msg: "The spindle tripped. Ending the job, lifting Z and re-homing it" },
  error: { mode: "Error", tone: T.error, sub: "Emergency stop", alert: true, msg: "The machine stopped itself. Motion is disabled" },
  recovery: { mode: "Error", tone: T.error, sub: "Recovery failed", alert: true, msg: "Spindle recovery didn't finish. The Z position isn't known" }
};

export function derive(d, a) {
  if (d.closed) return d.closed;   // the firmware closed this socket on purpose: "othertab" or "toomany"
  if (!d.connected) return d.everConnected ? "lost" : "connecting";
  if (d.incident) return "incident";   // acknowledge first, then the flow carries on from the machine's state
  if (d.hotspot) return "wifi";
  if (d.fluid === "Alarm") return "error";
  if (d.spindle === "recoveryFailed") return "recovery";
  if (d.spindle === "recovering") return "spindle";
  if (d.job) return "cutting";
  if (d.motion === "parking") return d.lastJob?.result === "success" ? "success" : "parking";
  if (d.motion === "tracing") return "tracing";
  switch (d.maslow) {
    case 0: return d.noRecover ? "norecover" : d.beltsKnown > 0 ? "recover" : "unknown";   // some belts known: Apply tension recovers the rest
    case 1: return "retracting";
    case 2: return a.retractChecked ? "toextend" : "retracted";
    case 3: return "extending";
    case 5: return "tensioning";
    case 6: return "anchors";
    case 8: return "releasing";
    case 10: return "tensionfail";   // TENSIONED: Apply tension measured belts that don't fit the saved anchors
    case 4: {
      const r = d.result || {};
      if (r.step === "tension" && r.outcome === "nofit") return "tensionfail";
      if (r.step === "tension" && r.outcome === "notattached") return "notattached";
      if (r.step === "anchors" && r.outcome === "failed") return "noanchors";
      if (r.step === "anchors" && r.outcome === "stopped") return "anchstopped";
      if (r.step === "extend" && r.outcome === "stopped") return "extstopped";
      if (r.step === "release" && a.securing) return "releasing";
      if (d.restored) return "restored";
      return "extended";
    }
    case 7: {
      // Set Z counts only while its bit is still in. A bit taken out (Remove tool, from any button or connection) or
      // put in after it leads back to the tool steps, and no bit needs "Continue with no tool" (a.noTool): Ready to
      // cut never shows, and Run never shows, for an empty spindle the user didn't confirm.
      const toolGone = d.tool === "removing" || d.tool === "loading" || (d.tool === "none" && !a.noTool);
      if (!a.zDone || toolGone) {
        if (d.tool === "removing") return "toolfreeing";  // Remove tool, from this step, the jog pad or another connection
        if (d.tool === "loading") return "toolseating";   // a bit put in: found once it's seated
        if (d.tool === "none") return "toolload";
        if (d.tool === "loaded") return "setz";
        return "tcheck";
      }
      if (!a.secured) return "secure";
      if (!a.file) return "choosefile";
      if (d.lastJob?.result === "stopped" && !a.stoppedSeen) return "stopped";
      return "ready";
    }
  }
  return "unknown";
}

// A bit taken out or put in after Set Z (or after Continue with no tool), from any button or connection: that Z
// answer was for the old bit, or for none, so the page forgets it. No bit then asks Load the tool or Continue with
// no tool again; a new bit asks Set Z again. The work piece and file answers stay, so either way leads back to
// Ready to cut. Returns the answers to change, or null.
export const zLost = { zDone: false, noTool: false, zTarget: null, bitPick: null };
export function afterToolChange(tool, a) {
  if (!a.zDone && !a.noTool) return null;
  if (tool === "removing" || tool === "loading" || (tool === "none" && !a.noTool)) return zLost;
  return null;
}

export const isSetup = (k) => SCREENS[k].mode === "Setup";
// The step's name as shown. A screen can rename its step: once the bit is measured, step 7 is about loading it.
export const stepName = (k) => SCREENS[k].name || STEPS[SCREENS[k].step];

// Help shown when the setup bar is expanded, one list per step
export const STEP_HELP = [
  ["Clear the area around the sled and the arms.", "Press Retract belts. Each belt winds in until it feels resistance.", "Check each arm by eye: every belt should be fully wound in.", "If one stopped early, pull out a little slack by hand and retract again. Stopping a retract loses the belt lengths."],
  ["Press Extend belts.", "Pull each belt out by hand toward its anchor.", "Hook the end of each belt onto its anchor.", "When all four are attached, press Done extending. Stop extending keeps the belt lengths, so you can extend again or retract."],
  ["Check that all four belts are attached and nothing is in their way.", "Press Apply tension. The belts wind in to take up the slack, which takes about 30 seconds.", "The device checks its position against the saved anchors.", "If a belt winds in more than 300 mm, check that it's attached. If the position doesn't fit, Find anchors runs next."],
  ["Keep clear of the sled and belts.", "The sled moves around the middle of the frame while the belts are measured. This takes several minutes.", "If it fails, check that each belt is hooked to its anchor, then try again.", "If the sled sits on a board while you calibrate (a spoil board), enter that thickness first, for accuracy. The stock thickness in Settings › Frame and belts counts too: keep it at 0 unless the sled is on the work piece now."],
  ["The device raises the spindle through the light beam to check for a bit.", "If a bit is found, set Z for it next.", "If none is found, load one, or continue with no tool."],
  ["Pick the loaded bit from your tool library: its saved stick-out shows (change it if this bit sticks out differently). Press Set Z (auto): the bit is lowered to the work and Z is set from the stick-out.", "Bit not in the library? Pick Another bit, measure how far it sticks out of the spindle socket (socket face to tip) and type it in.", "Or, before picking a bit, set Z manually: jog the bit down to the work surface, then press Set Z manually. Where the bit is now becomes work Z 0.", "To change the bit, press Remove tool. The spindle rises so the bit can come out. Put the new one in: the device detects it when it breaks the light beam.", "No bit? Continue with no tool."],
  ["Clamp or screw the work piece down so it can't move.", "Belts too tight to reach the clamps? Release tension, secure the work piece, then apply tension again.", "For accuracy, set the stock thickness in Settings › Frame and belts before cutting. A new sheet needs only its thickness, not a new Find anchors."],
  ["Upload a G-code file (.nc), or choose one already on the device.", "Check the preview fits on the work piece."]
];
