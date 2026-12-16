import { beforeAll, describe, expect, test } from "bun:test";
import { readFileSync } from "fs";
import { join } from "path";

const g = globalThis as any;

beforeAll(() => {
  // The update stream row from the real preferences dialog.
  const html = readFileSync(join(import.meta.dir, "../../sub/preferencesdlg.html"), "utf8");
  const row = /<select id="preferences_update_stream"[\s\S]*?<div id="preferences_nightly_warning"[^>]*>[\s\S]*?<\/div>/.exec(html);
  document.body.innerHTML = row![0];
  g.language = "en";
  g.id = (name: string) => document.getElementById(name);
  g.displayBlock = (name: string) => { g.id(name).style.display = "block"; };
  g.displayNone = (name: string) => { g.id(name).style.display = "none"; };
  // A plain browser script: evaluate it globally, as the page's <script> tag does.
  (0, eval)(readFileSync(join(import.meta.dir, "../preferencesdlg.js"), "utf8"));
});

describe("update stream warning", () => {
  const show = (stream: string) => {
    g.id("preferences_update_stream").value = stream;
    g.showUpdateStreamWarning();
    return g.id("preferences_nightly_warning").style.display;
  };

  test("shows in red only while Nightly is selected", () => {
    expect(g.id("preferences_nightly_warning").style.display).toBe("none");
    expect(show("nightly")).toBe("block");
    expect(show("experimental")).toBe("none");
    expect(show("release")).toBe("none");
    expect(g.id("preferences_nightly_warning").style.color).toBe("red");
    expect(g.id("preferences_nightly_warning").textContent).toContain("comfortable debugging and recalibrating your machine.");
  });
});
