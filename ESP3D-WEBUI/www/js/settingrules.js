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

	return { label, refusal };
})();

globalThis.settingRules = settingRules;
