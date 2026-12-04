// What Stop can do, shared by every look, the device adapter and the simulator. The audit behind these rules
// ("Stop audit" in BACKLOG.md) lists each state, what Stop sends there, and where the machine ends up.

// Stop shows whenever it can reach the machine: the page has a status report (connected), or the socket is open
// even though reports have gone quiet (linkOpen). A quiet link is exactly when someone reaches for Stop, and the
// 0x18 it sends still acts as soon as the board reads it. With the socket closed nothing can carry it, so Stop
// hides and the screen says so (the "lost" screen).
export const canStop = (d) => !!(d && (d.connected || d.linkOpen));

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

// Steps whose motion Stop can't end: the Mini's spindle board runs these Z moves by itself and the XY board has
// no command to halt them, so they finish at the light beam or the end of travel. Stop still stops the belts and
// the spindle. Keyed by the screen; the text goes on the step so the user isn't left pressing a Stop that
// changes nothing.
export const STOP_CANT = {
  tcheck: "Stop can't halt this Z move: the spindle board finishes it at the light beam.",
  toolfreeing: "Stop can't halt this Z move: the spindle board finishes it once the bit clears the light beam.",
  toolseating: "Stop can't halt this Z move: the spindle board finishes it once the bit is seated.",
  spindle: "Stop ends the job, but not the Z re-home that follows: the spindle board finishes that by itself."
};
