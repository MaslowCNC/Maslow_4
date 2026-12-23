import { beforeAll, beforeEach, describe, expect, test } from "bun:test";

const g = globalThis as any;

const makeSocket = () => ({
  readyState: 1, // WebSocket.OPEN
  sent: [] as string[],
  send(text: string) {
    this.sent.push(text);
  },
});

/** Lines from the machine, routed the way socket.js does. */
const reply = (...lines: string[]) => {
  for (const line of lines) {
    g.wsCommands.handleLine(line);
    g.machine.handleLine(line);
  }
};
const tick = (ms = 0) => new Promise((r) => setTimeout(r, ms));
const lastSent = () => g.ws_source.sent[g.ws_source.sent.length - 1];
const BANNER = "Grbl 3.9 [FluidNC v1.26.0 (wifi) '$' for help]";

let messages: string[];

beforeAll(async () => {
  g.WebSocket = g.WebSocket ?? { OPEN: 1 };
  await import("../wscommands.js");
  await import("../machine.js");
});

beforeEach(() => {
  messages = [];
  g.addMessage = (m: string) => messages.push(m);
  g.ws_source = makeSocket();
  g.wsCommands.reset();
  // A calibrated machine sitting idle.
  reply("<Idle|MPos:0,0,0|FS:0,0|WCO:0,0,0|MS:7>");
  g.ws_source.sent.length = 0;
});

describe("state store", () => {
  test("status reports give state, positions and job progress", () => {
    reply("<Run|MPos:110.5,20,-3|FS:800,0|WCO:10,10,-1|SD:42.50,/sd/part.nc,120>");
    const s = g.machine.state;
    expect(s.grbl).toBe("Run");
    expect(s.mpos).toEqual({ x: 110.5, y: 20, z: -3 });
    expect(s.wpos).toEqual({ x: 100.5, y: 10, z: -2 });
    expect(s.job).toEqual({ pct: 42.5, file: "/sd/part.nc", line: 120 });
    reply("<Hold:0|MPos:110.5,20,-3|FS:0,0>");
    expect(g.machine.state.grbl).toBe("Hold");
    expect(g.machine.state.grblDetail).toBe("0");
    expect(g.machine.state.job).toBe(null);
  });

  test("Maslow state, MINFO and G-code units", () => {
    reply(
      "<Idle|MPos:0,0,0|FS:0,0|MS:4>",
      'MINFO: { "homed": false, "calibrationInProgress": false, "tl": 1800.5, "tr": 1801, "br": 1900, "bl": 1899, "etl": 0, "etr": 0, "ebr": 0, "ebl": 0, "extended": true }',
      "[GC:G0 G54 G17 G20 G90 G94 M5 M9 T0 F0 S0]",
    );
    const s = g.machine.state;
    expect(s.maslow).toBe(4);
    expect(s.belts.tl).toBe(1800.5);
    expect(s.units).toBe("inch");
  });

  test("MS gives the Maslow state from every report", () => {
    reply("<Idle|MPos:0,0,0|FS:0,0|MS:4>");
    expect(g.machine.state.maslow).toBe(4);
    reply("<Home|MPos:0,0,0|FS:0,0|MS:1>");
    expect(g.machine.state.maslow).toBe(1);
  });

  test("belt lengths and errors are kept between the reports that carry them", () => {
    reply("<Jog|MPos:0,0,0|FS:500,0|MS:7|BL:1800.25,1801.5,1900.75,1899|BE:0.012,-0.034,0,0.5>");
    const belts = { tl: 1800.25, tr: 1801.5, bl: 1900.75, br: 1899, etl: 0.012, etr: -0.034, ebl: 0, ebr: 0.5 };
    expect(g.machine.state.belts).toMatchObject(belts);
    reply("<Jog|MPos:1,0,0|FS:500,0|MS:7>", "<Jog|MPos:2,0,0|FS:500,0|MS:7|WCO:0,0,0>");
    expect(g.machine.state.belts).toMatchObject(belts);
    // MINFO merges in homed/extended, but doesn't override lengths the status report gave
    reply('MINFO: { "homed": true, "calibrationInProgress": false, "tl": 0.01, "tr": 1801.5, "br": 1899, "bl": 1900.75, "etl": 0, "etr": 0, "ebr": 0, "ebl": 0, "extended": true }');
    expect(g.machine.state.belts).toMatchObject({ tl: 1800.25, homed: true, extended: true });
  });

  test("MC gives the motor currents", () => {
    reply("<Idle|N:12|MPos:0,0,0|FS:0,0|MS:7|BL:1,2,3,4|BE:0,0,0,0|MC:120,98,0,4095>");
    expect(g.machine.state.motorCurrent).toEqual({ tl: 120, tr: 98, bl: 0, br: 4095 });
  });

  test("a '?' belt length is unknown (null)", () => {
    reply("<Idle|MPos:0,0,0|FS:0,0|MS:0|BL:1814.59,?,1790.66,?|BE:0,0,0,0>");
    expect(g.machine.state.belts).toMatchObject({ tl: 1814.59, tr: null, bl: 1790.66, br: null });
  });

  test("on('state') hears changes and can unsubscribe", () => {
    const seen: string[] = [];
    const off = g.machine.on("state", (s: any) => seen.push(s.grbl));
    reply("<Jog|MPos:0,0,0>");
    off();
    reply("<Idle|MPos:0,0,0>");
    expect(seen).toEqual(["Jog"]);
  });
});

