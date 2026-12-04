import { beforeEach, describe, expect, test } from "bun:test";
import {
  MaslowErrMsgNoKey,
  MaslowErrMsgNoValue,
  MaslowErrMsgNoMatchingKey,
  MaslowErrMsgKeyValueCantUse,
  MaslowErrMsgKeyValueSuffix,
  maslowMsgHandling,
  processMaslowConfigResponse,
  syncBeltPidPreset,
  beltPidPresetChanged
} from "../maslow";

describe('maslowMsgHandling', () => {
  beforeEach(() => {
    // Set up the DOM elements and initial values
    document.body.innerHTML = `
              <input id="retractionForce" value="" />
              <input id="spoilboardThickness" value="" />
              <input id="workThickness" value="" />
              <input id="applyTensionBeltRetractionLimit" value="" />
              <input id="applyTensionAllowLimiting" value="" />
              <input id="machineWidth" value="" />
              <input id="machineHeight" value="" />
          `;
    global.loadedValues = {};
    global.initialGuess = {
      tr: { x: 0, y: 0, z: 0 },
      tl: { x: 0, y: 0, z: 0 },
      br: { x: 0, y: 0, z: 0 },
      bl: { x: 0, y: 0, z: 0 }
    };
  });

  const inputValidation = [
    ["invalidMessage", `${MaslowErrMsgKeyValueCantUse} ${MaslowErrMsgKeyValueSuffix}invalidMessage`],
    ["=value", `${MaslowErrMsgNoKey} ${MaslowErrMsgKeyValueSuffix}=value`],
    ["key=", `${MaslowErrMsgNoValue} ${MaslowErrMsgKeyValueSuffix}key=`],
    ["unknownKey=value", `${MaslowErrMsgNoMatchingKey} ${MaslowErrMsgKeyValueSuffix}unknownKey=value`],
  ];

  test.each(inputValidation)("Input %p results in %p", (inp, expected) => {
    const result = maslowMsgHandling(inp);
    expect(result).toBe(expected);
  });

  const stdActions = [
    ["Retract_Current_Threshold", "1500", "retractionForce"],
    ["spoilboardThickness", "5.5", "spoilboardThickness"],
    ["workThickness", "19.0", "workThickness"],
    ["Apply_Tension_Belt_Retraction_Limit", "300", "applyTensionBeltRetractionLimit"],
    ["Apply_Tension_Allow_Limiting", "true", "applyTensionAllowLimiting"],
  ];

  const noErrorResult = (key, value) => {
    const result = maslowMsgHandling(`${key}=${value}`);
    expect(result).toBe("");
  }

  test.each(stdActions)("Key %p sets value %p into %p", (key, value, outputValueName) => {
    noErrorResult(key, value);
    expect(global.loadedValues[outputValueName]).toBe(value);
  });

  test("processes Maslow config values returned by HTTP queries", () => {
    processMaslowConfigResponse([
      "$/Maslow_Scale_X=1.05",
      "$/Maslow_Scale_Y=0.97",
      "$/Maslow_Work_Area_X=2400",
      "$/Maslow_Work_Area_Y=1200",
      "$/Maslow_Extend_Dist=3100",
      "ok",
    ].join("\n"));

    expect(global.loadedValues).toMatchObject({
      scaleX: "1.05",
      scaleY: "0.97",
      workAreaX: "2400",
      workAreaY: "1200",
      extendDist: "3100",
    });
  });

  const setDim = (key, value, outDim, outValue) => {
    noErrorResult(key, value);
    if (typeof outValue === "undefined") {
      outValue = parseFloat(value);
    }
    if (Array.isArray(outDim)) {
      expect(global.initialGuess[outDim[0]][outDim[1]]).toBe(outValue);
    } else {
      expect(global[outDim]).toBe(outValue);
    }
  };

  const fullDimensionActions = [
    ["trX", "3000", "machineWidth", ["tr", "x"]],
    ["trY", "2000", "machineHeight", ["tr", "y"]],
  ];

  test.each(fullDimensionActions)("Key %p with value %p sets %p and %p.%p as well", (key, value, outputValueName, outDim) => {
    setDim(key, value, outDim, undefined);
    expect(global.loadedValues[outputValueName]).toBe(value);
  });

  const stdDimensionActions = [
    ["trZ", "50", ["tr", "z"]],
    ["tlX", "20", ["tl", "x"]],
    ["tlY", "10", ["tl", "y"]],
    ["tlZ", "40", ["tl", "z"]],
    ["brX", "20", ["br", "x"]],
    ["brY", "15", ["br", "y"], 0],
    ["brZ", "40", ["br", "z"]],
    ["blX", "16", ["bl", "x"], 0],
    ["blY", "17", ["bl", "y"], 0],
    ["blZ", "70", ["bl", "z"]],
  ];

  test.each(stdDimensionActions)("Key %p with value %p sets %p", (key, value, outDim, outValue = undefined) => {
    setDim(key, value, outDim, outValue);
  });

  test("spoilboardThickness updates all elements with that id (duplicate-id fix)", () => {
    // Simulate having duplicate ids as in the real HTML (scale-thickness-popup and configuration-popup)
    document.body.innerHTML = `
      <div id="scale-thickness-popup">
        <input id="spoilboardThickness" value="" />
      </div>
      <div id="configuration-popup">
        <input id="spoilboardThickness" value="" />
      </div>
    `;
    global.loadedValues = {};
    maslowMsgHandling("spoilboardThickness=7.5");
    const allElements = document.querySelectorAll('[id="spoilboardThickness"]');
    expect(allElements.length).toBe(2);
    expect((allElements[0] as HTMLInputElement).value).toBe("7.5");
    expect((allElements[1] as HTMLInputElement).value).toBe("7.5");
    expect(global.loadedValues["spoilboardThickness"]).toBe("7.5");
  });

  test("workThickness updates all elements with that id (duplicate-id fix)", () => {
    // Simulate having duplicate ids as in the real HTML (scale-thickness-popup and configuration-popup)
    document.body.innerHTML = `
      <div id="scale-thickness-popup">
        <input id="workThickness" value="" />
      </div>
      <div id="configuration-popup">
        <input id="workThickness" value="" />
      </div>
    `;
    global.loadedValues = {};
    maslowMsgHandling("workThickness=12.0");
    const allElements = document.querySelectorAll('[id="workThickness"]');
    expect(allElements.length).toBe(2);
    expect((allElements[0] as HTMLInputElement).value).toBe("12.0");
    expect((allElements[1] as HTMLInputElement).value).toBe("12.0");
    expect(global.loadedValues["workThickness"]).toBe("12.0");
  });

  test("MINFO status changes refresh job bounds visibility", () => {
    let refreshCount = 0;
    const previousUpdate = global.updateJobBoundsDisplay;
    global.updateJobBoundsDisplay = () => { refreshCount += 1; };

    try {
      maslowInfoMsgHandling('MINFO: {"state":3}');

      expect(refreshCount).toBe(1);
    } finally {
      global.updateJobBoundsDisplay = previousUpdate;
    }
  });
});

