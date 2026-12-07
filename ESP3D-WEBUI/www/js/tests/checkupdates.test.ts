import { beforeAll, describe, expect, test } from "bun:test";

const g = globalThis as any;
let api: any;

beforeAll(async () => {
  await import("../checkupdatesdlg.js");
  api = g.__checkUpdatesTestApi;
});

const rel = (tag: string, prerelease = false, draft = false) => ({ tag_name: tag, prerelease, draft });

// Newest-first, as GitHub returns them.
const releases = [
  rel("nightly", true),
  rel("v1.28.0-exp.10", true),
  rel("v1.28.0-exp.2", true),
  rel("v1.28.0-exp.1", true),
  rel("v1.27.0"),
  rel("v1.26.0"),
];

describe("parseVersion", () => {
  test("finds the version in firmware and UI version strings", () => {
    expect(api.parseVersion("fluidnc v1.26.0 (claude/zhome-popup-tweaks-71ab5d-8700a9bf9)"))
      .toEqual({ major: 1, minor: 26, patch: 0, pre: [] });
    expect(api.parseVersion("github.com/BarbourSmith/ESP3D-WEBUI@v1.26.0-1336-g8700a9bf9"))
      .toEqual({ major: 1, minor: 26, patch: 0, pre: [] });
    expect(api.parseVersion("fluidnc v1.28.0-exp.1 (branch-abc)").pre).toEqual(["exp", "1"]);
    expect(api.parseVersion("v1.28.0-exp.1-4-gabc1234-dirty").pre).toEqual(["exp", "1"]);
    expect(api.parseVersion("v1.27.0-dirty").pre).toEqual([]);
    expect(api.parseVersion("v1.21")).toEqual({ major: 1, minor: 21, patch: 0, pre: [] });
    expect(api.parseVersion("nightly")).toBeNull();
  });
});

describe("isNewerVersion", () => {
  test("a release is newer than its own pre-releases", () => {
    expect(api.isNewerVersion("v1.28.0-exp.1", "v1.28.0")).toBe(true);
    expect(api.isNewerVersion("v1.28.0", "v1.28.0-exp.1")).toBe(false);
  });

  test("later pre-releases are newer, with -exp.10 after -exp.2", () => {
    expect(api.isNewerVersion("v1.28.0-exp.1", "v1.28.0-exp.2")).toBe(true);
    expect(api.isNewerVersion("v1.28.0-exp.2", "v1.28.0-exp.10")).toBe(true);
    expect(api.isNewerVersion("v1.28.0-exp.2", "v1.28.0-exp.1")).toBe(false);
  });

  test("follows semver exactly (semver.org spec item 11 examples)", () => {
    const order = ["1.0.0-alpha", "1.0.0-alpha.1", "1.0.0-alpha.beta", "1.0.0-beta", "1.0.0-beta.2",
      "1.0.0-beta.11", "1.0.0-rc.1", "1.0.0"];
    for (let i = 0; i + 1 < order.length; i++) {
      expect(api.isNewerVersion(order[i], order[i + 1])).toBe(true);
      expect(api.isNewerVersion(order[i + 1], order[i])).toBe(false);
    }
    // Without the dot, "exp10" is one text identifier and sorts before "exp2".
    expect(api.isNewerVersion("v1.28.0-exp2", "v1.28.0-exp10")).toBe(false);
  });

  test("the same version, or a local build of it, is not an update", () => {
    expect(api.isNewerVersion("fluidnc v1.27.0 (main-abc)", "v1.27.0")).toBe(false);
    expect(api.isNewerVersion("ESP3D-WEBUI@v1.27.0-3-gabc1234", "v1.27.0")).toBe(false);
    expect(api.isNewerVersion("fluidnc v1.26.0 (x)", "v1.27.0")).toBe(true);
    expect(api.isNewerVersion("v1.27.0", "v1.26.0")).toBe(false);
  });
});

