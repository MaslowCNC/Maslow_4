'use strict';
// Driver for spiral-simulator.js (see its header).
// Which error source costs the spiral (and the balanced grid) the most? Turn them off one at a time, and on one at a time.
const S = require('./spiral-simulator.js');
const machine = process.argv[2] || 'm4';
const seeds = Number(process.argv[3] || 12);
const OFF = { biasKg: 0, driftKg: 0, whiteKg: 0, ssAmp: 0, staticRunKg: 0, frictionErr: 0, eaErr: 0, skewMs: [0, 0, 0, 0] };
const sources = {
  'arm bias (current->tension, per arm)': { biasKg: S.BASE.biasKg },
  'slow drift': { driftKg: S.BASE.driftKg },
  'stick-slip + white (moving) / run noise (static)': { ssAmp: S.BASE.ssAmp, whiteKg: S.BASE.whiteKg, staticRunKg: S.BASE.staticRunKg },
  'friction estimate +-35 %': { frictionErr: S.BASE.frictionErr },
  'EA known to +-20 %': { eaErr: S.BASE.eaErr },
  'encoder read skew 0-3 ms': { skewMs: S.BASE.skewMs },
};
const methods = {
  spiral: (a, b, c, d) => S.runSpiral(a, b, c, d),
  'spiral out+back': (a, b, c, d) => S.runSpiral(a, b, Object.assign({}, c, { outBack: true }), d),
  'grid balanced': (a, b, c, d) => S.runGrid(a, b, c, d, 'balanced'),
};
const med = (a) => { const s = a.slice().sort((x, y) => x - y); return s[Math.floor((s.length - 1) / 2)]; };
function run(ov) {
  const acc = {};
  for (let seed = 1; seed <= seeds; seed++) {
    const r = S.trial(machine, ov, seed, methods);
    for (const [m, v] of Object.entries(r)) (acc[m] = acc[m] || []).push(v.distRms);
  }
  return Object.fromEntries(Object.entries(acc).map(([m, l]) => [m, med(l)]));
}
const fmt = (r) => Object.values(r).map((v) => v.toFixed(3).padEnd(18)).join('');
console.log(`${S.MACHINES[machine].name}: median distortion rms over the work area (mm), ${seeds} seeds`);
console.log(''.padEnd(52) + Object.keys(methods).map((m) => m.padEnd(18)).join(''));
console.log('all sources on'.padEnd(52) + fmt(run({})));
console.log('all sources off'.padEnd(52) + fmt(run(OFF)));
for (const [name, on] of Object.entries(sources)) console.log(('only: ' + name).padEnd(52) + fmt(run(Object.assign({}, OFF, on))));
for (const [name, on] of Object.entries(sources)) {
  const off = Object.fromEntries(Object.keys(on).map((k) => [k, OFF[k]]));
  console.log(('all but: ' + name).padEnd(52) + fmt(run(off)));
}