describe("belt operations", () => {
  const idle = (ms: number) => `<Idle|MPos:0,0,0|FS:0,0|MS:${ms}>`;
  const home = (ms: number) => `<Home|MPos:0,0,0|FS:0,0|MS:${ms}>`;

  test("retract: accepted on ok, done when RETRACTED and Idle", async () => {
    reply(idle(4));
    const op = g.machine.retractBelts();
    let accepted = false;
    let done = false;
    op.accepted.then(() => (accepted = true));
    op.then(() => (done = true));
    expect(lastSent()).toBe("$ALL\n");
    reply("[MSG:INFO: Retracting all belts]", "ok");
    await tick();
    expect(accepted).toBe(true);
    expect(lastSent()).toBe("?"); // asks for a fresh report to see the operation start
    reply(home(1));
    await tick();
    reply(home(2));
    await tick();
    expect(done).toBe(false); // still Home
    reply(idle(2));
    await op;
    expect(done).toBe(true);
    expect(g.machine.runningCount()).toBe(0);
  });

  test("already retracted: a stale report doesn't finish it, the start state must show", async () => {
    reply(idle(2));
    const op = g.machine.retractBelts();
    let done = false;
    op.then(() => (done = true));
    reply("ok", idle(2)); // a report from before the command
    await tick();
    expect(done).toBe(false);
    reply(home(1), home(2), idle(2));
    await op;
  });

  test("retract ending in UNKNOWN (a belt wasn't zeroed) fails it", async () => {
    reply(idle(4));
    const op = g.machine.retractBelts();
    reply("ok", home(1));
    await tick();
    reply("[MSG:ERR: Retract stopped: the Bottom Left belt was not zeroed because its encoder failed 9 of 812 reads while the belt was pulled in. Check its encoder cable, then Retract All again]", idle(0));
    await expect(op).rejects.toMatchObject({ reason: "failed", detail: "retract belts failed: now UNKNOWN" });
  });

  test("calibrate stopped by a failing encoder (UNKNOWN) fails it", async () => {
    reply(idle(4));
    const op = g.machine.calibrate();
    reply("ok", home(6));
    await tick();
    reply(idle(0));
    await expect(op).rejects.toMatchObject({ reason: "failed", detail: "calibrate failed: now UNKNOWN" });
  });

  test("a refused request fails after two fresh reports show no change", async () => {
    reply(idle(0));
    const op = g.machine.extendBelts();
    reply("[MSG:INFO: Cannot extend the belts until they have been retracted]", "ok");
    await tick();
    reply(idle(0));
    await tick();
    let settled = false;
    op.catch(() => (settled = true));
    await tick();
    expect(settled).toBe(false); // one report could be stale
    reply(idle(0));
    await expect(op).rejects.toMatchObject({ reason: "failed", detail: "extend belts didn't start: the machine stayed in UNKNOWN" });
    await expect(op.accepted).resolves.toBeUndefined();
  });

  test("done extending: sends $EXTDONE, done when EXTENDEDOUT and Idle, and ends the extend", async () => {
    reply(idle(2));
    const extend = g.machine.extendBelts();
    reply("ok", home(3));
    await tick();
    const op = g.machine.doneExtending();
    let done = false;
    op.then(() => (done = true));
    expect(lastSent()).toBe("$EXTDONE\n");
    reply("ok", home(3)); // a report from before the command
    await tick();
    expect(done).toBe(false);
    reply(idle(4));
    await op;
    await extend;
    expect(g.machine.runningCount()).toBe(0);
  });

  test("done extending refused while every belt is still wound in: says so, and Extend goes on", async () => {
    reply(idle(2));
    const extend = g.machine.extendBelts();
    reply("ok", home(3));
    await tick();
    const op = g.machine.doneExtending();
    reply("[MSG:INFO: Done extending ignored: no belt has been pulled out yet]", "error:3");
    await expect(op).rejects.toMatchObject({ reason: "rejected", code: 3, detail: "done extending: no belt was out yet" });
    expect(g.machine.runningCount()).toBe(1);
    reply(home(3), idle(4));
    await extend;
    expect(g.machine.runningCount()).toBe(0);
  });

  test("done extending refused when not extending", async () => {
    reply(idle(7));
    const op = g.machine.doneExtending();
    reply("error:3");
    await expect(op).rejects.toMatchObject({ reason: "rejected", code: 3, detail: "$EXTDONE: error 3" });
  });

  test("apply tension falling back to EXTENDEDOUT fails it", async () => {
    reply(idle(4));
    const op = g.machine.applyTension();
    reply("ok", home(5));
    await tick();
    reply(idle(4));
    await expect(op).rejects.toMatchObject({ reason: "failed", detail: "apply tension failed: now EXTENDEDOUT" });
  });

  test("apply tension ending in TENSIONED (belts don't fit the anchors) fails it", async () => {
    reply(idle(4));
    const op = g.machine.applyTension();
    reply("ok", home(5));
    await tick();
    reply(idle(10));
    await expect(op).rejects.toMatchObject({ reason: "failed", detail: "apply tension failed: now TENSIONED" });
  });

  test("calibrate succeeds on READY_TO_CUT", async () => {
    reply(idle(4));
    const op = g.machine.calibrate();
    expect(lastSent()).toBe("$CAL\n");
    reply("ok", home(6));
    await tick();
    reply("[MSG:INFO: Calibration complete]", idle(7));
    await expect(op).resolves.toBeUndefined();
  });

  test("a firmware error rejects both promises with the code", async () => {
    const op = g.machine.retractBelts();
    reply("error:152");
    await expect(op).rejects.toMatchObject({ reason: "rejected", code: 152 });
    await expect(op.accepted).rejects.toMatchObject({ reason: "rejected" });
  });
});

