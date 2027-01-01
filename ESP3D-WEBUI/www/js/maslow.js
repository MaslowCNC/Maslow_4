// When we can change to proper ESM - uncomment this
// import M from "constants";

/** Maslow Status */
let maslowStatus = { homed: false, extended: false, state: 0 };
const APPLY_TENSION_WARNING_PREFIX = "Maslow Apply Tension deviation warning:";
const APPLY_TENSION_RETRACTION_WARNING_PREFIX = "Maslow Apply Tension retraction warning:";
const Z_HOME_RESET_WARNING_PREFIX = "Maslow Z home reset warning:";
// Apply Tension couldn't confirm the position against the saved anchors; Find Anchors fixes both
const APPLY_TENSION_FAILED_PREFIXES = ["Apply Tension failed:", "Center point deviation over"];
const ZM_INVALID_WARNING_PREFIX = "Maslow Zm invalid warning:";

/** Maslow state constants (mirror firmware Maslow.h defines) */
const MASLOW_STATE_TAKING_SLACK = 5;
const MASLOW_STATE_FINDING_ANCHORS = 6;
const MASLOW_STATE_READY_TO_CUT = 7;
const MASLOW_STATE_TENSIONED = 10;
const FIND_ANCHORS_WAYPOINT_COORDINATE_REGEX = /^\[MSG:INFO:\s*Waypoint\s+\d+\s+coordinates:\s*X=([-+]?\d*\.?\d+(?:[eE][-+]?\d+)?)\s+Y=([-+]?\d*\.?\d+(?:[eE][-+]?\d+)?)\]$/;
let wasFindingAnchors = false;

const err = "error: ";
// When we can change to proper ESM - prefix these const strings and functions with 'export' (minus the quotes of course)
const MaslowErrMsgKeyValueCantUse = `${err}Could not use supplied key-value pair.`;
const MaslowErrMsgNoKey = `${err}No key supplied for value.`;
const MaslowErrMsgNoValue = `${err}No value supplied for key.`;
const MaslowErrMsgNoMatchingKey = `${err}Could not find key for value in reference table.`;
const MaslowErrMsgKeyValueSuffix = "This is probably a programming error\nKey-Value pair supplied was:";