describe("selectReleaseForStream", () => {
  test("Release offers only full releases, even to a machine on a pre-release", () => {
    expect(api.selectReleaseForStream(releases, "release").tag_name).toBe("v1.27.0");
  });

  test("Experimental offers the newest pre-release", () => {
    expect(api.selectReleaseForStream(releases, "experimental").tag_name).toBe("v1.28.0-exp.10");
  });

  test("drafts are skipped and Nightly picks the nightly release", () => {
    expect(api.selectReleaseForStream([rel("v9.0.0", false, true), ...releases], "release").tag_name)
      .toBe("v1.27.0");
    expect(api.selectReleaseForStream(releases, "nightly").tag_name).toBe("nightly");
  });
});

describe("what each stream reports as an update", () => {
  const offered = (stream: string, current: string, list = releases) =>
    api.isNewerVersion(current, api.selectReleaseForStream(list, stream).tag_name);

  test("Experimental: -exp.1 is offered -exp.10; the latest pre-release is up to date", () => {
    expect(offered("experimental", "fluidnc v1.28.0-exp.1 (x)")).toBe(true);
    expect(offered("experimental", "fluidnc v1.28.0-exp.10")).toBe(false);
  });

  test("Release: a pre-release is offered the final release once it's out", () => {
    expect(offered("release", "fluidnc v1.28.0-exp.2", [rel("v1.28.0"), ...releases])).toBe(true);
    expect(offered("release", "fluidnc v1.28.0-exp.2")).toBe(false);  // v1.27.0 is older
  });

  test("Release: the latest release is up to date (the old check always said update available)", () => {
    expect(offered("release", "fluidnc v1.27.0 (main-abc)")).toBe(false);
    expect(offered("release", "github.com/BarbourSmith/ESP3D-WEBUI@v1.27.0")).toBe(false);
    expect(offered("release", "fluidnc v1.26.0")).toBe(true);
  });
});