describe("motion", () => {
  test("jog sends mm with G21 and is done after the machine is Idle again", async () => {
    const op = g.machine.jog({ x: -10, y: 2.5 }, { feed: 1500 });
    expect(lastSent()).toBe("$J=G91 G21 F1500 X-10 Y2.5\n");
    reply("ok");
    await op.accepted;
    let done = false;
    op.then(() => (done = true));
    reply("<Idle|MPos:0,0,0>"); // stale report from before the jog started
    await tick();
    expect(done).toBe(false);
    reply("<Jog|MPos:-5,1,0>", "<Idle|MPos:-10,2.5,0>");
    await op;
    expect(done).toBe(true);
  });

  test("an XY jog needs known belt lengths; a Z jog doesn't", async () => {
    reply("<Idle|MPos:0,0,0|FS:0,0|MS:4>");
    const xy = g.machine.jog({ x: 5 }, { feed: 1000 });
    await expect(xy).rejects.toMatchObject({ reason: "not-ready" });
    expect(g.ws_source.sent).toEqual([]);
    const z = g.machine.jog({ z: -1 }, { feed: 300 });
    expect(lastSent()).toBe("$J=G91 G21 F300 Z-1\n");
    reply("ok", "<Jog|MPos:0,0,-1>", "<Idle|MPos:0,0,-1>");
    await z;
  });

  test("a rejected jog reports the firmware error", async () => {
    const op = g.machine.jog({ x: 1 }, { feed: 1000 });
    reply("error:8");
    await expect(op).rejects.toMatchObject({ reason: "rejected", code: 8 });
  });

  test("moveTo builds an absolute move", async () => {
    const op = g.machine.moveTo({ x: 0, y: 0 }, { machineCoords: true });
    expect(lastSent()).toBe("G90 G21 G53 G0 X0 Y0\n");
    reply("ok", "<Run|MPos:1,1,0>", "<Idle|MPos:0,0,0>");
    await op;
    const op2 = g.machine.moveTo({ z: 70 }, { feed: 400 });
    expect(lastSent()).toBe("G90 G21 G1 F400 Z70\n");
    reply("ok", "<Run|MPos:0,0,10>", "<Idle|MPos:0,0,70>");
    await op2;
  });

  test("ok and the status reports arriving together still finish the move", async () => {
    const op = g.machine.jog({ x: 1 }, { feed: 1000 });
    reply("ok", "<Jog|MPos:0.5,0,0>", "<Idle|MPos:1,0,0>"); // one frame, before any await
    await op;
  });

  test("tracePath sends one move at a time and finishes at the last point", async () => {
    reply("[GC:G0 G54 G17 G21 G90 G94 M5 M9 T0 F0 S0]");
    const op = g.machine.tracePath([{ x: 10, y: 0 }, { x: 10, y: 20.5 }, { x: 0, y: 0 }]);
    expect(g.ws_source.sent).toEqual(["G90 G21 G0 X10 Y0\n"]);
    reply("ok", "<Run|MPos:5,0,0>");
    await op.accepted;
    expect(lastSent()).toBe("G90 G21 G0 X10 Y20.5\n");
    reply("ok");
    await tick();
    expect(lastSent()).toBe("G90 G21 G0 X0 Y0\n");
    reply("ok", "<Run|MPos:3,3,0>", "<Idle|MPos:0,0,0>");
    await op;
    expect(g.ws_source.sent.length).toBe(3);
  });

  test("tracePath puts inches back after its G21 moves", async () => {
    reply("[GC:G0 G54 G17 G20 G90 G94 M5 M9 T0 F0 S0]");
    const op = g.machine.tracePath([{ x: 1, y: 2 }]);
    reply("ok", "<Run|MPos:0.5,1,0>");
    await tick();
    expect(lastSent()).toBe("G20\n");
    reply("ok", "<Idle|MPos:1,2,0>");
    await op;
  });

  test("stop during tracePath sends none of the remaining moves", async () => {
    const op = g.machine.tracePath([{ x: 10, y: 0 }, { x: 10, y: 10 }, { x: 0, y: 10 }, { x: 0, y: 0 }]);
    reply("ok", "<Run|MPos:5,0,0>");
    await op.accepted;
    const stop = g.machine.stop();
    await expect(op).rejects.toMatchObject({ reason: "reset" });
    reply("", BANNER);
    await tick(60);
    reply("ok", "<Idle|MPos:6,0,0>");
    await stop;
    await tick();
    expect(g.ws_source.sent).toEqual(["G90 G21 G0 X10 Y0\n", "G90 G21 G0 X10 Y10\n", "\x18", "$STOP\n"]);
  });

  test("tracePath needs known belts", async () => {
    reply("<Idle|MPos:0,0,0|MS:0>");
    await expect(g.machine.tracePath([{ x: 1, y: 1 }])).rejects.toMatchObject({ reason: "not-ready" });
    expect(g.ws_source.sent).toEqual([]);
  });

  test("setWorkZero puts the origin at a machine position, in mm", async () => {
    reply("[GC:G0 G54 G17 G21 G90 G94 M5 M9 T0 F0 S0]", "<Idle|MPos:10,20,67.16|FS:0,0|WCO:0,0,62.08>");
    const op = g.machine.setWorkZero({ z: 60 });
    expect(lastSent()).toBe("G21 G10 L20 P0 Z7.16\n");
    reply("ok");
    await op;
    expect(g.ws_source.sent.length).toBe(1);
  });

  test("setWorkZero puts inches back after its G21", async () => {
    reply("[GC:G0 G54 G17 G20 G90 G94 M5 M9 T0 F0 S0]", "<Idle|MPos:0,0,5|FS:0,0>");
    const op = g.machine.setWorkZero({ z: 5 });
    expect(lastSent()).toBe("G21 G10 L20 P0 Z0\n");
    reply("ok");
    await tick();
    expect(lastSent()).toBe("G20\n");
    reply("ok");
    await op;
  });

  test("setWorkZero needs an idle machine", async () => {
    reply("<Jog|MPos:0,0,5|FS:100,0>");
    await expect(g.machine.setWorkZero({ z: 5 })).rejects.toMatchObject({ reason: "not-ready" });
    expect(g.ws_source.sent).toEqual([]);
    expect(() => g.machine.setWorkZero({})).toThrow();
  });

  test("bad arguments throw before anything is sent", () => {
    expect(() => g.machine.jog({}, { feed: 100 })).toThrow();
    expect(() => g.machine.jog({ x: 1 }, {})).toThrow();
    expect(() => g.machine.moveTo({ x: Number.NaN })).toThrow();
    expect(g.ws_source.sent).toEqual([]);
  });
});