/*
* Updates the dynamic buttons to reflect the current state of the machine
UNKNOWN 0
    -Retract All
    -Apply Tension

RETRACTING 1
    -No buttons

RETRACTED 2
    -Retract All
    -Extend All

EXTENDING 3
    -No Buttons

EXTENDEDOUT 4 //Extended is a reserved word
    -Retract All
    -Apply Tension
    -Calibrate

TAKING_SLACK 5
    -No buttons

CALIBRATION_IN_PROGRESS 6
    -No buttons

READY_TO_CUT 7
    -Retract All
    -Apply Tension
    -Release Tension
    -Park (State-Dependent Button: moves to machine 0,0)

TENSIONED 10 (Apply Tension done, but the belts don't fit the saved anchors)
    -Retract All (State-Dependent Button when a belt's count was found wrong)
    -Apply Tension
    -Calibrate (State-Dependent Button: Find Anchors; grey when a belt's count was found wrong)
    -Release Tension
*/
const updateDynamicButtons = () => {

	const stateLabel = document.getElementById("state-label");
	const mainStateLabel = document.getElementById("main-state-label");
	const mainStateLabelContainer = document.getElementById("main-state-label-container");

	const retractButton = document.getElementById("tablettab_cal_retract");
	const extendButton = document.getElementById("tablettab_cal_extend");
	const tenseButton = document.getElementById("tablettab_cal_tense");
	const relaxButton = document.getElementById("tablettab_cal_relax");
	const calibrateButton = document.getElementById("tablettab_cal_calibrate");

	const greenBackground = "#4aa85c"
	const greyBackground = "#a0a0a0"
	
	// State label background colors
	const redBackground = "#f8d7da"
	const blueBackground = "#cfe2ff"
	const greenStateBackground = "#d1e7dd"
	const yellowBackground = "#fff3cd"

	// #define UNKNOWN 0
	// #define RETRACTING 1
	// #define RETRACTED 2
	// #define EXTENDING 3
	// #define EXTENDEDOUT 4 //Extended is a reserved word
	// #define TAKING_SLACK 5
	// #define CALIBRATION_IN_PROGRESS 6
	// #define READY_TO_CUT 7
	// #define RELEASE_TENSION 8
	// #define TENSIONED 10

	switch (maslowStatus.state) {
		case 0: 
			stateLabel.innerHTML = "State: Unknown";
			if (mainStateLabel) {
				mainStateLabel.innerHTML = "State: Unknown";
				if (mainStateLabelContainer) mainStateLabelContainer.style.backgroundColor = redBackground;
			}

			//Set the retract and extend buttons to have a green background 
			retractButton.style.backgroundColor = greenBackground;
			extendButton.style.backgroundColor = greenBackground;

			tenseButton.style.backgroundColor = greyBackground;
			relaxButton.style.backgroundColor = greenBackground;
			calibrateButton.style.backgroundColor = greyBackground;
			break;
		case 1:
			stateLabel.innerHTML = "State: Retracting";
			if (mainStateLabel) {
				mainStateLabel.innerHTML = "State: Retracting";
				if (mainStateLabelContainer) mainStateLabelContainer.style.backgroundColor = blueBackground;
			}

			retractButton.style.backgroundColor = greyBackground;
			extendButton.style.backgroundColor = greyBackground;
			tenseButton.style.backgroundColor = greyBackground;
			relaxButton.style.backgroundColor = greenBackground;
			calibrateButton.style.backgroundColor = greyBackground;

			break;
		case 2:
			stateLabel.innerHTML = "State: Retracted";
			if (mainStateLabel) {
				mainStateLabel.innerHTML = "State: Retracted";
				if (mainStateLabelContainer) mainStateLabelContainer.style.backgroundColor = greenStateBackground;
			}

			retractButton.style.backgroundColor = greenBackground;
			extendButton.style.backgroundColor = greenBackground;

			tenseButton.style.backgroundColor = greyBackground;
			relaxButton.style.backgroundColor = greenBackground;
			calibrateButton.style.backgroundColor = greyBackground;

			break;
		case 3:
			stateLabel.innerHTML = "State: Extending";
			if (mainStateLabel) {
				mainStateLabel.innerHTML = "State: Extending";
				if (mainStateLabelContainer) mainStateLabelContainer.style.backgroundColor = blueBackground;
			}
			
			retractButton.style.backgroundColor = greyBackground;
			extendButton.style.backgroundColor = greyBackground;
			tenseButton.style.backgroundColor = greyBackground;
			relaxButton.style.backgroundColor = greenBackground;
			calibrateButton.style.backgroundColor = greyBackground;
			break;
		case 4:
			stateLabel.innerHTML = "State: Extended";
			if (mainStateLabel) {
				mainStateLabel.innerHTML = "State: Extended";
				if (mainStateLabelContainer) mainStateLabelContainer.style.backgroundColor = yellowBackground;
			}

			retractButton.style.backgroundColor = greenBackground;
			tenseButton.style.backgroundColor = greenBackground;
			calibrateButton.style.backgroundColor = greenBackground;
			extendButton.style.backgroundColor = greenBackground;
			
			relaxButton.style.backgroundColor = greenBackground;

			break;
		case 5:
			stateLabel.innerHTML = "State: Taking Slack";
			if (mainStateLabel) {
				mainStateLabel.innerHTML = "State: Taking Slack";
				if (mainStateLabelContainer) mainStateLabelContainer.style.backgroundColor = blueBackground;
			}

			retractButton.style.backgroundColor = greyBackground;
			extendButton.style.backgroundColor = greyBackground;
			tenseButton.style.backgroundColor = greyBackground;
			relaxButton.style.backgroundColor = greenBackground;
			calibrateButton.style.backgroundColor = greyBackground;
			break;
		case 6:
			stateLabel.innerHTML = "State: Finding Anchors";
			if (mainStateLabel) {
				mainStateLabel.innerHTML = "State: Finding Anchors";
				if (mainStateLabelContainer) mainStateLabelContainer.style.backgroundColor = blueBackground;
			}

			retractButton.style.backgroundColor = greyBackground;
			extendButton.style.backgroundColor = greyBackground;
			tenseButton.style.backgroundColor = greyBackground;
			relaxButton.style.backgroundColor = greenBackground;
			calibrateButton.style.backgroundColor = greyBackground;
			break;
		case 7:
			stateLabel.innerHTML = "State: Ready to Cut";
			if (mainStateLabel) {
				mainStateLabel.innerHTML = "State: Ready to Cut";
				if (mainStateLabelContainer) mainStateLabelContainer.style.backgroundColor = greenStateBackground;
			}

			retractButton.style.backgroundColor = greenBackground;
			relaxButton.style.backgroundColor = greenBackground;

			extendButton.style.backgroundColor = greyBackground;
			tenseButton.style.backgroundColor = greyBackground;
			calibrateButton.style.backgroundColor = greyBackground;

			// Load park settings so the park button uses configured values
			if (typeof loadParkSettings === 'function') {
				loadParkSettings();
			}

			break;
		case 8:
			stateLabel.innerHTML = "State: Releasing Tension";
			if (mainStateLabel) {
				mainStateLabel.innerHTML = "State: Releasing Tension";
				if (mainStateLabelContainer) mainStateLabelContainer.style.backgroundColor = blueBackground;
			}

			retractButton.style.backgroundColor = greyBackground;
			extendButton.style.backgroundColor = greyBackground;
			tenseButton.style.backgroundColor = greyBackground;
			relaxButton.style.backgroundColor = greenBackground;
			calibrateButton.style.backgroundColor = greyBackground;

			// No buttons are active in this state
			break;
		case MASLOW_STATE_TENSIONED:
			stateLabel.innerHTML = "State: Tensioned";
			if (mainStateLabel) {
				mainStateLabel.innerHTML = "State: Tensioned";
				if (mainStateLabelContainer) mainStateLabelContainer.style.backgroundColor = yellowBackground;
			}

			retractButton.style.backgroundColor = greenBackground;
			tenseButton.style.backgroundColor = greenBackground;
			// With a belt's count found wrong, Find Anchors would fit the anchors to it: retract first
			calibrateButton.style.backgroundColor =
				typeof tensionedStateAction === "function" && tensionedStateAction() === "Retract" ? greyBackground : greenBackground;
			extendButton.style.backgroundColor = greyBackground; // Extend is refused while tensioned
			relaxButton.style.backgroundColor = greenBackground;
			break;
		default:
			stateLabel.innerHTML = "State: Unknown";
			if (mainStateLabel) {
				mainStateLabel.innerHTML = "State: Unknown";
				if (mainStateLabelContainer) mainStateLabelContainer.style.backgroundColor = redBackground;
			}

			retractButton.style.backgroundColor = greenBackground;
			extendButton.style.backgroundColor = greyBackground;
			tenseButton.style.backgroundColor = greyBackground;
			relaxButton.style.backgroundColor = greenBackground;
			calibrateButton.style.backgroundColor = greyBackground;
			break;
	}

	// An alarm outranks the calibration state: the machine won't move until it is cleared, which
	// clicking the status button (showing Alarm) does.
	if (machineAlarmed()) {
		stateLabel.innerHTML = "State: Alarm";
		if (mainStateLabel) {
			mainStateLabel.innerHTML = "State: Alarm";
			if (mainStateLabelContainer) mainStateLabelContainer.style.backgroundColor = redBackground;
		}
	}

	// Update the new Maslow action button when state changes
	if (typeof updateMaslowActionButton === 'function') {
		updateMaslowActionButton();
	}

	// Update run controls so the Start button reflects whether Maslow is ready to cut
	if (typeof setRunControls === 'function') {
		setRunControls();
	}

	// Reset stop button colors when action completes (state update received)
	if (typeof resetStopButtonColors === 'function') {
		resetStopButtonColors();
	}

	// Show or hide status fields based on whether Find Anchors is running
	updateFindAnchorsView();
	if (typeof updateJobBoundsDisplay === 'function') {
		updateJobBoundsDisplay();
	}
}

