// What Stop can do, shared by every look, the device adapter and the simulator. The audit behind these rules
// ("Stop audit" in BACKLOG.md) lists each state, what Stop sends there, and where the machine ends up.

// Stop shows only when pressing it does something: there must be no moment where Stop is on screen and a click
// changes nothing (BACKLOG.md, Stop audit). It acts when something is moving or about to: a job (running or held),
// a jog or move, a belt step, the spindle running, a macro sending lines, or an action this page has just sent
// that the report doesn't show yet. It also shows while the reports have gone quiet but the socket is still
// open, since the machine may be moving and the 0x18 still reaches it. With the socket closed nothing can carry it.
// Not counted: the Mini spindle board's own Z moves (tool check, remove tool, loading a bit). The board runs them
// by itself and nothing from the XY board halts them, so Stop would do nothing there.
const MOVING_GRBL = ["Run", "Jog", "Home", "Hold", "Check", "Door"];
const BELT_STEPS = [1, 3, 5, 6, 8];   // Retracting, Extending, Taking slack, Find Anchors, Releasing tension
export function stopActs(d) {
  if (!d) return false;
  if (!d.connected) return !!d.linkOpen;   // quiet reports: the machine may be moving, and Stop still gets there
  return !!(d.job || d.motion || d.settingZ || MOVING_GRBL.includes(d.fluid) || BELT_STEPS.includes(d.maslow)
    || d.spindle === "on" || d.spindle === "recovering" || d.macros?.running || d.op?.phase === "starting");
}

// What a Stop in this Maslow state leaves the step's result as, so the screen can say "stopped" rather than
// "finished" once the firmware's $STOP has moved on (BACKLOG.md, Stop audit). null: Stop leaves no result.
//   3 Extend: $STOP ends in EXTENDEDOUT with the belt lengths kept (PR #1192's Calibration::stopExtending)
//   6 Find Anchors: $STOP ends in EXTENDEDOUT with the belt lengths kept and the anchors unchanged
// Retract (1) ends in UNKNOWN, Apply Tension (5) in EXTENDEDOUT or UNKNOWN, Release Tension (8) as a finished
// release: their screens already say the right thing.
export function stoppedResult(maslow) {
  if (maslow === 3) return { step: "extend", outcome: "stopped" };
  if (maslow === 6) return { step: "anchors", outcome: "stopped" };
  return null;
}

// Where the firmware's $STOP leaves each Maslow calibration state (Calibration::stopRetracting, stopExtending,
// stopTakingSlack, stopFindingAnchors, stopReleasingTension). The simulator follows it. recovering: Apply Tension
// was recovering belts from UNKNOWN. previous: the state Release Tension started from.
export function stateAfterStop(maslow, { recovering = false, previous = 7 } = {}) {
  switch (maslow) {
    case 1: return 0;                          // Retract: the belt lengths are lost
    case 3: return 4;                          // Extend: lengths kept
    case 5: return recovering ? 0 : 4;         // Apply Tension
    case 6: return 4;                          // Find Anchors: lengths kept, anchors unchanged
    case 8: return [7, 4, 10].includes(previous) ? 4 : 0;   // Release Tension: as a finished release
    default: return maslow;                    // nothing in progress: Stop leaves the state as it is
  }
}