describe("PID Config", () => {
  beforeEach(() => {
    document.body.innerHTML = `
      <select id="beltPidPreset">
        <option value="legacy">Legacy</option>
        <option value="best">Best</option>
        <option value="custom">Custom</option>
      </select>
      <input id="beltPidP" value="" />
      <input id="beltPidI" value="" />
      <input id="beltPidV" value="" />
    `;
    global.loadedValues = {};
  });

  const field = (id: string) => document.getElementById(id) as HTMLInputElement;
  const preset = () => (document.getElementById("beltPidPreset") as HTMLSelectElement).value;
  const load = (p: string, i: string, v: string) => {
    maslowMsgHandling(`Belt_PID_P=${p}`);
    maslowMsgHandling(`Belt_PID_I=${i}`);
    maslowMsgHandling(`Belt_PID_V=${v}`);
  };

  test("loaded gains show as numbers and pick the matching preset", () => {
    load("300.000", "0.000", "0.000");
    expect(field("beltPidP").value).toBe("300");
    expect(global.loadedValues.beltPidI).toBe("0");
    expect(preset()).toBe("legacy");
    expect(field("beltPidP").disabled).toBe(true);

    load("300.000", "300.000", "20.000");
    expect(preset()).toBe("best");
  });

  test("gains that match no preset are custom, and editable", () => {
    load("300.000", "300.000", "10.000");
    expect(preset()).toBe("custom");
    expect(field("beltPidV").disabled).toBe(false);
  });

  test("choosing a preset fills in its gains; custom unlocks them", () => {
    load("300.000", "0.000", "0.000");
    (document.getElementById("beltPidPreset") as HTMLSelectElement).value = "best";
    beltPidPresetChanged();
    expect([field("beltPidP").value, field("beltPidI").value, field("beltPidV").value]).toEqual(["300", "300", "20"]);
    expect(field("beltPidI").disabled).toBe(true);

    (document.getElementById("beltPidPreset") as HTMLSelectElement).value = "custom";
    beltPidPresetChanged();
    expect(field("beltPidI").disabled).toBe(false);
    expect(field("beltPidI").value).toBe("300");

    field("beltPidI").value = "150";
    syncBeltPidPreset();
    expect(preset()).toBe("custom");
  });
});