/**
 * Show or hide status panels based on whether Find Anchors is running.
 * When Find Anchors is active (state 6), hide irrelevant panels
 * and expand the serial messages textarea so users can see progress output.
 */
const updateFindAnchorsView = () => {
	const isFindingAnchors = maslowStatus.state === MASLOW_STATE_FINDING_ANCHORS;

	if (isFindingAnchors !== wasFindingAnchors) {
		if (isFindingAnchors) {
			if (typeof clearFindAnchorsTrace === 'function') {
				clearFindAnchorsTrace();
			}
			if (typeof setGcodeViewerPage === 'function') {
				setGcodeViewerPage(4);
			}
			if (typeof showGCode === 'function') {
				showGCode("");
			}
			if (typeof refreshGcode === 'function') {
				refreshGcode();
			}
		}
		wasFindingAnchors = isFindingAnchors;
	}

	const elementsToHide = [
		document.getElementById('tablettab-machine-buttons'),
		document.getElementById('tablettab-jog-section'),
		document.getElementById('tablettab-job-section'),
	];

	elementsToHide.forEach(el => {
		if (el) el.style.display = isFindingAnchors ? 'none' : '';
	});

	const messagesTextarea = document.getElementById('messages');
	if (messagesTextarea) {
		messagesTextarea.rows = isFindingAnchors ? 35 : 14;
	}
};




/**
 * Record the Maslow calibration state (0-9) from the MS field of each status report (grbl.js)
 * and refresh the buttons that depend on it when it changes. Returns false for an
 * out-of-range value.
 */
let maslowStateShown = false;
const setMaslowState = (state) => {
	if (!Number.isInteger(state) || state < 0 || state > MASLOW_STATE_TENSIONED) {
		console.error("Invalid state received from machine: " + state);
		return false;
	}
	// maslowStatus.state starts at 0 (UNKNOWN), so also redraw on the first report.
	if (maslowStatus.state !== state || !maslowStateShown) {
		const previous = maslowStateShown ? maslowStatus.state : null;
		maslowStatus.state = state;
		maslowStateShown = true;
		updateDynamicButtons();
		if (previous === MASLOW_STATE_TAKING_SLACK && state === MASLOW_STATE_TENSIONED) {
			showWrongBeltCountNotice();
		}
	}
	return true;
};

const BELT_NAMES = { tl: "Top Left", tr: "Top Right", bl: "Bottom Left", br: "Bottom Right" };

/**
 * Apply Tension has just ended in Tensioned. If it found a belt's length count wrong, the status
 * report gives that belt's length as unknown ("?" in BL, read by machine.js before this runs), and
 * the next step is a retract, not Find Anchors. The firmware's log line has the numbers.
 */
const showWrongBeltCountNotice = () => {
	const belts = typeof machine !== "undefined" ? machine.state.belts : null;
	const wrong = belts ? Object.keys(BELT_NAMES).filter((arm) => belts[arm] === null) : [];
	if (wrong.length === 0) {
		return; // the anchors are off: the Find Anchors prompt (showApplyTensionFailedMessage) covers that
	}
	const which =
		wrong.length === 1
			? `The ${BELT_NAMES[wrong[0]]} belt's length doesn't fit with the other three belts, which agree with each other. Its length count is wrong`
			: `The ${wrong.map((arm) => BELT_NAMES[arm]).join(" or the ")} belt's length doesn't fit with the other belts (with the sled where it is, the two look the same). One of their length counts is wrong`;
	showMaslowNoticeModal(
		"wrong-belt-count-modal",
		"A belt's length count is wrong",
		`${which} (a belt can lose count in an emergency stop), not the anchors. ` +
			"Retract All, Extend and Apply Tension to measure the belts again. " +
			"Don't run Find Anchors now: it would fit the anchors to the wrong length."
	);
};

/** True while the status report says Alarm: nothing moves until the alarm is cleared. */
const machineAlarmed = () => typeof machine !== "undefined" && machine.state.grbl === "Alarm";