describe("stop, pause, resume", () => {
  test("stop ends running operations with reset, sends 0x18, then $STOP", async () => {
    const jog = g.machine.jog({ x: 100 }, { feed: 1000 });
    reply("ok", "<Jog|MPos:5,0,0>");
    await jog.accepted;
    const stop = g.machine.stop();
    await expect(jog).rejects.toMatchObject({ reason: "reset" });
    expect(lastSent()).toBe("\x18");
    reply("", BANNER);
    await tick(60);
    expect(lastSent()).toBe("$STOP\n");
    reply("ok");
    await expect(stop).resolves.toBeUndefined();
    expect(g.machine.runningCount()).toBe(0);
  });

  test("pause only while running; done when the hold completes", async () => {
    await expect(g.machine.pause()).rejects.toMatchObject({ reason: "not-ready" });
    reply("<Run|MPos:0,0,0|SD:10,/sd/a.nc>");
    const op = g.machine.pause();
    expect(lastSent()).toBe("!");
    reply("<Hold:1|MPos:0,0,0>");
    await tick();
    let done = false;
    op.then(() => (done = true));
    await tick();
    expect(done).toBe(false);
    reply("<Hold:0|MPos:0,0,0>");
    await op;
    const r = g.machine.resume();
    expect(lastSent()).toBe("~");
    reply("<Run|MPos:0,0,0>");
    await r;
  });
});

