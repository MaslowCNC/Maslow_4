// Keyframed moves for a group's matrix, for animated line art (not used by the toolpath view, so not in the board
// build today). Tested in keyframes.test.js. A track is a list of keys in time order:
//   { t: seconds, move: [x, y, z], turn: radians, axis: [x, y, z], about: [x, y, z] }
// move and turn are optional (0); the turn is about `axis` through the point `about`. Between keys both ease in
// and out; before the first key and after the last the group holds still.
import { mul, translate, rotate, ident } from "./math.js";

const ease = (u) => u * u * (3 - 2 * u);
const lerp = (a = 0, b = 0, u) => a + (b - a) * u;

export function sample(track, t) {
  if (!track?.length) return ident();
  let i = 0;
  while (i < track.length - 1 && track[i + 1].t <= t) i++;
  const a = track[i], b = track[Math.min(i + 1, track.length - 1)];
  const u = b === a || t <= a.t ? 0 : ease(Math.min(1, (t - a.t) / (b.t - a.t)));
  const mv = [0, 1, 2].map(k => lerp(a.move?.[k], b.move?.[k], u));
  // The axis and the point carry on from earlier keys until a key changes them
  const held = (k, d) => { for (let j = i; j >= 0; j--) if (track[j][k]) return track[j][k]; return b[k] || d; };
  const turn = lerp(a.turn, b.turn, u), axis = held("axis", [0, 0, 1]), p = held("about", [0, 0, 0]);
  const spin = turn ? mul(translate(...p), mul(rotate(axis, turn), translate(-p[0], -p[1], -p[2]))) : ident();
  return mul(translate(...mv), spin);
}
