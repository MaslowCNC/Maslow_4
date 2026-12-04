import { beforeAll, describe, expect, test } from "bun:test";

const g = globalThis as any;

beforeAll(async () => {
  await import("../settingrules.js");
});

describe("settingRules", () => {
  test("the two WiFi networks get plain labels", () => {
    expect(g.settingRules.label("AP/SSID")).toBe("Maslow's own network: name");
    expect(g.settingRules.label("Sta/SSID")).toBe("Network to join: name");
    expect(g.settingRules.label("Hostname")).toBe(null);
  });

  test("the hosted network can't have the joined network's name, and the other way round", () => {
    const saved: Record<string, string> = { "AP/SSID": "maslow", "Sta/SSID": "Home WiFi" };
    const current = (name: string) => saved[name];
    expect(g.settingRules.refusal("AP/SSID", "Home WiFi", current)).toContain("Sta/SSID");
    expect(g.settingRules.refusal("AP/SSID", " home wifi ", current)).toContain("Sta/SSID");
    expect(g.settingRules.refusal("Sta/SSID", "maslow", current)).toContain("AP/SSID");
    expect(g.settingRules.refusal("AP/SSID", "maslow-shop", current)).toBe(null);
    expect(g.settingRules.refusal("Sta/SSID", "", current)).toBe(null);
    expect(g.settingRules.refusal("Hostname", "Home WiFi", current)).toBe(null);
  });

  test("settings sharing a prefix are shown together, name and password first", () => {
    // The firmware's order (reverse registration), as [ESP400] lists it.
    const names = [
      "Hostname", "WiFi/Mode", "Sta/Password", "WiFi/FastScan", "Sta/IPMode", "Sta/IP",
      "AP/Country", "AP/SSID", "AP/Password", "AP/IP", "AP/Channel", "Sta/SSID",
      "/kinematics/MaslowKinematics/tlX", "/Maslow_vertical",
    ];
    const shown = g.settingRules.displayOrder(names).map((i: number) => names[i]);
    expect(shown).toEqual([
      "Hostname", "WiFi/Mode", "WiFi/FastScan", "Sta/SSID", "Sta/Password", "Sta/IPMode", "Sta/IP",
      "AP/SSID", "AP/Password", "AP/Country", "AP/IP", "AP/Channel",
      "/kinematics/MaslowKinematics/tlX", "/Maslow_vertical",
    ]);
  });
});

describe("belt PID settings", () => {
  const P = "/Maslow_Belt_PID_P";
  const I = "/Maslow_Belt_PID_I";
  const V = "/Maslow_Belt_PID_V";
  const PRESET = "/Maslow_Belt_PID";

  test("a preset fills in its gains as the firmware reports them", () => {
    expect(g.settingRules.linked(PRESET, "1")).toEqual({ [P]: "300.000", [I]: "300.000", [V]: "20.000" });
    expect(g.settingRules.linked(PRESET, "0")).toEqual({ [P]: "300.000", [I]: "0.000", [V]: "0.000" });
  });

  test("Custom leaves the gains as they are", () => {
    expect(g.settingRules.linked(PRESET, "2")).toEqual({});
  });

  test("typing a gain makes the preset Custom", () => {
    expect(g.settingRules.linked(I, "150")).toEqual({ [PRESET]: "2" });
  });

  test("setting one reads back the other three; other settings have none", () => {
    expect(g.settingRules.related(V)).toEqual([PRESET, P, I]);
    expect(g.settingRules.related("/Maslow_Scale_X")).toEqual([]);
    expect(g.settingRules.linked("/Maslow_Scale_X", "1")).toEqual({});
  });
});