describe("alarms", () => {
  // After an emergency stop the firmware reports Alarm and has already left Ready to Cut
  const alarm = "<Alarm|MPos:0,0,0|FS:0,0|MS:4>";
  const idle = "<Idle|MPos:0,0,0|FS:0,0|MS:4>";

  test("clear alarm sends $X and is done once a report after the ok has left Alarm", async () => {
    reply(alarm);
    const op = g.machine.clearAlarm();
    let done = false;
    op.then(() => (done = true));
    expect(lastSent()).toBe("$X\n");
    reply("ok");
    await op.accepted;
    expect(lastSent()).toBe("?"); // asks for a fresh report
    reply(alarm); // already on its way before the unlock
    await tick();
    expect(done).toBe(false);
    reply("[MSG:Caution: Unlocked]", idle);
    await op;
    expect(g.machine.runningCount()).toBe(0);
  });

  test("clear alarm fails if the machine is still in Alarm two reports after the ok", async () => {
    reply(alarm);
    const op = g.machine.clearAlarm();
    reply("ok");
    await op.accepted;
    reply(alarm, alarm);
    await expect(op).rejects.toMatchObject({
      reason: "failed",
      detail: "The machine is still in alarm. The message log says why",
    });
  });

  test("a refused $X (a config alarm) rejects with its error code", async () => {
    reply(alarm);
    const op = g.machine.clearAlarm();
    reply("error:152");
    await expect(op).rejects.toMatchObject({ reason: "rejected", code: 152 });
    await expect(op.accepted).rejects.toMatchObject({ reason: "rejected" });
  });

  test("a job can't start or resume in Alarm, nor before Apply Tension, and says what to do", async () => {
    reply(alarm);
    await expect(g.machine.runFile("/part.nc")).rejects.toMatchObject({
      reason: "not-ready",
      detail: "Can't run /part.nc: the machine is in alarm. Clear the alarm first",
    });
    await expect(g.machine.resumeFile("/part.nc", 12)).rejects.toMatchObject({
      reason: "not-ready",
      detail: "Can't resume /part.nc: the machine is in alarm. Clear the alarm first",
    });
    reply(idle);
    await expect(g.machine.resumeFile("/part.nc", 12)).rejects.toMatchObject({
      reason: "not-ready",
      detail: "Can't resume /part.nc: the belts need tension. Apply Tension first",
    });
    expect(g.ws_source.sent).toEqual([]);
  });
});

describe("settings and failures", () => {
  test("getSetting returns the value from the reply", async () => {
    const op = g.machine.getSetting("kinematics/MaslowKinematics/fixedZ");
    expect(lastSent()).toBe("$/kinematics/MaslowKinematics/fixedZ\n");
    reply("$/kinematics/MaslowKinematics/fixedZ=false", "ok");
    await expect(op).resolves.toBe("false");
  });

  test("setSetting sends path=value", async () => {
    const op = g.machine.setSetting("Maslow_Park_Z", 2);
    expect(lastSent()).toBe("$/Maslow_Park_Z=2\n");
    reply("ok");
    await op;
  });

  test("setFlashSetting keeps spaces and backslashes, and escapes % for the firmware's decode", async () => {
    const op = g.machine.setFlashSetting("Sta/SSID", "My Home\\Net 5G");
    expect(lastSent()).toBe("$Sta/SSID=My Home\\Net 5G\n");
    reply("ok");
    await op;
    const pw = g.machine.setFlashSetting("Sta/Password", "100% sure pass");
    expect(lastSent()).toBe("$Sta/Password=100%25 sure pass\n");
    reply("ok");
    await pw;
  });

  test("a refused setting says why in plain words", async () => {
    const op = g.machine.setFlashSetting("Hostname", "maslow2");
    reply("error:8");
    await expect(op).rejects.toMatchObject({
      reason: "rejected",
      code: 8,
      detail: expect.stringContaining("can't change settings while the machine is moving"),
    });
    const cfg = g.machine.setSetting("Maslow_Park_Z", 2);
    reply("error:999");
    await expect(cfg).rejects.toMatchObject({ code: 999, detail: "the machine refused it (error 999)" });
  });

  test("a value with a line break is refused without sending", async () => {
    await expect(g.machine.setFlashSetting("AP/SSID", "a\nb")).rejects.toMatchObject({ reason: "not-ready" });
    expect(g.ws_source.sent.length).toBe(0);
  });

  test("not-sent when the socket is closed", async () => {
    g.ws_source.readyState = 3;
    await expect(g.machine.retractBelts()).rejects.toMatchObject({ reason: "not-sent" });
  });

  test("disconnected when the socket reopens before the reply", async () => {
    const op = g.machine.getSetting("Maslow_Park_X");
    g.wsCommands.reset();
    await expect(op).rejects.toMatchObject({ reason: "disconnected" });
  });
});

