// Why a Find anchors ended without new anchors. The report only shows that it went back to EXTENDEDOUT (or, when a
// belt's encoder failed its reads, UNKNOWN). The reason is the [MSG:ERR] line the firmware logs at that moment
// (Calibration.cpp), and a Stop has a line of its own. Every connection gets both, so every page says the same thing.

const FINDING = 6;   // CALIBRATION_IN_PROGRESS
const STOPPED = "[MSG:INFO: Find Anchors stopped: belt lengths kept, anchors not changed]";
const ERROR = /^\[MSG:ERR: (.*)\]$/;
const NEAR_MS = 3000;   // the line and the report it belongs to come this close together, in either order

/** The firmware's error as a sentence without its full stop. The screen already says which step it was, so the step's
 * name goes. */
export function failureText(error) {
  const t = error.replace(/^(Spiral )?Find Anchors stopped: /, "").trim().replace(/\.$/, "");
  return t.charAt(0).toUpperCase() + t.slice(1);
}

/** Follows the log and the belt state (d.maslow), and gives the step's result (d.result) after each */
export function watchFindAnchors(now = Date.now) {
  let error = null;            // the last error line: { text, at }
  let endedAt = -Infinity;     // when Find anchors last ended
  /** The reason for something that failed just now, or null. since: when it began (an older error isn't its reason) */
  const recent = (since = -Infinity) => (error && now() - error.at < NEAR_MS && error.at >= since ? error.text : null);
  return {
    recent,
    line(line, maslow, result) {
      const mine = result?.step === "anchors";
      if (line === STOPPED) return maslow === FINDING || mine ? { step: "anchors", outcome: "stopped" } : result;
      const e = ERROR.exec(line);
      if (!e) return result;
      error = { text: failureText(e[1]), at: now() };
      // The report came first: this is what it was about
      if (mine && result.outcome === "failed" && !result.detail && now() - endedAt < NEAR_MS) return { ...result, detail: error.text };
      return result;
    },
    state(from, to, result) {
      if (from == null || from === to) return result;
      if (from === FINDING) {
        endedAt = now();
        // Stopped from this page (flow/stop.js), or it found the anchors
        if (result?.step === "anchors" || (to !== 4 && to !== 0)) return result;
        return { step: "anchors", outcome: "failed", detail: recent() };
      }
      // Another step has begun, from this page or another
      return result?.step === "anchors" ? null : result;
    }
  };
}

/** What a failed Find anchors' screens lead with: the reason, or "" when there is none to show */
export const anchorsFailure = (d) =>
  (d.result?.step === "anchors" && d.result.outcome === "failed" && d.result.detail) || "";
