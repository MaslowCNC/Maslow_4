// A step's buttons ignore the second press of a double press on the step before (flow/settle.js). Run with `npm test`.
import { test } from "node:test";
import assert from "node:assert/strict";
import { createSettle, SETTLE_MS } from "./settle.js";

// Two steps whose first buttons sit in the same place, as Extend belts and Done extending do
function page() {
  let t = 1000, k = "toextend";
  const did = [], settle = createSettle(() => t);
  const B = (label, onClick, style = "") => ({ label, onClick, style });
  const steps = {
    toextend: [B("Extend belts", () => { did.push("extend"); k = "extending"; })],
    extending: [B("Done extending", () => did.push("done")), B("Stop extending", () => did.push("stop"), "stopping")]
  };
  const draw = () => settle(k, steps[k]);   // as each render does
  draw();
  t += SETTLE_MS;
  return { did, draw, press: (i = 0) => draw()[i].onClick(), wait: (ms) => { t += ms; draw(); } };
}

test("a double press on Extend belts doesn't press Done extending", () => {
  const p = page();
  p.press(); p.wait(0);
  p.wait(110); p.press();   // the gap on 36vmaslow.local, 2026-12-22
  p.wait(300); p.press();
  assert.deepEqual(p.did, ["extend"]);
});

test("a press half a second later works, however often the page was drawn in between", () => {
  const p = page();
  p.press(); p.wait(0);
  for (let i = 0; i < 10; i++) p.wait(SETTLE_MS / 10);
  p.press(); p.press();
  assert.deepEqual(p.did, ["extend", "done", "done"]);
});

test("Stop works at once", () => {
  const p = page();
  p.press(); p.wait(0); p.press(1);
  assert.deepEqual(p.did, ["extend", "stop"]);
});

test("everything else about a button is kept", () => {
  const b = { label: "Run", onClick() {}, style: "go", disabled: true, title: "Choose a file first" };
  const [s] = createSettle()("ready", [b]);
  assert.deepEqual({ ...s, onClick: null }, { ...b, onClick: null });
});