// The state label shows an alarm over the calibration state, so redraw it when the machine goes
// into or out of Alarm, not only when MS changes. If the same report also changed MS (an emergency
// stop leaves Ready to Cut), setMaslowState() redraws once grbl.js has read it; redrawing here
// first would draw the old state, and Ready to Cut reloads the park settings.
let maslowAlarmShown = false;
if (typeof machine !== "undefined") {
	machine.on("state", (s) => {
		const alarmed = s.grbl === "Alarm";
		if (alarmed !== maslowAlarmShown) {
			maslowAlarmShown = alarmed;
			if (maslowStateShown && s.maslow === maslowStatus.state) {
				updateDynamicButtons();
			}
		}
	});
}

/** Perform maslow specific-ish info message handling */
const maslowInfoMsgHandling = (msg) => {
	if (msg.startsWith('MINFO: ')) {
		try {
			const parsedStatus = JSON.parse(msg.substring(7));

			// Iterate through the keys of the parsed JSON. This is more reliable than assigning it directly which sometimes seems to produce garbage
			for (const key in parsedStatus) {
				if (parsedStatus.hasOwnProperty(key)) {
					// Check if the key exists in maslowStatus
					if (key in maslowStatus) {
						maslowStatus[key] = parsedStatus[key];
					}
				}
			}
			if (typeof updateJobBoundsDisplay === 'function') {
				updateJobBoundsDisplay();
			}
		} catch (error) {
			console.error("Parsing the 'MINFO' message failed, the maslow status has not been changed. This is probably a programmer error.");
		}

		// Reset stop button colors when firmware responds to our command
		if (typeof resetStopButtonColors === 'function') {
			resetStopButtonColors();
		}
		return true;
	}

	if (msg.startsWith("[MSG:INFO: Waypoint ")) {
		const waypointMatch = msg.match(FIND_ANCHORS_WAYPOINT_COORDINATE_REGEX);
		if (waypointMatch) {
			const x = Number(waypointMatch[1]);
			const y = Number(waypointMatch[2]);
			if (Number.isFinite(x) && Number.isFinite(y) && typeof addFindAnchorsTracePoint === 'function') {
				addFindAnchorsTracePoint(x, y);
				if (typeof refreshGcode === 'function') {
					refreshGcode();
				}
			}
		}
	}

	//Catch the calibration complete message and alert the user...this locks up the UI which is bad...should be handled better
	if (msg.startsWith("[MSG:INFO: Calibration complete")) {
		showCalibrationCompleteMessage();
		return true;
	}

	if (msg.startsWith(`[MSG:WARN: ${APPLY_TENSION_WARNING_PREFIX}`)) {
		showApplyTensionWarningMessage(msg);
	}

	if (msg.startsWith(`[MSG:WARN: ${APPLY_TENSION_RETRACTION_WARNING_PREFIX}`)) {
		showApplyTensionRetractionWarningMessage(msg);
	}

	if (APPLY_TENSION_FAILED_PREFIXES.some((prefix) => msg.startsWith(`[MSG:ERR: ${prefix}`))) {
		showApplyTensionFailedMessage(msg);
	}

	if (msg.startsWith(`[MSG:WARN: ${Z_HOME_RESET_WARNING_PREFIX}`)) {
		showZHomeResetWarningMessage(msg);
	} else if (msg.startsWith(`[MSG:WARN: ${ZM_INVALID_WARNING_PREFIX}`)) {
		showZmInvalidWarningMessage(msg);
	}

	return false;
};


const showMaslowNoticeModal = (modalId, titleText, messageText) => {
	let modal = document.getElementById(modalId);
	if (modal) {
		const title = modal.querySelector(".maslow-notice-title");
		const message = modal.querySelector(".maslow-notice-message");
		if (title) title.textContent = titleText;
		if (message) message.textContent = messageText;
		modal.style.display = "flex";
		return;
	}

	modal = document.createElement("div");
	modal.id = modalId;
	modal.style.cssText = `
		position: fixed;
		inset: 0;
		display: flex;
		align-items: center;
		justify-content: center;
		background-color: rgba(0, 0, 0, 0.45);
		z-index: 2000;
		padding: 20px;
	`;

	const dialog = document.createElement("div");
	dialog.style.cssText = `
		background-color: white;
		padding: 20px;
		border: 1px solid black;
		box-shadow: 0 4px 8px rgba(0,0,0,0.1);
		max-width: 520px;
		width: 100%;
	`;

	const heading = document.createElement("h3");
	heading.className = "maslow-notice-title";
	heading.textContent = titleText;
	heading.style.marginTop = "0";

	const messageElement = document.createElement("p");
	messageElement.className = "maslow-notice-message";
	messageElement.textContent = messageText;

	const closeButton = document.createElement("button");
	closeButton.textContent = "Close";
	closeButton.style.cssText = `
		margin-top: 10px;
		padding: 5px 10px;
		cursor: pointer;
	`;
	closeButton.onclick = () => modal.remove();

	dialog.appendChild(heading);
	dialog.appendChild(messageElement);
	dialog.appendChild(closeButton);
	modal.appendChild(dialog);
	document.body.appendChild(modal);
};

/// Show a modal message when calibration is complete
function showCalibrationCompleteMessage() {
	showMaslowNoticeModal(
		"calibration-complete-modal",
		"Calibration complete",
		"Calibration complete. You do not need to do calibration ever again unless your frame changes size. You might want to store a backup of your maslow.yaml file in case you need to restore it later."
	);
}