describe("Nightly", () => {
  const sha = "8700a9bf9c0ffee0123456789abcdef012345678";
  const nightly = { ...rel("nightly", true), body: `Automated build.\r\n\r\nCommit: ${sha}\r\nVersion: v1.28.0-exp.2-5-g8700a9bf9` };

  // A stand-in for GitHub's compare API: answers with the given status and records the URL.
  const compareApi = (status: string | null, ok = true) => {
    const calls: string[] = [];
    const fetchFn = async (url: string) => {
      calls.push(url);
      return { ok, json: async () => ({ status }) };
    };
    return { calls, fetchFn };
  };

  test("releaseCommit reads the Commit: line nightly.yml writes", () => {
    expect(api.releaseCommit(nightly)).toBe(sha);
    expect(api.releaseCommit(rel("nightly", true))).toBeNull();
    expect(api.releaseCommit({ body: "no commit here" })).toBeNull();
  });

  test("versionRef finds the commit, or the tag of a build made exactly at one", () => {
    expect(api.versionRef("fluidnc v1.28.0-exp.2 (maslow-main-8700a9bf9)")).toBe("8700a9bf9");
    expect(api.versionRef("fluidnc v1.26.0 (claude/zhome-popup-tweaks-71ab5d-8700a9bf9-dirty)")).toBe("8700a9bf9");
    expect(api.versionRef("github.com/BarbourSmith/ESP3D-WEBUI@v1.28.0-exp.2-5-g8700a9bf9")).toBe("8700a9bf9");
    expect(api.versionRef("github.com/BarbourSmith/ESP3D-WEBUI@v1.28.0-exp.2-5-g8700a9bf9-dirty")).toBe("8700a9bf9");
    expect(api.versionRef("fluidnc v1.28.0")).toBe("v1.28.0");
    expect(api.versionRef("fluidnc v1.28.0-exp.1-dirty")).toBe("v1.28.0-exp.1");
    expect(api.versionRef("")).toBeNull();
  });

  test("the build the nightly was made from is up to date, without asking GitHub", async () => {
    const { calls, fetchFn } = compareApi("ahead");
    expect(await api.isNightlyNewer("fluidnc v1.28.0-exp.2 (maslow-main-8700a9bf9)", nightly, fetchFn)).toBe(false);
    expect(await api.isNightlyNewer("github.com/BarbourSmith/ESP3D-WEBUI@v1.28.0-exp.2-5-g8700a9bf9", nightly, fetchFn)).toBe(false);
    expect(calls).toEqual([]);
  });

  test("a nightly ahead of the running build is offered; one behind is not", async () => {
    const ahead = compareApi("ahead");
    expect(await api.isNightlyNewer("fluidnc v1.28.0-exp.2 (maslow-main-1234567)", nightly, ahead.fetchFn)).toBe(true);
    expect(ahead.calls[0]).toContain(`/compare/1234567...${sha}`);

    expect(await api.isNightlyNewer("fluidnc v1.28.0-exp.2 (maslow-main-1234567)", nightly, compareApi("behind").fetchFn)).toBe(false);
    expect(await api.isNightlyNewer("fluidnc v1.28.0-exp.2 (maslow-main-1234567)", nightly, compareApi("identical").fetchFn)).toBe(false);
    // Another branch's build: the nightly is a different build, so offer it.
    expect(await api.isNightlyNewer("fluidnc v1.28.0-exp.2 (firmwarerewrite-1234567)", nightly, compareApi("diverged").fetchFn)).toBe(true);
  });

  test("a release build is compared by its tag", async () => {
    const behind = compareApi("behind");
    expect(await api.isNightlyNewer("fluidnc v1.29.0", nightly, behind.fetchFn)).toBe(false);
    expect(behind.calls[0]).toContain(`/compare/v1.29.0...${sha}`);
  });

  test("when it can't be told, the nightly is offered", async () => {
    const current = "fluidnc v1.28.0-exp.2 (maslow-main-1234567)";
    expect(await api.isNightlyNewer(current, nightly, compareApi(null, false).fetchFn)).toBe(true);  // 404: commit not on GitHub
    expect(await api.isNightlyNewer(current, nightly, async () => { throw new Error("offline"); })).toBe(true);
    expect(await api.isNightlyNewer(current, rel("nightly", true), compareApi("behind").fetchFn)).toBe(true);  // no Commit: line
    expect(await api.isNightlyNewer("", nightly, compareApi("behind").fetchFn)).toBe(true);
  });

  test("isUpdate compares versions for tagged releases and commits for the nightly", async () => {
    const { calls, fetchFn } = compareApi("ahead");
    expect(await api.isUpdate("fluidnc v1.27.0 (maslow-main-1234567)", rel("v1.28.0"), fetchFn)).toBe(true);
    expect(await api.isUpdate("fluidnc v1.28.0", rel("v1.28.0"), fetchFn)).toBe(false);
    expect(calls).toEqual([]);
    expect(await api.isUpdate("fluidnc v1.28.0-exp.2 (maslow-main-1234567)", nightly, fetchFn)).toBe(true);
    expect(calls.length).toBe(1);
  });

  test("the dialog names the nightly by its dated release name", () => {
    expect(api.releaseLabel({ ...nightly, name: "Nightly 2026-12-02 (8700a9bf9)" })).toBe("Nightly 2026-12-02 (8700a9bf9)");
    expect(api.releaseLabel(nightly)).toBe("nightly (8700a9bf9)");
    expect(api.releaseLabel({ ...rel("v1.28.0"), name: "v1.28.0 - Firmware Release" })).toBe("v1.28.0");
  });

  test("the nightly installs only from its own mirror, never from latest", () => {
    expect(api.mirrorCandidates("nightly", "firmware.bin")).toEqual([
      "https://raw.githubusercontent.com/MaslowCNC/Maslow_4/nightly-web-assets/web-assets/nightly/firmware.bin",
    ]);
    expect(api.mirrorCandidates("v1.28.0-exp.1", "firmware.bin")).toEqual([
      "https://raw.githubusercontent.com/MaslowCNC/Maslow_4/Maslow-Main/web-assets/v1.28.0-exp.1/firmware.bin",
      "https://raw.githubusercontent.com/MaslowCNC/Maslow_4/Maslow-Main/web-assets/latest/firmware.bin",
    ]);
  });

  test("Release and Experimental never pick the nightly, even when it is the newest release", () => {
    const list = [{ ...nightly, prerelease: false }, ...releases];  // even if someone unflags it
    expect(api.selectReleaseForStream(releases, "release").tag_name).not.toBe("nightly");
    expect(api.selectReleaseForStream(releases, "experimental").tag_name).not.toBe("nightly");
    expect(api.selectReleaseForStream(list, "experimental").tag_name).not.toBe("nightly");
  });
});

