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