function showApplyTensionWarningMessage(msg) {
	const warningMatch = msg.match(/^\[MSG:WARN:\s*(.*)\]$/);
	if (!warningMatch) {
		return;
	}

	const warningText = warningMatch[1].trim();
	if (!warningText.startsWith(APPLY_TENSION_WARNING_PREFIX)) {
		return;
	}

	showMaslowNoticeModal(
		"apply-tension-warning-modal",
		"Apply Tension Warning",
		warningText.substring(APPLY_TENSION_WARNING_PREFIX.length).trim()
	);
}

function showApplyTensionRetractionWarningMessage(msg) {
	const warningMatch = msg.match(/^\[MSG:WARN:\s*(.*)\]$/);
	if (!warningMatch) {
		return;
	}

	const warningText = warningMatch[1].trim();
	if (!warningText.startsWith(APPLY_TENSION_RETRACTION_WARNING_PREFIX)) {
		return;
	}

	const modalId = "apply-tension-retraction-warning-modal";
	const existingModal = document.getElementById(modalId);
	if (existingModal) {
		existingModal.remove();
	}

	const modal = document.createElement("div");
	modal.id = modalId;
	modal.style.cssText = `
		position: fixed;
		inset: 0;
		display: flex;
		align-items: center;
		justify-content: center;
		background-color: rgba(0, 0, 0, 0.45);
		z-index: 2000;
		padding: 20px;
	`;

	const dialog = document.createElement("div");
	dialog.style.cssText = `
		background-color: white;
		padding: 20px;
		border: 1px solid black;
		box-shadow: 0 4px 8px rgba(0,0,0,0.1);
		max-width: 520px;
		width: 100%;
	`;

	const heading = document.createElement("h3");
	heading.textContent = "Apply Tension Warning";
	heading.style.marginTop = "0";

	const messageElement = document.createElement("p");
	messageElement.textContent = warningText.substring(APPLY_TENSION_RETRACTION_WARNING_PREFIX.length).trim();

	const actions = document.createElement("div");
	actions.style.cssText = "display: flex; gap: 10px; justify-content: flex-end;";

	const cancelButton = document.createElement("button");
	cancelButton.textContent = "Cancel";
	cancelButton.style.cssText = "padding: 5px 10px; cursor: pointer;";
	cancelButton.onclick = () => modal.remove();

	const continueButton = document.createElement("button");
	continueButton.textContent = "Continue";
	continueButton.style.cssText = "padding: 5px 10px; cursor: pointer;";
	continueButton.onclick = () => {
		runMachineAction("Apply Tension", machine.applyTension);
		modal.remove();
	};

	actions.appendChild(cancelButton);
	actions.appendChild(continueButton);
	dialog.appendChild(heading);
	dialog.appendChild(messageElement);
	dialog.appendChild(actions);
	modal.appendChild(dialog);
	document.body.appendChild(modal);
}

function showApplyTensionFailedMessage(msg) {
	const modalId = "apply-tension-failed-modal";
	const existingModal = document.getElementById(modalId);
	if (existingModal) {
		existingModal.remove();
	}

	const errorMatch = msg.match(/^\[MSG:ERR:\s*(.*)\]$/);
	const errorText = errorMatch ? errorMatch[1].trim() : msg;

	const modal = document.createElement("div");
	modal.id = modalId;
	modal.style.cssText = `
		position: fixed;
		inset: 0;
		display: flex;
		align-items: center;
		justify-content: center;
		background-color: rgba(0, 0, 0, 0.45);
		z-index: 2000;
		padding: 20px;
	`;

	const dialog = document.createElement("div");
	dialog.style.cssText = `
		background-color: white;
		padding: 20px;
		border: 1px solid black;
		box-shadow: 0 4px 8px rgba(0,0,0,0.1);
		max-width: 520px;
		width: 100%;
	`;

	const heading = document.createElement("h3");
	heading.textContent = "Couldn't confirm the machine's position";
	heading.style.marginTop = "0";

	const messageElement = document.createElement("p");
	messageElement.textContent =
		"The belt lengths don't match the saved anchor points, so the anchors may have moved. " +
		"Run Find Anchors to measure them again. The belts are still attached, so there's no need to retract.";

	const detailElement = document.createElement("p");
	detailElement.textContent = errorText;
	detailElement.style.cssText = "font-size: 0.85em; color: #555;";

	const actions = document.createElement("div");
	actions.style.cssText = "display: flex; gap: 10px; justify-content: flex-end;";

	const cancelButton = document.createElement("button");
	cancelButton.textContent = "Not now";
	cancelButton.style.cssText = "padding: 5px 10px; cursor: pointer;";
	cancelButton.onclick = () => modal.remove();

	const findAnchorsButton = document.createElement("button");
	findAnchorsButton.textContent = "Find Anchors";
	findAnchorsButton.style.cssText = "padding: 5px 10px; cursor: pointer;";
	findAnchorsButton.onclick = () => {
		modal.remove();
		// Same path as the Find Anchor Locations button, including the Z check
		if (typeof tabletCalCalibrate === "function") {
			tabletCalCalibrate();
		} else {
			sendCommand("$CAL");
		}
	};

	actions.appendChild(cancelButton);
	actions.appendChild(findAnchorsButton);
	dialog.appendChild(heading);
	dialog.appendChild(messageElement);
	dialog.appendChild(detailElement);
	dialog.appendChild(actions);
	modal.appendChild(dialog);
	document.body.appendChild(modal);
}