describe("switching streams", () => {
  const nightly = { ...rel("nightly", true), body: "Commit: 8700a9bf9c0ffee0123456789abcdef012345678" };
  const never = async () => { throw new Error("no API call expected"); };

  test("buildStream tells nightly or local, experimental and release builds apart", () => {
    expect(api.buildStream("fluidnc v1.28.0-pre.1 (maslow-main-071275728)")).toBe("nightly");
    expect(api.buildStream("github.com/BarbourSmith/ESP3D-WEBUI@v1.28.0-pre.1-28-g071275728")).toBe("nightly");
    expect(api.buildStream("fluidnc v1.28.0-pre.1")).toBe("experimental");
    expect(api.buildStream("github.com/BarbourSmith/ESP3D-WEBUI@v1.28.0-exp.2")).toBe("experimental");
    expect(api.buildStream("fluidnc v1.27.0")).toBe("release");
    expect(api.buildStream("fluidnc v1.27.0-dirty")).toBe("release");
    expect(api.buildStream("")).toBeNull();
  });

  test("a release or experimental build switching to Nightly is offered it, without asking GitHub", async () => {
    expect(await api.isUpdate("fluidnc v1.27.0", nightly, never)).toBe(true);
    expect(await api.isUpdate("fluidnc v1.28.0-pre.1", nightly, never)).toBe(true);
    expect(await api.isUpdate("github.com/BarbourSmith/ESP3D-WEBUI@v1.28.0-pre.1", nightly, never)).toBe(true);
  });

  test("a nightly build switching to Release or Experimental is offered it, even if older", async () => {
    expect(await api.isUpdate("fluidnc v1.28.0-pre.1 (maslow-main-071275728)", rel("v1.27.0"), never)).toBe(true);
    expect(await api.isUpdate("fluidnc v1.28.0-pre.1 (maslow-main-071275728)", rel("v1.28.0-pre.1", true), never)).toBe(true);
  });

  test("an experimental build switching to Release is offered the release, even if older", async () => {
    expect(await api.isUpdate("fluidnc v1.28.0-pre.1", rel("v1.27.0"), never)).toBe(true);
    expect(api.isStreamSwitch("fluidnc v1.28.0-pre.1", rel("v1.27.0"))).toBe(true);
  });

  test("within the same stream, only a newer build is offered", async () => {
    expect(await api.isUpdate("fluidnc v1.27.0", rel("v1.27.0"), never)).toBe(false);
    expect(await api.isUpdate("fluidnc v1.28.0-exp.10", rel("v1.28.0-exp.2", true), never)).toBe(false);
    expect(await api.isUpdate("fluidnc v1.28.0-exp.2", rel("v1.28.0-exp.10", true), never)).toBe(true);
    expect(api.isStreamSwitch("fluidnc v1.27.0", rel("v1.27.0"))).toBe(false);
  });
});