describe("runFile", () => {
  const run = (line: number) => `<Run|MPos:0,0,0|FS:800,0|MS:7|SD:${line}.00,/part.nc,${line}>`;

  test("accepted on ok; done when the job has gone and the machine is Idle", async () => {
    const op = g.machine.runFile("/part.nc");
    let done = false;
    op.then(() => (done = true));
    expect(lastSent()).toBe("$SD/Run=/part.nc\n");
    reply("ok");
    await op.accepted;
    reply(run(10), "<Hold:0|MPos:0,0,0|MS:7|SD:50.00,/part.nc,50>");
    await tick();
    expect(done).toBe(false); // paused mid-job
    reply(run(90), "<Idle|MPos:0,0,0|FS:0,0|MS:7>");
    await op;
    expect(g.machine.runningCount()).toBe(0);
  });

  test("a file that finishes before any report shows it is done after two fresh reports", async () => {
    const op = g.machine.runFile("/tiny.nc");
    reply("ok");
    await op.accepted;
    reply("<Idle|MPos:0,0,0|MS:7>");
    await tick();
    expect(g.machine.runningCount()).toBe(1);
    reply("<Idle|MPos:0,0,0|MS:7>");
    await op;
  });

  test("a rejected line in the file fails it with that error", async () => {
    const op = g.machine.runFile("/part.nc");
    reply("ok", run(3), "[MSG:ERR: 20 (Unsupported or invalid g-code command) in SD at line 4]");
    await expect(op).rejects.toMatchObject({ reason: "failed", code: 20, detail: "/part.nc line 4: Unsupported or invalid g-code command" });
  });

  test("an alarm fails it, stop() resets it", async () => {
    const a = g.machine.runFile("/part.nc");
    reply("ok", run(3), "<Alarm|MPos:0,0,0|MS:7>");
    await expect(a).rejects.toMatchObject({ reason: "failed" });
    reply("<Idle|MPos:0,0,0|MS:7>");
    const b = g.machine.runFile("/part.nc");
    reply("ok", run(3));
    g.machine.stop().catch(() => {}); // never answered here; a later test's stop() ends it
    await expect(b).rejects.toMatchObject({ reason: "reset" });
  });

  test("needs known belt lengths; a firmware error rejects it", async () => {
    reply("<Idle|MPos:0,0,0|MS:4>");
    await expect(g.machine.runFile("/part.nc")).rejects.toMatchObject({ reason: "not-ready" });
    expect(g.ws_source.sent).toEqual([]);
    reply("<Idle|MPos:0,0,0|MS:7>");
    const op = g.machine.runFile("/missing.nc");
    op.catch(() => {});
    reply("error:60");
    await expect(op.accepted).rejects.toMatchObject({ reason: "rejected", code: 60 });
  });
});

describe("tool state", () => {
  test("TS gives the Mini's tool state, and null without the field", () => {
    expect(g.machine.state.tool).toBe(null);
    reply("<Idle|MPos:0,0,0|MS:7|TS:3>");
    expect(g.machine.state.tool).toBe(g.machine.TOOL.LOADED);
    reply("<Idle|MPos:0,0,0|MS:7|TS:7>");
    expect(g.machine.state.tool).toBe(g.machine.TOOL.FAULT_RECOVERY);
    reply("<Idle|MPos:0,0,0|MS:7>");
    expect(g.machine.state.tool).toBe(null);
  });
});

describe("stopped jobs", () => {
  test("STOPPED gives the stopped job, and goes away with the field", () => {
    reply("<Idle|MPos:0,0,0|MS:7|STOPPED:1234,/jobs/a,b.nc>");
    expect(g.machine.state.stopped).toEqual({ line: 1234, file: "/jobs/a,b.nc" });
    reply("<Idle|MPos:0,0,0|MS:7>");
    expect(g.machine.state.stopped).toBe(null);
  });

  test("resumeFile sends RunFrom and is done like runFile", async () => {
    reply("<Idle|MPos:0,0,0|MS:7|STOPPED:120,/part.nc>");
    const op = g.machine.resumeFile("/part.nc", 115);
    expect(lastSent()).toBe("$SD/RunFrom=115,/part.nc\n");
    reply("<Check|MPos:0,0,0|MS:7|STOPPED:120,/part.nc>", "ok");
    await op.accepted;
    reply("<Run|MPos:0,0,0|MS:7|SD:60.00,/part.nc,116>", "<Idle|MPos:0,0,0|MS:7>");
    await op;
    expect(g.machine.state.stopped).toBe(null);
  });

  test("resumeFile checks its arguments and needs known belts", async () => {
    expect(() => g.machine.resumeFile("/part.nc", 0)).toThrow();
    expect(() => g.machine.resumeFile("/part.nc", 1.5)).toThrow();
    reply("<Idle|MPos:0,0,0|MS:4>");
    await expect(g.machine.resumeFile("/part.nc", 10)).rejects.toMatchObject({ reason: "not-ready" });
    expect(g.ws_source.sent).toEqual([]);
  });

  test("discardStopped sends $SD/Discard", async () => {
    const op = g.machine.discardStopped();
    expect(lastSent()).toBe("$SD/Discard\n");
    reply("ok");
    await op;
  });
});

