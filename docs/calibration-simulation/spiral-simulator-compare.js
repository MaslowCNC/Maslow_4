'use strict';
// Driver for spiral-simulator.js (see its header).
// Does fitting the arms' current -> tension errors close the gap? (and does it help the grid?)
const S = require('./spiral-simulator.js');
const machine = process.argv[2] || 'm4';
const seeds = Number(process.argv[3] || 16);
const sp = (o) => (a, b, c, d) => S.runSpiral(a, b, Object.assign({}, c, o), d);
const gr = (o) => (a, b, c, d) => S.runGrid(a, b, Object.assign({}, c, o), d, 'balanced');
const methods = {
  'grid balanced': gr({}),
  'grid balanced + fit 4 arm errors': gr({ estimateBias: 4 }),
  'spiral': sp({}),
  'spiral + fit 4 arm errors': sp({ estimateBias: 4 }),
  'spiral + fit arm errors and drift': sp({ estimateBias: 8 }),
  'spiral out+back + fit errors, drift': sp({ estimateBias: 8, outBack: true }),
  'spiral 25 mm/s + fit errors, drift': sp({ estimateBias: 8, speed: 25 }),
  'spiral to 60 % + fit errors, drift': sp({ estimateBias: 8, extent: 0.6 }),
};
const q = (a, f) => { const s = a.slice().sort((x, y) => x - y); const i = (s.length - 1) * f, lo = Math.floor(i), hi = Math.ceil(i); return s[lo] + (s[hi] - s[lo]) * (i - lo); };
for (const sc of (process.argv[4] || 'base').split(',')) {
  const ov = sc === 'pessimistic' ? { biasKg: 3, ssAmp: 3, frictionErr: 0.6, staticRunKg: 1.5, driftKg: 0.6 } : {};
  const acc = {};
  const t0 = Date.now();
  for (let seed = 1; seed <= seeds; seed++) {
    const r = S.trial(machine, ov, seed, methods);
    for (const [m, v] of Object.entries(r)) (acc[m] = acc[m] || []).push(v);
  }
  console.log(`\n=== ${S.MACHINES[machine].name} | ${sc} | ${seeds} seeds | ${((Date.now() - t0) / 1000).toFixed(0)} s`);
  console.log('method'.padEnd(40) + 'dist rms med/p90'.padEnd(20) + 'dist max med/p90'.padEnd(20) + 'time min'.padEnd(10) + 'arm error fit vs true (kg, rms)');
  for (const [m, l] of Object.entries(acc)) {
    const f = (k) => l.map((v) => v[k]);
    const biasErr = l[0].extra && l[0].extra.length ? q(l.map((v) => Math.sqrt(v.bias.reduce((s, b, i) => s + (b - v.extra[i]) ** 2, 0) / 4)), 0.5).toFixed(2) + ' (true ' + q(l.map((v) => Math.sqrt(v.bias.reduce((s, b) => s + b * b, 0) / 4)), 0.5).toFixed(2) + ')' : '';
    console.log(m.padEnd(40) + `${q(f('distRms'), 0.5).toFixed(3)} / ${q(f('distRms'), 0.9).toFixed(3)}`.padEnd(20) + `${q(f('distMax'), 0.5).toFixed(2)} / ${q(f('distMax'), 0.9).toFixed(2)}`.padEnd(20) + `${(q(f('timeS'), 0.5) / 60).toFixed(1)}`.padEnd(10) + biasErr);
  }
}