function showZHomeResetWarningMessage(msg) {
	if (typeof maslowFixedZEnabled === "function" && maslowFixedZEnabled()) {
		return;
	}

	const warningMatch = msg.match(/^\[MSG:WARN:\s*(.*)\]$/);
	if (!warningMatch) {
		return;
	}

	const warningText = warningMatch[1].trim();
	if (!warningText.startsWith(Z_HOME_RESET_WARNING_PREFIX)) {
		return;
	}

	showMaslowNoticeModal(
		"z-home-reset-warning-modal",
		"Z Home Reset",
		warningText.substring(Z_HOME_RESET_WARNING_PREFIX.length).trim()
	);
}

function showZmInvalidWarningMessage(msg) {
	if (typeof maslowFixedZEnabled === "function" && maslowFixedZEnabled()) {
		return;
	}

	const warningMatch = msg.match(/^\[MSG:WARN:\s*(.*)\]$/);
	if (!warningMatch) {
		return;
	}

	const warningText = warningMatch[1].trim();
	if (!warningText.startsWith(ZM_INVALID_WARNING_PREFIX)) {
		return;
	}

	showMaslowNoticeModal(
		"zm-invalid-warning-modal",
		"Z Position Invalid",
		warningText.substring(ZM_INVALID_WARNING_PREFIX.length).trim()
	);
}

/** Perform maslow specific-ish error message handling */
const maslowErrorMsgHandling = (msg) => {
	if (!msg.startsWith("error:")) {
		// Nothing to see here - move along
		return "";
	}

	// And extra information for certain error codes
	const msgExtra = {
		"8": " - Command requires idle state. Unlock machine?",
		"152": " - Configuration is invalid. Maslow.yaml file may be corrupt. Turning off and back on again can often fix this issue.",
		"153": " - Configuration is invalid. ESP32 probably did a panic reset. Config changes cannot be saved. Try restarting",
	};

	return `${msg}${msgExtra[msg.split(":")[1]] || ""}`;
}

const cfgDef = {
	Retract_Current_Threshold: { name: "retractionForce", type: "A", cmd: "Maslow_Retract_Current_Threshold" },
	spoilboardThickness: { name: "spoilboardThickness", type: "A", cmd: "Maslow_spoilboardThickness" },
	workThickness: { name: "workThickness", type: "A", cmd: "Maslow_workThickness" },
	Apply_Tension_Belt_Retraction_Limit: { name: "applyTensionBeltRetractionLimit", type: "A", cmd: "Maslow_Apply_Tension_Belt_Retraction_Limit" },
	Apply_Tension_Allow_Limiting: { name: "applyTensionAllowLimiting", type: "A", cmd: "Maslow_Apply_Tension_Allow_Limiting" },
	Extend_Dist: { name: "extendDist", type: "A", cmd: "Maslow_Extend_Dist" },
	Scale_X: { name: "scaleX", type: "A", cmd: "Maslow_Scale_X" },
	Scale_Y: { name: "scaleY", type: "A", cmd: "Maslow_Scale_Y" },
	beltEndExtension: { name: "beltEndExtension", type: "A", cmd: "kinematics/MaslowKinematics/beltEndExtension" },
	armLength: { name: "armLength", type: "A", cmd: "kinematics/MaslowKinematics/armLength" },
	trX: { name: "tr.x", type: "D", cmd: "kinematics/MaslowKinematics/trX", alsoSet: "machineWidth" },
	trY: { name: "tr.y", type: "D", cmd: "kinematics/MaslowKinematics/trY", alsoSet: "machineHeight" },
	trZ: { name: "tr.z", type: "D", cmd: "kinematics/MaslowKinematics/trZ" },
	tlX: { name: "tl.x", type: "D", cmd: "kinematics/MaslowKinematics/tlX" },
	tlY: { name: "tl.y", type: "D", cmd: "kinematics/MaslowKinematics/tlY" },
	tlZ: { name: "tl.z", type: "D", cmd: "kinematics/MaslowKinematics/tlZ" },
	brX: { name: "br.x", type: "D", cmd: "kinematics/MaslowKinematics/brX" },
	brY: { name: "br.y", type: "Null", cmd: "kinematics/MaslowKinematics/brY" },
	brZ: { name: "br.z", type: "D", cmd: "kinematics/MaslowKinematics/brZ" },
	blX: { name: "bl.x", type: "Null", cmd: "kinematics/MaslowKinematics/blX" },
	blY: { name: "bl.y", type: "Null", cmd: "kinematics/MaslowKinematics/blY" },
	blZ: { name: "bl.z", type: "D", cmd: "kinematics/MaslowKinematics/blZ" },
	Work_Area_X: { name: "workAreaX", type: "A", cmd: "Maslow_Work_Area_X" },
	Work_Area_Y: { name: "workAreaY", type: "A", cmd: "Maslow_Work_Area_Y" },
	Work_Area_Center_Offset_X: { name: "workAreaCenterOffsetX", type: "A", cmd: "Maslow_Work_Area_Center_Offset_X" },
	Work_Area_Center_Offset_Y: { name: "workAreaCenterOffsetY", type: "A", cmd: "Maslow_Work_Area_Center_Offset_Y" },
	Park_Z: { name: "parkZ", type: "A", cmd: "Maslow_Park_Z" },
	Park_X: { name: "parkX", type: "A", cmd: "Maslow_Park_X" },
	Park_Y: { name: "parkY", type: "A", cmd: "Maslow_Park_Y" },
};

/** Handle Maslow specific configuration messages
 * These would have all started with `$/Maslow_` which is expected to have been stripped away before calling this function
 */