describe("files", () => {
  // http.js and httpCmdBuilders.js stand-ins: each request waits in `requests` for a reply.
  let requests: { url: string; data?: any; progress?: any; ok: (t: string) => void; fail: (s: number, t: string) => void }[];
  const listing = (status = "Ok", files = [{ name: "part.nc", size: "1234", datetime: "" }, { name: "jobs", size: "-1", datetime: "" }]) =>
    JSON.stringify({ files, path: "/", total: "8 GB", used: "1 GB", occupation: "12", mode: "direct", status });
  let pingPaused: boolean[];

  beforeEach(() => {
    requests = [];
    pingPaused = [];
    g.httpCmd = { fileUpload: "/upload" };
    g.buildHttpFileCmd = (p: any) =>
      `/upload?path=${encodeURIComponent(p.path)}` +
      ["action", "filename", "newname"].filter((k) => p[k]).map((k) => `&${k}=${encodeURIComponent(p[k])}`).join("");
    g.SendGetHttp = (url: string, ok: any, fail: any) => requests.push({ url, ok, fail });
    g.SendFileHttp = (url: string, data: any, progress: any, ok: any, fail: any) => requests.push({ url, data, progress, ok, fail });
    g.BuildFileUploadFormData = (dir: string, files: File[]) => ({ dir, names: files.map((f) => f.name) });
    g.disablePingForUpload = () => pingPaused.push(true);
    g.restorePingAfterUpload = () => pingPaused.push(false);
  });

  test("list parses the listing", async () => {
    const p = g.machine.files.list("/");
    expect(requests[0].url).toBe("/upload?path=%2F");
    requests[0].ok(listing());
    const l = await p;
    expect(l.status).toBe("Ok");
    expect(l.total).toBe("8 GB");
    expect(l.files).toEqual([
      { name: "part.nc", size: 1234, isdir: false, datetime: "" },
      { name: "jobs", size: null, isdir: true, datetime: "" },
    ]);
  });

  test("delete splits the path and pauses ping checks while it runs", async () => {
    const p = g.machine.files.delete("/jobs/old.nc");
    await tick();
    expect(requests[0].url).toBe("/upload?path=%2Fjobs%2F&action=delete&filename=old.nc");
    expect(pingPaused).toEqual([true]);
    requests[0].ok(listing("old.nc deleted"));
    await p;
    expect(pingPaused).toEqual([true, false]);
    g.machine.files.delete("/jobs", { dir: true });
    await tick();
    expect(requests[1].url).toBe("/upload?path=%2F&action=deletedir&filename=jobs");
  });

  test("a refused action rejects with the firmware's status and the listing", async () => {
    const p = g.machine.files.delete("/part.nc");
    await tick();
    requests[0].ok(listing("Cannot delete part.nc No such file"));
    const err = await p.catch((e: any) => e);
    expect(err).toMatchObject({ reason: "failed", detail: "Cannot delete part.nc No such file" });
    expect(err.listing.files.length).toBe(2);
  });

  test("upload sends the files to the directory and reports progress", async () => {
    const onProgress = () => {};
    const file = new File(["G0 X0"], "a.nc");
    const p = g.machine.files.upload("/jobs/", file, { onProgress });
    await tick();
    expect(requests[0]).toMatchObject({ url: "/upload", data: { dir: "/jobs/", names: ["a.nc"] }, progress: onProgress });
    requests[0].ok(listing());
    await p;
    expect(pingPaused).toEqual([true, false]);
  });

  test("HTTP errors, unreadable replies and a busy upload channel", async () => {
    const a = g.machine.files.list("/");
    requests[0].fail(500, "oops");
    await expect(a).rejects.toMatchObject({ reason: "rejected", code: 500 });
    const b = g.machine.files.list("/");
    requests[1].ok("<html>");
    await expect(b).rejects.toMatchObject({ reason: "bad-reply" });
    g.http_communication_locked = true;
    try {
      await expect(g.machine.files.upload("/", [new File([""], "x.nc")])).rejects.toMatchObject({ reason: "busy" });
    } finally {
      delete g.http_communication_locked;
    }
    expect(requests.length).toBe(2);
  });

  test("rename and createDir", async () => {
    g.machine.files.rename("/jobs/a.nc", "b.nc");
    g.machine.files.createDir("/jobs/new");
    expect(requests.map((r) => r.url)).toEqual([
      "/upload?path=%2Fjobs%2F&action=rename&filename=a.nc&newname=b.nc",
      "/upload?path=%2Fjobs%2F&action=createdir&filename=new",
    ]);
  });
});

