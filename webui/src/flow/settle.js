// A double press answers one step, not two. The next step's buttons come up where the pressed one was as soon as the
// machine reports its new state, about 0.1 s later, so the second press would land on them: on Extend belts it was
// Done extending, which ended Extend with every belt still wound in, and on Use this file it is Trace boundary. So a
// step's buttons do nothing for its first half second. Stop always works.
export const SETTLE_MS = 500;

/** Returns settle(k, buttons): step k's buttons, ignoring presses until SETTLE_MS after k first came up. */
export function createSettle(now = () => performance.now()) {
  let step, since;
  return (k, buttons) => {
    if (k !== step) { step = k; since = now(); }
    const from = since;
    return buttons.map(b => b.style === "stopping" ? b
      : { ...b, onClick: (e) => { if (now() - from >= SETTLE_MS) b.onClick(e); } });
  };
}
