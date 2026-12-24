import { beforeEach, describe, expect, test } from "bun:test";
import { readFileSync } from "node:fs";
import { createContext, runInContext } from "node:vm";

const source = readFileSync(new URL("../toolpath-displayer.js", import.meta.url), "utf8");

let app: any;
let menu: any;
let handlers: Record<string, Function>;
let moves: any[];

beforeEach(() => {
  handlers = {};
  moves = [];
  const drawing = new Proxy({}, { get: () => () => {} });
  const canvas = {
    width: 0, height: 0, style: {},
    getContext: () => drawing,
    getBoundingClientRect: () => ({ left: 100, top: 50, width: 400, height: 200 }),
    addEventListener: (name: string, handler: Function) => { handlers[name] = handler; },
  };
  menu = { style: {}, textContent: "", onclick: null };
  app = {
    window: { devicePixelRatio: 2, innerWidth: 400 },
    document: {
      getElementById: (id: string) => id === "small-toolpath" ? canvas : { getContext: () => drawing, addEventListener: () => {} },
      createElement: () => menu,
      body: { appendChild: () => {} },
      addEventListener: () => {},
    },
    machine: { moveTo: (target: object, options: object) => { moves.push({ target, options }); return Promise.resolve(); } },
    startMachineAction: (_label: string, start: Function) => start(),
    WCO: [120, -40, 0],
  };
  app = createContext(app);
  runInContext(source, app);
  runInContext("bboxIsSet = true", app);
});

describe("toolpath context menu", () => {
  test.each([2, 3, 4])("moves to the displayed machine point in top-down view %i", (angle) => {
    runInContext(`cameraAngle = ${angle}; scaler = 4; xOffset = 300; yOffset = 180`, app);
    // At 2 device pixels per CSS pixel, this is canvas pixel (500, 300).
    handlers.contextmenu({ clientX: 350, clientY: 200, preventDefault: () => {} });
    expect(menu.textContent).toBe("Move to: Xm50.00, Ym-30.00 mm");
    expect(menu.style.display).toBe("block");
    menu.onclick({ stopPropagation: () => {} });
    expect(moves).toEqual([{ target: { x: 50, y: -30 }, options: { machineCoords: true } }]);
  });

  test("uses the current zoom and pan even for a zero-size job bounding box", () => {
    runInContext(`scaler = 8; xOffset = 460; yOffset = 380;
      jobBboxIsSet = true;
      jobBbox = { min: { x: 0, y: 0, z: 0 }, max: { x: 0, y: 0, z: 0 } };`, app);
    handlers.contextmenu({ clientX: 350, clientY: 200, preventDefault: () => {} });
    expect(menu.textContent).toBe("Move to: Xm5.00, Ym10.00 mm");
    menu.onclick({ stopPropagation: () => {} });
    expect(moves[0].target).toEqual({ x: 5, y: 10 });
  });

  test("does not offer a move in oblique views or without a valid transform", () => {
    runInContext("cameraAngle = 1", app);
    handlers.contextmenu({ clientX: 350, clientY: 200, preventDefault: () => {} });
    expect(menu.style.display).toBeUndefined();
    runInContext("cameraAngle = 2; scaler = 0", app);
    handlers.contextmenu({ clientX: 350, clientY: 200, preventDefault: () => {} });
    expect(menu.style.display).toBeUndefined();
    expect(moves).toEqual([]);
  });
});