describe("park, alarm, spindle board", () => {
  test("park reads the park settings, raises Z, then moves XY in machine coordinates", async () => {
    reply("[GC:G0 G54 G17 G21 G90 G94 M5 M9 T0 F0 S0]");
    const op = g.machine.park();
    expect(lastSent()).toBe("$/Maslow_Park_X\n");
    reply("$/Maslow_Park_X=-100.500", "ok");
    await tick();
    expect(lastSent()).toBe("$/Maslow_Park_Y\n");
    reply("$/Maslow_Park_Y=250", "ok");
    await tick();
    expect(lastSent()).toBe("$/Maslow_Park_Z\n");
    reply("$/Maslow_Park_Z=10", "ok");
    await tick();
    expect(lastSent()).toBe("G90 G21 G0 Z10\n");
    reply("ok", "<Run|MPos:0,0,5>");
    await op.accepted;
    await tick();
    expect(lastSent()).toBe("G90 G21 G53 G0 X-100.5 Y250\n");
    let done = false;
    op.then(() => (done = true));
    reply("ok", "<Run|MPos:-50,100,10>");
    await tick();
    expect(done).toBe(false);
    reply("<Idle|MPos:-100.5,250,10>");
    await op;
  });

  test("park uses the defaults for unset values and puts inches back", async () => {
    reply("[GC:G0 G54 G17 G20 G90 G94 M5 M9 T0 F0 S0]");
    const op = g.machine.park();
    reply("$/Maslow_Park_X=", "ok");
    await tick();
    reply("$/Maslow_Park_Y=", "ok");
    await tick();
    reply("$/Maslow_Park_Z=", "ok");
    await tick();
    expect(lastSent()).toBe("G90 G21 G0 Z2\n");
    reply("ok");
    await tick();
    expect(lastSent()).toBe("G90 G21 G53 G0 X0 Y0\n");
    reply("ok");
    await tick();
    expect(lastSent()).toBe("G20\n");
    reply("ok", "<Run|MPos:1,1,2>", "<Idle|MPos:0,0,2>");
    await op;
  });

  test("park needs known belts", async () => {
    reply("<Idle|MPos:0,0,0|MS:4>");
    await expect(g.machine.park()).rejects.toMatchObject({ reason: "not-ready" });
    expect(g.ws_source.sent).toEqual([]);
  });

  test("stop during park's Z move sends no XY move", async () => {
    const op = g.machine.park();
    reply("$/Maslow_Park_X=0", "ok");
    await tick();
    reply("$/Maslow_Park_Y=0", "ok");
    await tick();
    reply("$/Maslow_Park_Z=2", "ok");
    await tick();
    expect(lastSent()).toBe("G90 G21 G0 Z2\n");
    g.machine.stop().catch(() => {}); // only the park matters here
    await expect(op).rejects.toMatchObject({ reason: "reset" });
    reply("ok", "<Idle|MPos:0,0,2>"); // the Z line's answer, if it still comes
    await tick();
    expect(g.ws_source.sent.filter((l: string) => l.includes("G53"))).toEqual([]);
  });

  test("clearAlarm sends $X only in Alarm; done when the machine leaves Alarm", async () => {
    await expect(g.machine.clearAlarm()).rejects.toMatchObject({ reason: "not-ready" });
    expect(g.ws_source.sent).toEqual([]);
    reply("<Alarm|MPos:0,0,0|FS:0,0|MS:7>");
    const op = g.machine.clearAlarm();
    expect(lastSent()).toBe("$X\n");
    let done = false;
    op.then(() => (done = true));
    reply("ok", "<Alarm|MPos:0,0,0|FS:0,0|MS:7>"); // a report from before the $X
    await op.accepted;
    await tick();
    expect(done).toBe(false);
    reply("<Idle|MPos:0,0,0|FS:0,0|MS:7>");
    await op;
  });

  test("spindle board commands are done on ok (no status field for the board yet)", async () => {
    const home = g.machine.homeSpindleZ();
    expect(lastSent()).toBe("$Spindle/Home\n");
    reply("ok");
    await home;
    const remove = g.machine.removeTool();
    expect(lastSent()).toBe("$Spindle/RemoveTool\n");
    reply("error:3");
    await expect(remove).rejects.toMatchObject({ reason: "rejected", code: 3 });
  });
});

describe("spindle and motor test", () => {
  test("the spindle speed comes from the report's FS field", () => {
    reply("<Idle|MPos:0,0,0|FS:0,12000|MS:7>");
    expect(g.machine.state.spindleSpeed).toBe(12000);
    reply("<Idle|MPos:0,0,0|FS:0,0|MS:7>");
    expect(g.machine.state.spindleSpeed).toBe(0);
  });

  test("spindleOn sends M3 at 12000 RPM by default, spindleOff sends M5; done on ok", async () => {
    const on = g.machine.spindleOn();
    expect(lastSent()).toBe("M3 S12000\n");
    reply("ok");
    await on;
    const off = g.machine.spindleOff();
    expect(lastSent()).toBe("M5\n");
    reply("ok");
    await off;
  });

  test("the spindle can't be switched during a job or while moving", async () => {
    reply("<Run|MPos:0,0,0|FS:500,12000|MS:7|SD:10,/sd/a.nc,5>");
    await expect(g.machine.spindleOn()).rejects.toMatchObject({ reason: "not-ready" });
    await expect(g.machine.spindleOff()).rejects.toMatchObject({ reason: "not-ready" });
    reply("<Jog|MPos:0,0,0|FS:500,0|MS:7>");
    await expect(g.machine.spindleOn()).rejects.toMatchObject({ reason: "not-ready" });
    expect(g.ws_source.sent).toEqual([]);
  });

  test("testMotors runs $TEST only with slack belts and reads the results", async () => {
    await expect(g.machine.testMotors()).rejects.toMatchObject({ reason: "not-ready" }); // tensioned (MS:7)
    expect(g.ws_source.sent).toEqual([]);
    reply("<Idle|MPos:0,0,0|FS:0,0|MS:4>");
    const op = g.machine.testMotors();
    expect(lastSent()).toBe("$TEST\n");
    reply(
      "[MSG:INFO: Firmware Version: v1.0]",
      "[MSG:INFO: All tests passed on Top Left]",
      "[MSG:WARN: Encoder not found on Top Right]",
      "[MSG:WARN: Magnet not detected on Bottom Left]",
      "[MSG:INFO: All tests passed on Bottom Right]",
      "ok",
    );
    const r = await op;
    expect(r.passed).toEqual(["Top Left", "Bottom Right"]);
    expect(r.failed).toEqual([
      { arm: "Top Right", problem: "Encoder not found" },
      { arm: "Bottom Left", problem: "Magnet not detected" },
    ]);
  });
});
