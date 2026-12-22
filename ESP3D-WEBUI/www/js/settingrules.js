// Rules and labels for settings in the Settings tab, keyed by the firmware setting name (the P
// field of [ESP400]). Kept apart from settings.js so tests can load it without the DOM.

const settingRules = (() => {
	// Plain labels for settings that are easy to mix up. The firmware name stays as the key and is
	// shown next to the label, because other tools use it.
	const LABELS = {
		"AP/SSID": "Maslow's own network: name",
		"AP/Password": "Maslow's own network: password",
		"Sta/SSID": "Network to join: name",
		"Sta/Password": "Network to join: password",
	};

	/** Plain label for a setting, or null to show the firmware name alone. */
	const label = (name) => LABELS[name] ?? null;

	// Belt position control: a preset (enum: 0 Legacy, 1 M4 Recommended, 2 Custom) and its three gains. The
	// firmware links them (Maslow_::beltPidChanged); the page shows the same before anything is sent.
	const BELT_PID = "/Maslow_Belt_PID";
	const BELT_PID_GAINS = ["/Maslow_Belt_PID_P", "/Maslow_Belt_PID_I", "/Maslow_Belt_PID_V"];
	const BELT_PID_PRESETS = { 0: [300, 0, 0], 1: [300, 300, 20] };
	const BELT_PID_CUSTOM = "2";

	/**
	 * Settings that change along with `name` when it is set to `value`, as {name: value}: a belt
	 * PID preset fills in its gains, and a gain typed in makes the preset Custom.
	 */
	const linked = (name, value) => {
		if (name === BELT_PID) {
			const gains = BELT_PID_PRESETS[value];
			return gains ? Object.fromEntries(BELT_PID_GAINS.map((n, k) => [n, gains[k].toFixed(3)])) : {};
		}
		return BELT_PID_GAINS.includes(name) ? { [BELT_PID]: BELT_PID_CUSTOM } : {};
	};

	/** Other settings the firmware may change when `name` is set, to read back afterwards. */
	const related = (name) => {
		const group = [BELT_PID, ...BELT_PID_GAINS];
		return group.includes(name) ? group.filter((n) => n !== name) : [];
	};

	// The network the Maslow hosts and the network it joins must have different names.
	const OTHER_SSID = { "AP/SSID": "Sta/SSID", "Sta/SSID": "AP/SSID" };

	/**
	 * Why `value` can't be saved for setting `name`, or null if it can. currentValue(name) gives
	 * another setting's saved value (undefined if unknown).
	 */
	const refusal = (name, value, currentValue) => {
		const other = OTHER_SSID[name];
		if (other) {
			const mine = String(value).trim();
			const theirs = String(currentValue(other) ?? "").trim();
			if (mine && mine.toLowerCase() === theirs.toLowerCase()) {
				return name === "AP/SSID"
					? `"${mine}" is already the name of the network the Maslow joins (Sta/SSID). Give the Maslow's own network a different name, or you won't be able to tell the two apart.`
					: `"${mine}" is already the name of the Maslow's own network (AP/SSID). The network to join must be a different one.`;
			}
		}
		return null;
	};

	// Within a group, these come first, in this order; the rest keep the firmware's order.
	const FIRST_IN_GROUP = ["SSID", "Password"];

	/**
	 * Order in which to show settings, as indices into `names` (firmware setting names, in the
	 * firmware's order). The firmware lists its settings in reverse registration order, which
	 * scatters a group like Sta/: settings that share a prefix ("Sta/", "AP/") are shown together
	 * where the group first appears, with the name and password first. Config-tree paths
	 * ("/kinematics/...") already come grouped and keep their order.
	 */
	const displayOrder = (names) => {
		const groups = new Map();
		names.forEach((name, index) => {
			const slash = name.indexOf("/");
			const key = slash > 0 ? name.slice(0, slash) : `#${index}`;
			if (!groups.has(key)) {
				groups.set(key, []);
			}
			groups.get(key).push(index);
		});
		const rank = (index) => {
			const at = FIRST_IN_GROUP.indexOf(names[index].slice(names[index].indexOf("/") + 1));
			return at < 0 ? FIRST_IN_GROUP.length : at;
		};
		return [...groups.values()].flatMap((members) => members.sort((a, b) => rank(a) - rank(b) || a - b));
	};

	return { label, refusal, displayOrder, linked, related };
})();

globalThis.settingRules = settingRules;
