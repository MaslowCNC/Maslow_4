// The log lines that say Apply tension couldn't recover the belt lengths (device/machine.js recoveryLine), as the
// firmware prints them (Maslow.cpp restoreBeltFromSaved and beltRecoveryPossible, Calibration.cpp)
import { test } from "node:test";
import assert from "node:assert/strict";
import { recoveryLine } from "./machine.js";

test("a belt that moved since it was saved is named", () => {
  assert.equal(recoveryLine("[MSG:INFO: BL encoder moved -1425 counts since the belt positions were saved; BL belt length is unknown]"), "BL");
  assert.equal(recoveryLine("[MSG:INFO: TR encoder moved 1100 counts since the belt positions were saved; TR belt length is unknown]"), "TR");
});

test("every way recovery gives up asks for a full retract", () => {
  for (const line of [
    "[MSG:ERR: Apply Tension: unexpected encoder position after tension applied, full retract required]",
    "[MSG:ERR: Apply Tension: no saved length for the BR belt, full retract required]",
    "[MSG:ERR: Apply Tension: no belt lengths known, full retract required]"
  ]) assert.equal(recoveryLine(line), true, line);
});

test("other lines are ignored", () => {
  assert.equal(recoveryLine("[MSG:INFO: Apply Tension: all belt lengths recovered]"), null);
  assert.equal(recoveryLine("[MSG:ERR: Apply Tension: something else]"), null);
  assert.equal(recoveryLine("ok"), null);
});
