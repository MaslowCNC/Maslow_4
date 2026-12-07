// The machine settings Settings › Frame and belts edits, shared by the real-machine adapter and the simulator so
// both keep them in the same state shape. Each is a $/Maslow_… setting, as the current UI reads and writes it
// (ESP3D-WEBUI/www/js/tablet.js, maslow.js), with the range the firmware accepts (MachineConfig.cpp) and the
// default it writes into a new maslow.yaml.
//
// In state they are flat under d.settings: { workW: 0, workH: 0, offX: 0, … }. Work area 0 means automatic: the
// firmware sizes it from the anchors (MaslowKinematics::getWorkArea, 80 % of the frame's width, 60 % of its height).

export const MACHINE_SETTINGS = {
  workW:        { path: "Maslow_Work_Area_X", min: 0, max: 10000, def: 0, unit: "mm" },
  workH:        { path: "Maslow_Work_Area_Y", min: 0, max: 10000, def: 0, unit: "mm" },
  offX:         { path: "Maslow_Work_Area_Center_Offset_X", min: -5000, max: 5000, def: 0, unit: "mm" },
  offY:         { path: "Maslow_Work_Area_Center_Offset_Y", min: -5000, max: 5000, def: 0, unit: "mm" },
  parkX:        { path: "Maslow_Park_X", min: -10000, max: 10000, def: 0, unit: "mm" },
  parkY:        { path: "Maslow_Park_Y", min: -10000, max: 10000, def: 0, unit: "mm" },
  parkZ:        { path: "Maslow_Park_Z", min: -100, max: 100, def: 2, unit: "mm" },
  scaleX:       { path: "Maslow_Scale_X", min: 0.8, max: 1.2, def: 1, unit: "" },
  scaleY:       { path: "Maslow_Scale_Y", min: 0.8, max: 1.2, def: 1, unit: "" },
  retractLimit: { path: "Maslow_Apply_Tension_Belt_Retraction_Limit", min: 0, max: 4250, def: 300, unit: "mm" },
  retractForce: { path: "Maslow_Retract_Current_Threshold", min: 0, max: 3500, def: 1300, unit: "", integer: true }
};

export const defaultSettings = () =>
  Object.fromEntries(Object.entries(MACHINE_SETTINGS).map(([k, v]) => [k, v.def]));

// Why a value can't be saved, or null if it can. show writes a limit for the message (a length in the page's units).
export function settingError(key, value, show = (v) => String(v)) {
  const def = MACHINE_SETTINGS[key];
  if (!def) return "Unknown setting";
  if (typeof value !== "number" || !Number.isFinite(value)) return "Enter a number";
  if (def.integer && !Number.isInteger(value)) return "Enter a whole number";
  if (value < def.min || value > def.max) return `Between ${show(def.min)} and ${show(def.max)}`;
  return null;
}

// The work area the firmware uses: the set size, or for an axis at 0 the automatic one from the frame (null while
// the anchors aren't known)
export function effectiveWorkArea(settings, frame) {
  const fw = frame && Math.min(frame.tr[0] - frame.tl[0], frame.br[0] - frame.bl[0]);
  const fh = frame && Math.min(frame.tl[1] - frame.bl[1], frame.tr[1] - frame.br[1]);
  const w = settings.workW > 0 ? settings.workW : frame ? Math.max(fw * 0.8, 0) : null;
  const h = settings.workH > 0 ? settings.workH : frame ? Math.max(fh * 0.6, 0) : null;
  return { w, h, auto: { w: !(settings.workW > 0), h: !(settings.workH > 0) } };
}

// Belt position control: how the belt motors follow their targets. Four config items the firmware links
// (Maslow_::beltPidChanged): the preset Maslow_Belt_PID (0 Legacy, 1 M4 Recommended, 2 Custom) and its gains
// Maslow_Belt_PID_P/I/V. Setting a preset fills in its gains; setting a gain makes it Custom. Either takes effect at
// once, and the firmware refuses them (error 8) while a job or jog runs. In state: d.beltPid = { preset, p, i, v }.
export const BELT_PID = {
  preset: { path: "Maslow_Belt_PID" },
  p: { path: "Maslow_Belt_PID_P", min: 0, max: 2000 },
  i: { path: "Maslow_Belt_PID_I", min: 0, max: 5000 },
  v: { path: "Maslow_Belt_PID_V", min: 0, max: 100 }
};
export const BELT_PID_CUSTOM = 2;
export const BELT_PID_PRESETS = [
  { id: 0, name: "Legacy", gains: { p: 300, i: 0, v: 0 } },
  { id: 1, name: "M4 Recommended", gains: { p: 300, i: 300, v: 20 } },
  { id: BELT_PID_CUSTOM, name: "Custom", gains: null }
];
export const BELT_PID_PATHS = Object.values(BELT_PID).map((b) => b.path);

// The preset as the firmware reads it back: its number, or (as an enum item does) its name. null if neither.
export function parseBeltPidPreset(text) {
  const t = String(text ?? "").trim().toLowerCase();
  const hit = BELT_PID_PRESETS.find((p) => String(p.id) === t || p.name.toLowerCase() === t);
  return hit ? hit.id : null;
}

// The preset whose gains these are, or Custom
export function beltPidPresetOf({ p, i, v }) {
  return BELT_PID_PRESETS.find((x) => x.gains && x.gains.p === p && x.gains.i === i && x.gains.v === v)?.id ?? BELT_PID_CUSTOM;
}

// Why these belt PID values can't be saved, or null
export function beltPidError({ preset, p, i, v }) {
  if (!BELT_PID_PRESETS.some((x) => x.id === preset)) return "Choose a preset";
  if (preset !== BELT_PID_CUSTOM) return null;
  for (const [k, value] of Object.entries({ p, i, v })) {
    const { min, max } = BELT_PID[k];
    if (typeof value !== "number" || !Number.isFinite(value)) return `${k.toUpperCase()}: enter a number`;
    if (value < min || value > max) return `${k.toUpperCase()}: between ${min} and ${max}`;
  }
  return null;
}

// The config writes that set these values, in order: a preset alone (the firmware fills in its gains), or for Custom
// the gains that differ from what the machine has (each makes the preset Custom). [[path, value]]
export function beltPidWrites(want, have) {
  if (want.preset !== BELT_PID_CUSTOM) return want.preset === have?.preset ? [] : [[BELT_PID.preset.path, want.preset]];
  const gains = ["p", "i", "v"].filter((k) => want[k] !== have?.[k]).map((k) => [BELT_PID[k].path, want[k]]);
  // Custom with the gains it already has: only the preset changes
  return gains.length || have?.preset === BELT_PID_CUSTOM ? gains : [[BELT_PID.preset.path, BELT_PID_CUSTOM]];
}

// What the firmware does to the belt PID when one of its items is set (Maslow_::beltPidChanged), for the simulator
export function beltPidAfter(have, path, value) {
  if (path === BELT_PID.preset.path) {
    const preset = parseBeltPidPreset(value) ?? have.preset;
    return { ...have, preset, ...(BELT_PID_PRESETS.find((x) => x.id === preset)?.gains || {}) };
  }
  const k = ["p", "i", "v"].find((g) => BELT_PID[g].path === path);
  return k ? { ...have, [k]: Number(value), preset: BELT_PID_CUSTOM } : have;
}