const maslowMsgHandling = (msg) => {
	const keyValue = msg.split("=");
	const errMsgSuffix = `${MaslowErrMsgKeyValueSuffix}${msg}`;
	if (keyValue.length !== 2) {
		return maslowErrorMsgHandling(`${MaslowErrMsgKeyValueCantUse} ${errMsgSuffix}`);
	}
	const key = keyValue[0] || "";
	const value = (keyValue[1] || "").trim();
	if (!key) {
		return maslowErrorMsgHandling(`${MaslowErrMsgNoKey} ${errMsgSuffix}`);
	}
	if (!value) {
		return maslowErrorMsgHandling(`${MaslowErrMsgNoValue} ${errMsgSuffix}`);
	}

	const stdAction = (id, value) => {
		const val = ("fnDisp" in cfgVal && typeof cfgVal.fnDisp === "function") ? cfgVal.fnDisp(value) : value;
		// Update all elements with this id, not just the first one.
		// This handles duplicate ids across different popups (e.g. spoilboardThickness and
		// workThickness appear in both scale-thickness-popup and configuration-popup).
		if (typeof document !== "undefined" && document.querySelectorAll) {
			document.querySelectorAll(`[id="${id}"]`).forEach(el => { el.value = val; });
		} else {
			globalThis.setValue(id, val);
		}
		// Handle loadedValues as an object for compatibility with tests
		if (!globalThis.loadedValues) {
			globalThis.loadedValues = {};
		}
		globalThis.loadedValues[id] = val; // Store the transformed value
	};

	const stdDimensionAction = (value) => Number.parseFloat(value);

	const cfgVal = cfgDef[key];
	if (typeof cfgVal !== "object") {
		return maslowErrorMsgHandling(`${MaslowErrMsgNoMatchingKey} ${errMsgSuffix}`);
	}
	switch (cfgVal.type) {
		case "A":
			stdAction(cfgVal.name, value);
			break;
		case "D": {
			let dimEnt = globalThis.initialGuess || {};
			if (!cfgVal.name) {
				// Well this is dangerous - so let's not do anything we'll regret very quickly
				return maslowErrorMsgHandling(`error: No 'name' value specified for '${key}' in the reference table. ${errMsgSuffix}`);
			}
			// Set the final value
			const parts = cfgVal.name.split(".");
			let target = globalThis.initialGuess || {};
			for (let i = 0; i < parts.length - 1; i++) {
				if (!target[parts[i]]) {
					target[parts[i]] = {};
				}
				target = target[parts[i]];
			}
			target[parts[parts.length - 1]] = stdDimensionAction(value);
			
			// If there's an alsoSet property, also store the value as a standard action
			if (cfgVal.alsoSet) {
				if (!globalThis.loadedValues) {
					globalThis.loadedValues = {};
				}
				globalThis.loadedValues[cfgVal.alsoSet] = value;
			}
		}
			break;
		default:
			// do nothing - a 'null' action
			break;
	}

	// Success - return an empty string
	return "";
}

const processMaslowConfigResponse = (response) => {
	response.split(/\r?\n/).forEach((msg) => {
		if (msg.startsWith("$/Maslow_") || msg.startsWith("$/maslow_")) {
			maslowMsgHandling(msg.substring(9));
		}
	});
};

// Helper functions for setValue and loadedValues
globalThis.setValue = globalThis.setValue || function(id, value) {
	const element = document.getElementById(id);
	if (element) {
		element.value = value;
	}
};

// Initialize loadedValues as an object (for compatibility with existing code/tests)
globalThis.loadedValues = globalThis.loadedValues || {};

const checkHomed = () => {
	if (maslowStatus.state != MASLOW_STATE_READY_TO_CUT) { // If the state is not 'ready to cut'
		console.log("Maslow is not ready to move, current state: " + maslowStatus.state);
		const err_msg = `${M} is not ready to move.`;
		alert(err_msg);

		// Write to the console too, in case the system alerts are not visible
		const msgWindow = id('messages');
		if (msgWindow) {
			msgWindow.textContent = `${msgWindow.textContent}\n${err_msg}`;
			msgWindow.scrollTop = msgWindow.scrollHeight;
		}
	}

	return maslowStatus.state == MASLOW_STATE_READY_TO_CUT; // Return true if the state is 'ready to cut'
}

/** Short hand convenience call to SendPrinterCommand with some preset values.
 * Uses the global function get_position, which is also a SendPrinterCommand with presets
 */
const sendCommand = (cmd) => {
	SendPrinterCommand(cmd, true, get_Position);
}

// The following functions are all defined as global functions, and are used by tablettab.html and other places
// They rely on the global function SendPrinterCommand defined in printercmd.js

/** Get all of the config (not corner) keys in the confiiguration definition */
const allConfigKeys = () => Object.keys(cfgDef).filter((key) => cfgDef[key].type === "A");

/** Used to populate the config popup when it loads */
const loadConfigValues = () => {
	// Load Maslow configuration values
	// biome-ignore lint/complexity/noForEach: <explanation>
	allConfigKeys().forEach((key) => {
		const cfgVal = cfgDef[key];
		const cmd = `$/${cfgVal.cmd || `${M}_${key}`}`;
		SendGetHttp(
			buildHttpCommandCmd(httpCmdType.commandText, cmd),
			processMaslowConfigResponse
		);
	});

	// Load WiFi settings separately
	loadWiFiSettings();
};

/** Load all of the corner values */
const loadCornerValues = () => {
	// biome-ignore lint/complexity/noForEach: <explanation>
	Object.keys(cfgDef).filter((key) => cfgDef[key].type === "D").forEach((key) => {
		const cfgVal = cfgDef[key];
		const cmd = `$/${cfgVal.cmd || `${M}_${key}`}`;
		SendPrinterCommand(cmd);
	});
};

/** Load park position settings from firmware (queried on demand) */
const loadParkSettings = () => {
	['Park_Z', 'Park_X', 'Park_Y'].forEach((key) => {
		const cfgVal = cfgDef[key];
		if (cfgVal) {
			SendPrinterCommand(`$/${cfgVal.cmd}`);
		}
	});
};

const saveConfigValues = () => {
	// Get the configuration popup container so we can target its inputs specifically.
	// This avoids reading from duplicate-id elements in other popups (e.g. scale-thickness-popup).
	const configPopup = typeof document !== "undefined" ? document.getElementById("configuration-popup") : null;
	// Get all of the config data as entered, and as already loaded
	for (const key of allConfigKeys()) {
		const cfgVal = cfgDef[key];
		const el = configPopup ? configPopup.querySelector(`[id="${cfgVal.name}"]`) : null;
		cfgVal.val = el ? el.value : getValue(cfgVal.name);
		cfgVal.loadedVal = globalThis.loadedValues ? globalThis.loadedValues[cfgVal.name] : undefined;
	};

	// Save the individual values
	const failures = [];
	const sent = [];
	for (const key of allConfigKeys()) {
		const cfgVal = cfgDef[key];
		const value = typeof cfgVal.val === "undefined"
			? cfgVal.loadedVal
			: ("fnVal" in cfgVal && typeof cfgVal.fnVal === "function") ? cfgVal.fnVal(cfgVal.val) : cfgVal.val;
		if (value !== cfgVal.loadedVal) {
			sent.push(machine.setSetting(cfgVal.cmd || `${M}_${key}`, value).catch((err) => failures.push(err.message)));
			// Immediately update loadedValues so the new value is available without
			// waiting for the async WebSocket round-trip from loadParkSettings()
			if (!globalThis.loadedValues) globalThis.loadedValues = {};
			globalThis.loadedValues[cfgVal.name] = value;
		}
	};

	// Save WiFi settings separately
	saveWiFiSettings();

	refreshSettings(current_setting_filter);
	saveMaslowYaml();
	loadCornerValues();
	loadParkSettings();

	hideModal('configuration-popup');

	Promise.allSettled(sent).then(() => {
		if (failures.length) {
			alertdlg("Configuration", failures.join("<br>"));
		}
	});
}

/** Load WiFi settings from ESP settings system */
const loadWiFiSettings = () => {
	// Request all ESP settings to get WiFi SSID and Password
	// The response will be handled by the existing settings system
	const cmd = buildHttpCommandCmd(httpCmdType.plain, "[ESP400]");
	SendGetHttp(cmd, processWiFiSettingsResponse, (error, response) => {
		console.error("Failed to load WiFi settings:", error, response);
	});
};

/** Process ESP settings response to extract WiFi settings */
const processWiFiSettingsResponse = (response) => {
	try {
		const data = JSON.parse(response);
		if (data.EEPROM && Array.isArray(data.EEPROM)) {
			data.EEPROM.forEach(setting => {
				if (setting.H === "Sta/SSID") {
					const value = setting.V || "";
					setValue("wifiSSID", value);
					if (!globalThis.loadedValues) {
						globalThis.loadedValues = {};
					}
					globalThis.loadedValues["wifiSSID"] = value;
					globalThis.wifiSSIDPos = setting.P;
					globalThis.wifiSSIDType = setting.T;
				} else if (setting.H === "Sta/Password") {
					const value = setting.V || "";
					setValue("wifiPassword", value);
					if (!globalThis.loadedValues) {
						globalThis.loadedValues = {};
					}
					globalThis.loadedValues["wifiPassword"] = value;
					globalThis.wifiPasswordPos = setting.P;
					globalThis.wifiPasswordType = setting.T;
				}
			});
		}
	} catch (e) {
		console.error("Error parsing WiFi settings:", e);
	}
};

/** Save WiFi settings using ESP401 command */
const saveWiFiSettings = () => {
	const ssid = getValue("wifiSSID");
	const password = getValue("wifiPassword");
	const loadedSSID = globalThis.loadedValues ? globalThis.loadedValues["wifiSSID"] : undefined;
	const loadedPassword = globalThis.loadedValues ? globalThis.loadedValues["wifiPassword"] : undefined;

	// Only save if values have changed and we have the position/type info
	if (ssid !== loadedSSID && globalThis.wifiSSIDPos !== undefined) {
		const cmd = buildHttpCommandCmd(
			httpCmdType.plain,
			`[ESP401]P=${globalThis.wifiSSIDPos} T=${globalThis.wifiSSIDType} V=${encodeURIComponent(ssid)}`
		);
		SendGetHttp(cmd);
	}

	if (password !== loadedPassword && globalThis.wifiPasswordPos !== undefined) {
		const cmd = buildHttpCommandCmd(
			httpCmdType.plain,
			`[ESP401]P=${globalThis.wifiPasswordPos} T=${globalThis.wifiPasswordType} V=${encodeURIComponent(password)}`
		);
		SendGetHttp(cmd);
	}
};

//removeIf(production)
// ESM exports for unit testing - stripped from production builds by the gulp pipeline
export { MaslowErrMsgKeyValueCantUse, MaslowErrMsgNoKey, MaslowErrMsgNoValue, MaslowErrMsgNoMatchingKey, MaslowErrMsgKeyValueSuffix, maslowMsgHandling, processMaslowConfigResponse };
//endRemoveIf(production)
