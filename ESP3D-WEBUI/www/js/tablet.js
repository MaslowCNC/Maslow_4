// When we can change to proper ESM - uncomment this
// import { checkHomed, maslowErrorMsgHandling, maslowInfoMsgHandling, maslowMsgHandling, sendCommand } from "maslow";

// Constants
const FILE_LIST_LOAD_DELAY_MS = 500; // Delay to ensure file list is loaded before restoration
const MM_PER_INCH = 25.4;
const workAreaDefaults = { x: 2440, y: 1220, offX: 0, offY: 0 };
const WORK_AREA_BOUNDS_EPSILON_MM = 0.001;
const OUT_OF_BOUNDS_WARNING_TEXT = "File loaded but out of bounds. Adjust Home position";

var gCodeLoaded = false;
var gCodeDisplayable = false;
var _gcodeRaw = "";
var lastLoadBoundsWarning = "";

var snd = null;
var sndok = true;

var versionNumber = "replaceVERSION";

const addMessage = (msg, scroll = true, clear = false) => {
  const msgWindow = id("messages");
  if (msgWindow) {
    msgWindow.textContent = clear ? msg : `${msgWindow.textContent}\n${msg}`;
    if (scroll) {
      msgWindow.scrollTop = msgWindow.scrollHeight;
    }
  }
}

/** Print the version number to the console */
const showVersionNumber = () => addMessage(`Index.html Version: ${versionNumber}`);

function beep(vol, freq, duration) {
  if (snd == null) {
    if (sndok) {
      try {
        snd = new Audio(
          'data:audio/wav;base64,//uQRAAAAWMSLwUIYAAsYkXgoQwAEaYLWfkWgAI0wWs/ItAAAGDgYtAgAyN+QWaAAihwMWm4G8QQRDiMcCBcH3Cc+CDv/7xA4Tvh9Rz/y8QADBwMWgQAZG/ILNAARQ4GLTcDeIIIhxGOBAuD7hOfBB3/94gcJ3w+o5/5eIAIAAAVwWgQAVQ2ORaIQwEMAJiDg95G4nQL7mQVWI6GwRcfsZAcsKkJvxgxEjzFUgfHoSQ9Qq7KNwqHwuB13MA4a1q/DmBrHgPcmjiGoh//EwC5nGPEmS4RcfkVKOhJf+WOgoxJclFz3kgn//dBA+ya1GhurNn8zb//9NNutNuhz31f////9vt///z+IdAEAAAK4LQIAKobHItEIYCGAExBwe8jcToF9zIKrEdDYIuP2MgOWFSE34wYiR5iqQPj0JIeoVdlG4VD4XA67mAcNa1fhzA1jwHuTRxDUQ//iYBczjHiTJcIuPyKlHQkv/LHQUYkuSi57yQT//uggfZNajQ3Vmz+Zt//+mm3Wm3Q576v////+32///5/EOgAAADVghQAAAAA//uQZAUAB1WI0PZugAAAAAoQwAAAEk3nRd2qAAAAACiDgAAAAAAABCqEEQRLCgwpBGMlJkIz8jKhGvj4k6jzRnqasNKIeoh5gI7BJaC1A1AoNBjJgbyApVS4IDlZgDU5WUAxEKDNmmALHzZp0Fkz1FMTmGFl1FMEyodIavcCAUHDWrKAIA4aa2oCgILEBupZgHvAhEBcZ6joQBxS76AgccrFlczBvKLC0QI2cBoCFvfTDAo7eoOQInqDPBtvrDEZBNYN5xwNwxQRfw8ZQ5wQVLvO8OYU+mHvFLlDh05Mdg7BT6YrRPpCBznMB2r//xKJjyyOh+cImr2/4doscwD6neZjuZR4AgAABYAAAABy1xcdQtxYBYYZdifkUDgzzXaXn98Z0oi9ILU5mBjFANmRwlVJ3/6jYDAmxaiDG3/6xjQQCCKkRb/6kg/wW+kSJ5//rLobkLSiKmqP/0ikJuDaSaSf/6JiLYLEYnW/+kXg1WRVJL/9EmQ1YZIsv/6Qzwy5qk7/+tEU0nkls3/zIUMPKNX/6yZLf+kFgAfgGyLFAUwY//uQZAUABcd5UiNPVXAAAApAAAAAE0VZQKw9ISAAACgAAAAAVQIygIElVrFkBS+Jhi+EAuu+lKAkYUEIsmEAEoMeDmCETMvfSHTGkF5RWH7kz/ESHWPAq/kcCRhqBtMdokPdM7vil7RG98A2sc7zO6ZvTdM7pmOUAZTnJW+NXxqmd41dqJ6mLTXxrPpnV8avaIf5SvL7pndPvPpndJR9Kuu8fePvuiuhorgWjp7Mf/PRjxcFCPDkW31srioCExivv9lcwKEaHsf/7ow2Fl1T/9RkXgEhYElAoCLFtMArxwivDJJ+bR1HTKJdlEoTELCIqgEwVGSQ+hIm0NbK8WXcTEI0UPoa2NbG4y2K00JEWbZavJXkYaqo9CRHS55FcZTjKEk3NKoCYUnSQ0rWxrZbFKbKIhOKPZe1cJKzZSaQrIyULHDZmV5K4xySsDRKWOruanGtjLJXFEmwaIbDLX0hIPBUQPVFVkQkDoUNfSoDgQGKPekoxeGzA4DUvnn4bxzcZrtJyipKfPNy5w+9lnXwgqsiyHNeSVpemw4bWb9psYeq//uQZBoABQt4yMVxYAIAAAkQoAAAHvYpL5m6AAgAACXDAAAAD59jblTirQe9upFsmZbpMudy7Lz1X1DYsxOOSWpfPqNX2WqktK0DMvuGwlbNj44TleLPQ+Gsfb+GOWOKJoIrWb3cIMeeON6lz2umTqMXV8Mj30yWPpjoSa9ujK8SyeJP5y5mOW1D6hvLepeveEAEDo0mgCRClOEgANv3B9a6fikgUSu/DmAMATrGx7nng5p5iimPNZsfQLYB2sDLIkzRKZOHGAaUyDcpFBSLG9MCQALgAIgQs2YunOszLSAyQYPVC2YdGGeHD2dTdJk1pAHGAWDjnkcLKFymS3RQZTInzySoBwMG0QueC3gMsCEYxUqlrcxK6k1LQQcsmyYeQPdC2YfuGPASCBkcVMQQqpVJshui1tkXQJQV0OXGAZMXSOEEBRirXbVRQW7ugq7IM7rPWSZyDlM3IuNEkxzCOJ0ny2ThNkyRai1b6ev//3dzNGzNb//4uAvHT5sURcZCFcuKLhOFs8mLAAEAt4UWAAIABAAAAAB4qbHo0tIjVkUU//uQZAwABfSFz3ZqQAAAAAngwAAAE1HjMp2qAAAAACZDgAAAD5UkTE1UgZEUExqYynN1qZvqIOREEFmBcJQkwdxiFtw0qEOkGYfRDifBui9MQg4QAHAqWtAWHoCxu1Yf4VfWLPIM2mHDFsbQEVGwyqQoQcwnfHeIkNt9YnkiaS1oizycqJrx4KOQjahZxWbcZgztj2c49nKmkId44S71j0c8eV9yDK6uPRzx5X18eDvjvQ6yKo9ZSS6l//8elePK/Lf//IInrOF/FvDoADYAGBMGb7FtErm5MXMlmPAJQVgWta7Zx2go+8xJ0UiCb8LHHdftWyLJE0QIAIsI+UbXu67dZMjmgDGCGl1H+vpF4NSDckSIkk7Vd+sxEhBQMRU8j/12UIRhzSaUdQ+rQU5kGeFxm+hb1oh6pWWmv3uvmReDl0UnvtapVaIzo1jZbf/pD6ElLqSX+rUmOQNpJFa/r+sa4e/pBlAABoAAAAA3CUgShLdGIxsY7AUABPRrgCABdDuQ5GC7DqPQCgbbJUAoRSUj+NIEig0YfyWUho1VBBBA//uQZB4ABZx5zfMakeAAAAmwAAAAF5F3P0w9GtAAACfAAAAAwLhMDmAYWMgVEG1U0FIGCBgXBXAtfMH10000EEEEEECUBYln03TTTdNBDZopopYvrTTdNa325mImNg3TTPV9q3pmY0xoO6bv3r00y+IDGid/9aaaZTGMuj9mpu9Mpio1dXrr5HERTZSmqU36A3CumzN/9Robv/Xx4v9ijkSRSNLQhAWumap82WRSBUqXStV/YcS+XVLnSS+WLDroqArFkMEsAS+eWmrUzrO0oEmE40RlMZ5+ODIkAyKAGUwZ3mVKmcamcJnMW26MRPgUw6j+LkhyHGVGYjSUUKNpuJUQoOIAyDvEyG8S5yfK6dhZc0Tx1KI/gviKL6qvvFs1+bWtaz58uUNnryq6kt5RzOCkPWlVqVX2a/EEBUdU1KrXLf40GoiiFXK///qpoiDXrOgqDR38JB0bw7SoL+ZB9o1RCkQjQ2CBYZKd/+VJxZRRZlqSkKiws0WFxUyCwsKiMy7hUVFhIaCrNQsKkTIsLivwKKigsj8XYlwt/WKi2N4d//uQRCSAAjURNIHpMZBGYiaQPSYyAAABLAAAAAAAACWAAAAApUF/Mg+0aohSIRobBAsMlO//Kk4soosy1JSFRYWaLC4qZBYWFRGZdwqKiwkNBVmoWFSJkWFxX4FFRQWR+LsS4W/rFRb/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////VEFHAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAU291bmRib3kuZGUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMjAwNGh0dHA6Ly93d3cuc291bmRib3kuZGUAAAAAAAAAACU='
        )
      } catch (error) {
        snd = null
        sndok = false
      }
    }
  }
  if (snd) {
    snd.play()
  }
}

function tabletClick() {
  if (window.navigator?.vibrate) {
    window.navigator.vibrate(200)
  }
  // beep(3, 400, 10)
}

const MDIcmd = (value) => {
  tabletClick();
  sendCommand(value);
}

// const MDI = (field) => {
//   MDIcmd(getValue(field))
// }

// const enterFullscreen = () => {
//   try {
//     document.documentElement.requestFullscreen()
//   } catch (exception) {
//     try {
//       document.documentElement.webkitRequestFullscreen()
//     } catch (exception) {
//       return
//     }
//   }
// }
// const exitFullscreen = () => {
//   try {
//     document.exitFullscreen()
//   } catch (exception) {
//     try {
//       document.webkitExitFullscreen()
//     } catch (exception) {
//       return
//     }
//   }
// }

/** This does nothing, but it does get called */
const toggleFullscreen = () => { }

// const inputFocused = () => { isInputFocused = true; };

// const inputBlurred = () => { isInputFocused = false; };

// Define XY Home functions
let xyHomeTimerId = null;
const xyHomeBtnId = "tablettab_set_xy_home";
const xyHomeLabelDefault = "Define XY Home";
const xyHomeLabelInstr = "Press+Hold Tap_x2";
const xyHomeLabelRedefined = "XY Home Redefined";

const getXYHomeBtnText = () => getText(xyHomeBtnId) || "";
const setXYHomeBtnText = (xyText = xyHomeLabelDefault) => { setText(xyHomeBtnId, xyText); };

const clearXYHomeTimer = () => {
  if (xyHomeTimerId) {
    clearTimeout(xyHomeTimerId);
  }
  xyHomeTimerId = null;
  // Reset the button label
  setTimeout(setXYHomeBtnText, 1000);
}

const setXYHome = () => {
  clearXYHomeTimer();

  const currentHome = getCurrentHomeInMm();
  const workX = WPOS && WPOS.length >= 2 ? parseFloat(WPOS[0]) : NaN;
  const workY = WPOS && WPOS.length >= 2 ? parseFloat(WPOS[1]) : NaN;
  // setXYHome zeroes current work position, so resulting home becomes:
  // home' = currentHome + currentWorkPosition.
  const proposedHomeX = currentHome.x + (Number.isFinite(workX) ? workX : 0);
  const proposedHomeY = currentHome.y + (Number.isFinite(workY) ? workY : 0);
  if (!checkLoadedJobWithinWorkArea(proposedHomeX, proposedHomeY, "Set XY Home warning", false, true)) {
    alertdlg("Warning", OUT_OF_BOUNDS_WARNING_TEXT);
  }

  // Capture initial WCO values before zeroing
  const oldWCO = WCO ? [WCO[0], WCO[1]] : null;

  zeroAxis("X");
  zeroAxis("Y");
  // This changed label will only show for 1 second before being reset
  setXYHomeBtnText(xyHomeLabelRedefined);

  // Set up one-time callback to refresh display when BOTH X and Y WCO values update
  // This is more efficient than polling
  const originalCallback = onWCOUpdateCallback;
  let timeoutId = null;

  onWCOUpdateCallback = (newWCO, prevWCO) => {
    // Check if BOTH X and Y have changed from initial values
    // We need both axes to update before refreshing
    if (oldWCO && newWCO &&
        (newWCO[0] !== oldWCO[0] && newWCO[1] !== oldWCO[1])) {
      // Both X and Y have updated - clear timeout and refresh
      if (timeoutId) {
        clearTimeout(timeoutId);
        timeoutId = null;
      }
      // Restore the original callback
      onWCOUpdateCallback = originalCallback;
      // Refresh the display with new WCO
      refreshGcode();
    }
    // If only one axis updated, keep waiting for the other
  };

  // Fallback timeout in case WCO update doesn't arrive (e.g., communication error)
  timeoutId = setTimeout(() => {
    onWCOUpdateCallback = originalCallback;
    refreshGcode();
  }, 2000); // 2-second timeout
}

const xyHomeTimer = () => {
  const buttonText = getXYHomeBtnText();
  const buttonValue = Number.isNaN(+buttonText) ? 0 : +buttonText;
  if (buttonValue > 1) {
    setXYHomeBtnText(buttonValue - 1);
    xyHomeTimerId = setTimeout(xyHomeTimer, 1000);
  } else if (buttonValue === 1) {
    // We're actually now at 0 in the countdown
    // Note: nanosecond-scale possible race condition here - quite frankly not a major issue user experience wise
    setXYHome();
  } else {
    // The user clicked / tapped once or didn't press+hold for 5 full seconds
    setTimeout(setXYHomeBtnText, 1000);
  }
}

/** Click down starts the xyHomeTimer function and sets the button text to 5 */
const setHomeClickDown = () => {
  setXYHomeBtnText(5);
  xyHomeTimer();
}

/** Click up cancels the xyHomeTimer and cleans up */
const setHomeClickUp = () => {
  if (xyHomeTimerId != null) {
    setXYHomeBtnText(xyHomeLabelInstr);
  }
}

const zeroAxis = (axis) => {
  tabletClick()
  setAxisByValue(axis, 0)
  addMessage(`Home pos set for: ${axis}`);
}

const getUnitInfo = () => {
  const isInchMode = gCodeModal.units === 'G20';
  return {
    unitLabel: isInchMode ? 'in' : 'mm',
    decimals: isInchMode ? 4 : 3,
    toDisplay: (mm) => isInchMode ? mm / MM_PER_INCH : mm,
  };
}

const getCurrentHomeInMm = () => {
  const mposX = MPOS && MPOS.length >= 2 ? parseFloat(MPOS[0]) : NaN;
  const mposY = MPOS && MPOS.length >= 2 ? parseFloat(MPOS[1]) : NaN;
  const wposX = WPOS && WPOS.length >= 2 ? parseFloat(WPOS[0]) : NaN;
  const wposY = WPOS && WPOS.length >= 2 ? parseFloat(WPOS[1]) : NaN;
  const wcoX = WCO && WCO.length >= 2 ? parseFloat(WCO[0]) : 0;
  const wcoY = WCO && WCO.length >= 2 ? parseFloat(WCO[1]) : 0;

  const homeX = Number.isFinite(mposX) && Number.isFinite(wposX) ? mposX - wposX : wcoX;
  const homeY = Number.isFinite(mposY) && Number.isFinite(wposY) ? mposY - wposY : wcoY;

  return {
    x: Number.isFinite(homeX) ? homeX : 0,
    y: Number.isFinite(homeY) ? homeY : 0,
  };
}

const getLoadedJobBoundsInMachineCoordinates = (homeX, homeY) => {
  if (typeof getJobBoundingBox !== "function") {
    return null;
  }
  const bbox = getJobBoundingBox();
  if (!bbox) {
    return null;
  }

  return {
    minX: bbox.min.x + homeX,
    maxX: bbox.max.x + homeX,
    minY: bbox.min.y + homeY,
    maxY: bbox.max.y + homeY,
  };
}

const checkLoadedJobWithinWorkArea = (homeX, homeY, sourceLabel, showPopup = false, suppressDuplicateMessage = false) => {
  const jobBounds = getLoadedJobBoundsInMachineCoordinates(homeX, homeY);
  if (!jobBounds) {
    if (suppressDuplicateMessage) {
      lastLoadBoundsWarning = "";
    }
    return true;
  }

  const workArea = getWorkAreaBounds();
  const inside =
    jobBounds.minX >= workArea.minX - WORK_AREA_BOUNDS_EPSILON_MM &&
    jobBounds.maxX <= workArea.maxX + WORK_AREA_BOUNDS_EPSILON_MM &&
    jobBounds.minY >= workArea.minY - WORK_AREA_BOUNDS_EPSILON_MM &&
    jobBounds.maxY <= workArea.maxY + WORK_AREA_BOUNDS_EPSILON_MM;

  if (inside) {
    if (suppressDuplicateMessage) {
      lastLoadBoundsWarning = "";
    }
    return true;
  }

  const message =
    `${sourceLabel}: GCode bounds X:${jobBounds.minX.toFixed(1)}..${jobBounds.maxX.toFixed(1)} ` +
    `Y:${jobBounds.minY.toFixed(1)}..${jobBounds.maxY.toFixed(1)} mm exceed ` +
    `work area X:${workArea.minX.toFixed(1)}..${workArea.maxX.toFixed(1)} ` +
    `Y:${workArea.minY.toFixed(1)}..${workArea.maxY.toFixed(1)} mm`;
  const shouldNotify = !suppressDuplicateMessage || message !== lastLoadBoundsWarning;
  if (shouldNotify) {
    addMessage(message);
    if (suppressDuplicateMessage) {
      lastLoadBoundsWarning = message;
    }
    if (showPopup) {
      alertdlg("Home Position Outside Work Area", message);
    }
  }
  return false;
}

const parseNumericInput = (value) => Number.parseFloat(String(value ?? "").replace(/,/g, "."));

const resetLoadBoundsWarningState = () => {
  lastLoadBoundsWarning = "";
}

if (typeof globalThis !== "undefined") {
  globalThis.__tabletBoundsTestApi = {
    checkLoadedJobWithinWorkArea,
    getCurrentHomeInMm,
    parseNumericInput,
    resetLoadBoundsWarningState,
  };
}

const fromMmToDisplayUnits = (mm) => gCodeModal.units === 'G20' ? mm / MM_PER_INCH : mm;
const fromDisplayUnitsToMm = (distance) => gCodeModal.units === 'G20' ? distance * MM_PER_INCH : distance;

// A work area axis set to 0 is sized automatically from the frame, matching MaslowKinematics::getWorkArea() in the firmware
const getAutoWorkArea = () => {
  const ig = globalThis.initialGuess || {};
  const coord = (anchor, axis) => parseFloat(ig[anchor]?.[axis]) || 0;
  const frameWidth = Math.min(coord("tr", "x") - coord("tl", "x"), coord("br", "x") - coord("bl", "x"));
  const frameHeight = Math.min(coord("tl", "y") - coord("bl", "y"), coord("tr", "y") - coord("br", "y"));
  return {
    x: frameWidth > 0 ? frameWidth * 0.8 : workAreaDefaults.x,
    y: frameHeight > 0 ? frameHeight * 0.6 : workAreaDefaults.y,
  };
}

const getWorkAreaBounds = () => {
  const lv = globalThis.loadedValues || {};
  const auto = getAutoWorkArea();
  const areaX = parseFloat(lv.workAreaX) || auto.x;
  const areaY = parseFloat(lv.workAreaY) || auto.y;
  const offX = parseFloat(lv.workAreaCenterOffsetX) || workAreaDefaults.offX;
  const offY = parseFloat(lv.workAreaCenterOffsetY) || workAreaDefaults.offY;
  return {
    minX: offX - areaX / 2,
    maxX: offX + areaX / 2,
    minY: offY - areaY / 2,
    maxY: offY + areaY / 2,
  };
}

const openSetHomePopup = () => {
  tabletClick();
  const bounds = getWorkAreaBounds();
  // Pre-fill with current machine position so jogging to a spot and opening
  // the popup defaults to "set home here" (confirming without changes sets
  // GCode origin at the current machine position)
  const { unitLabel, decimals, toDisplay } = getUnitInfo();
  const dispMinX = toDisplay(bounds.minX);
  const dispMaxX = toDisplay(bounds.maxX);
  const dispMinY = toDisplay(bounds.minY);
  const dispMaxY = toDisplay(bounds.maxY);
  const xInput = id("setHomeX");
  const yInput = id("setHomeY");
  if (xInput) {
    xInput.value = MPOS ? toDisplay(MPOS[0]).toFixed(decimals) : "0";
    xInput.min = dispMinX;
    xInput.max = dispMaxX;
    xInput.title = `X: ${dispMinX.toFixed(decimals)} to ${dispMaxX.toFixed(decimals)} ${unitLabel}`;
  }
  if (yInput) {
    yInput.value = MPOS ? toDisplay(MPOS[1]).toFixed(decimals) : "0";
    yInput.min = dispMinY;
    yInput.max = dispMaxY;
    yInput.title = `Y: ${dispMinY.toFixed(decimals)} to ${dispMaxY.toFixed(decimals)} ${unitLabel}`;
  }
  const xUnit = id("setHomeXUnit");
  if (xUnit) xUnit.textContent = `(${unitLabel})`;
  const yUnit = id("setHomeYUnit");
  if (yUnit) yUnit.textContent = `(${unitLabel})`;
  const homeLabel = id("currentHomePositionLabel");
  if (homeLabel) {
    const hx = (WCO && WCO.length >= 2) ? toDisplay(WCO[0]).toFixed(decimals) : "0";
    const hy = (WCO && WCO.length >= 2) ? toDisplay(WCO[1]).toFixed(decimals) : "0";
    homeLabel.textContent = `Current: (${hx}, ${hy}) ${unitLabel}`;
  }
  openModal("set-home-popup");
}

const confirmSetHome = () => {
  const bounds = getWorkAreaBounds();
  const { toDisplay } = getUnitInfo();

  // Clamp entered values to work area boundary (values are in current display units)
  const rawX = parseNumericInput(id("setHomeX").value);
  const rawY = parseNumericInput(id("setHomeY").value);
  const dispMinX = toDisplay(bounds.minX);
  const dispMaxX = toDisplay(bounds.maxX);
  const dispMinY = toDisplay(bounds.minY);
  const dispMaxY = toDisplay(bounds.maxY);
  const xVal = isNaN(rawX) ? 0 : Math.max(dispMinX, Math.min(dispMaxX, rawX));
  const yVal = isNaN(rawY) ? 0 : Math.max(dispMinY, Math.min(dispMaxY, rawY));

  if (xVal !== rawX || yVal !== rawY) {
    addMessage(`Home position clamped to work area: X=${xVal} Y=${yVal}`);
  }

  const homeXmm = fromDisplayUnitsToMm(xVal);
  const homeYmm = fromDisplayUnitsToMm(yVal);
  if (!checkLoadedJobWithinWorkArea(homeXmm, homeYmm, "Set home warning", false, true)) {
    alertdlg("Warning", OUT_OF_BOUNDS_WARNING_TEXT);
  }

  hideModal("set-home-popup");

  // xVal, yVal are the desired machine coordinates for the GCode origin (WPOS=0).
  // G10 L20 P0 X{v} sets the current machine position as WPOS=v, so WCO = MPOS - v.
  // To place origin at machine (xVal, yVal), we need WCO = (xVal, yVal),
  // which means we set current WPOS = MPOS - xVal.
  // MPOS is always in mm; convert to current display units for the G10 command.
  const mposX = toDisplay(MPOS ? MPOS[0] : 0);
  const mposY = toDisplay(MPOS ? MPOS[1] : 0);
  const cmd = `G10 L20 P0 X${mposX - xVal} Y${mposY - yVal}`;
  sendCommand(cmd);
  addMessage(`Home pos set: X=${xVal} Y=${yVal}`);
  setXYHomeBtnText(xyHomeLabelRedefined);
  setTimeout(setXYHomeBtnText, 1000);

  // Refresh the canvas once firmware confirms the WCO change.
  // The WCO callback in grbl.js fires synchronously inside grblProcessStatus,
  // before MPOS/WPOS are recalculated with the new WCO.  Using setTimeout(fn,0)
  // defers refreshGcode until after grblProcessStatus finishes, ensuring WPOS
  // is already updated when the canvas redraws.
  // A fallback timeout handles slow connections or cases where WCO value is
  // unchanged (callback won't fire).
  const originalCallback = onWCOUpdateCallback;
  let fallbackId = setTimeout(() => {
    onWCOUpdateCallback = originalCallback;
    refreshGcode();
  }, 3000);

  onWCOUpdateCallback = (newWCO, prevWCO) => {
    clearTimeout(fallbackId);
    onWCOUpdateCallback = originalCallback;
    setTimeout(refreshGcode, 0);
  };
}

const toggleUnits = () => {
  tabletClick()
  sendCommand(gCodeModal.units === 'G21' ? 'G20' : 'G21');
  // The button label will be fixed by the response to $G
  sendCommand('$G');
}

// const btnSetDistance = () => {
//   tabletClick()
//   var distance = event.target.innerText
//   setValue('jog-distance', distance)
// }

// const setDistance = (distance) => {
//   tabletClick()
//   setValue('jog-distance', distance)
// }

const goAxisByValue = (axis, coordinate) => {
  tabletClick()
  startMachineAction("Move", () => machine.moveTo(toMachineMm({ [axis]: coordinate })));
}

const setAxisByValue = (axis, coordinate) => {
  tabletClick();
  const cmd = `G10 L20 P0 ${axis}${coordinate}`;
  sendCommand(cmd);
}

const setAxis = (axis, field) => {
  tabletClick();
  const cmd = `G10 L20 P1 ${axis}${getValue(field)}`;
  sendCommand(cmd);
}

var timeout_id = 0,
  hold_time = 1000

// Maximum safe machine Z position in mm. If a movement would cause machine Z to
// exceed this value, a confirmation popup is shown before proceeding.
const Z_HOME_MAX_SAFE_MM = 72;

// Minimum safe machine Z position in mm. Machine Z should never go below 0 (home
// position); if a movement would push Z below this value it indicates corruption.
const Z_HOME_MIN_SAFE_MM = 0;
// Tracks whether the user has acknowledged the high Z position warning this session.
// Reset whenever the resulting Z increases beyond the previously acknowledged level,
// or when machine Z returns to the safe range.
let zHomeWarningAcknowledged = false;
let zHomeLastAcknowledgedResultZ = null;

// Tracks whether the user has acknowledged the low Z position warning this session.
// Reset whenever the resulting Z decreases below the previously acknowledged level,
// or when machine Z returns to the safe range.
let zLowWarningAcknowledged = false;
let zLowLastAcknowledgedResultZ = null;

// Whether the one-time startup Z safety check has already fired this connection.
// Reset on every WebSocket reconnect so the warning re-fires after a firmware restart.
let startupZCheckDone = false;

// fixedZ makes the reported Z position irrelevant to Maslow kinematics.  Keep safety checks
// enabled until the firmware setting has been received on this connection.
let fixedZSettingLoaded = false;
let fixedZEnabled = false;

const maslowFixedZEnabled = () => fixedZSettingLoaded && fixedZEnabled;

// The Maslow Mini runs on a Unified Control Board ([ESP800] board field, see connectdlg.js)
const maslowIsMini = () => maslowBoard === "unified" || maslowBoard === "unified36v";

// Show the spindle controls only on the Mini: the Maslow 4 has no spindle board to drive
const tabletShowBoardControls = () => {
  const spindleControls = id("tablettab_spindle_controls");
  if (spindleControls) {
    spindleControls.style.display = maslowIsMini() ? "" : "none";
  }
};

// Teeth on the encoder roller, by [ESP800] board. A wrong encoderTeeth scales every belt length.
const EXPECTED_ENCODER_TEETH = { maslow41: 22, unified: 35, unified36v: 35 };
const BOARD_MACHINE_NAMES = { maslow41: "Maslow 4.1", unified: "Maslow Mini", unified36v: "Maslow Mini" };

// The firmware's upper limit for Maslow_Extend_Dist (mm).
const EXTEND_DIST_MAX = 4250;

/**
 * The warning to show for this board and encoderTeeth value, or "" when it matches or the board is unknown.
 * extendDistText is the current Maslow_Extend_Dist, if it could be read: it was saved at the wrong scale too.
 */
const encoderTeethWarning = (board, teethText, extendDistText) => {
  const expected = EXPECTED_ENCODER_TEETH[board];
  const teeth = Number.parseFloat(teethText);
  if (!expected || !Number.isFinite(teeth) || Math.abs(teeth - expected) < 0.01) {
    return "";
  }
  const errorPct = Math.abs(teeth / expected - 1) * 100;
  // Belt lengths have been read at teeth/expected of their true size, so once the teeth are fixed the
  // same Extend Dist pays out a different amount of belt. Scale it to pay out what it did before.
  const extendDist = Number.parseFloat(extendDistText);
  const newExtendDist = teeth > 0 && extendDist > 0
    ? Math.min(EXTEND_DIST_MAX, Math.ceil(extendDist * expected / teeth))
    : 0;
  const extendStep = newExtendDist
    ? `<code>$/Maslow_Extend_Dist=${newExtendDist}</code> (it is ${extendDist} now, measured at the old scale)`
    : `<code>$/Maslow_Extend_Dist=N</code>, where N is the current Extend Dist times ${expected}/${teeth}`
      + ` (it was measured at the old scale)`;
  return `This machine is a ${BOARD_MACHINE_NAMES[board]}, whose encoders have ${expected} teeth, but encoderTeeth `
    + `is set to ${teeth}. Every belt length will be off by about ${errorPct.toFixed(0)}%, so calibration and cuts will be wrong.`
    + `<br><br>To fix it, send these from the console, one at a time:`
    + `<br><code>$/kinematics/MaslowKinematics/encoderTeeth=${expected}</code>`
    + `<br>${extendStep}`
    + `<br><code>$CO</code> (save config)`
    + `<br><br>Then restart the machine and calibrate it again: Retract All, Extend All, Apply Tension, then Find Anchors.`
    + ` The saved frame size was measured at the old scale too, so it stays wrong until Find Anchors runs.`;
};

// Warn once per page load: the setting only changes when the config is edited.
let encoderTeethWarningShown = false;
const checkEncoderTeeth = () => {
  if (encoderTeethWarningShown || !EXPECTED_ENCODER_TEETH[maslowBoard]) {
    return;
  }
  machine.getSetting("kinematics/MaslowKinematics/encoderTeeth").then(async (teeth) => {
    if (!encoderTeethWarning(maslowBoard, teeth)) {
      return;
    }
    // The warning gives the corrected Extend Dist when it can read the current one.
    const extendDist = await machine.getSetting("Maslow_Extend_Dist").catch(() => "");
    if (!encoderTeethWarningShown) {
      encoderTeethWarningShown = true;
      alertdlg("Wrong Encoder Teeth", encoderTeethWarning(maslowBoard, teeth, extendDist));
    }
  }).catch((err) => console.warn("Could not read encoderTeeth:", err.detail ?? err.reason));
};

if (typeof globalThis !== "undefined") {
  globalThis.__tabletEncoderTeethTestApi = { encoderTeethWarning };
}

const loadFixedZSetting = () => {
  SendPrinterCommand("$/kinematics/MaslowKinematics/fixedZ");
};

/**
 * If a movement would cause the machine Z position to exceed Z_HOME_MAX_SAFE_MM,
 * go below Z_HOME_MIN_SAFE_MM, or exceed the defined Z home position (WCO[2]),
 * show a confirmation popup before allowing it. Calls `callback` immediately when
 * safe, or after the user clicks "Yes" in the warning dialog.
 * Note: MPOS values are always reported by the firmware in mm.
 *
 * Three independent conditions trigger the popup (any is sufficient):
 *   1. Resulting machine Z > Z_HOME_MAX_SAFE_MM (absolute upper limit check)
 *   2. Resulting machine Z > WCO[2] (Zhome < Zm invariant: machine Z must never exceed
 *      the defined Z home position; if Zm > Zhome it indicates position corruption)
 *   3. Resulting machine Z < Z_HOME_MIN_SAFE_MM (absolute lower limit check: machine Z
 *      must not go below 0, the home/minimum position)
 *
 * @param {Function} callback  - The movement action to execute if confirmed
 * @param {number}   zDeltaMm  - Expected change in machine Z (mm). Positive = up,
 *                               negative = down, 0 = no Z change (X/Y only moves).
 *                               For moves to a fixed target, pass targetMachineZ - MPOS[2].
 */
const checkZHomeAndProceed = (callback, zDeltaMm = 0) => {
  if (maslowFixedZEnabled()) {
    callback();
    return;
  }

  const machineZMm = MPOS && MPOS.length >= 3 ? MPOS[2] : null;
  if (machineZMm === null) {
    // Position data unavailable - cannot evaluate safety; proceed without check
    callback();
    return;
  }

  const resultingZMm = machineZMm + zDeltaMm;

  // --- Low Z check: resulting machine Z would go below the machine minimum ---
  if (resultingZMm < Z_HOME_MIN_SAFE_MM) {
    // Re-prompt if resulting Z has gone even lower than what was previously acknowledged
    if (zLowLastAcknowledgedResultZ !== null && resultingZMm < zLowLastAcknowledgedResultZ) {
      zLowWarningAcknowledged = false;
    }
    if (!zLowWarningAcknowledged) {
      const zIsLowering = zDeltaMm < 0;
      confirmdlg(
        "Low Z Position",
        `Warning: Machine Z position (${resultingZMm.toFixed(1)}mm) ` +
        `${zIsLowering ? 'would go below' : 'is below'} the minimum safe position of ` +
        `${Z_HOME_MIN_SAFE_MM}mm. This may indicate an incorrect Z position ` +
        `after an alarm or power reset.<br><br>` +
        `Movement is still allowed for maintenance purposes (e.g. to release the ` +
        `Z-axis screws).<br><br>Do you want to proceed?`,
        (response) => {
          if (response === "yes") {
            zLowWarningAcknowledged = true;
            zLowLastAcknowledgedResultZ = resultingZMm;
            callback();
          }
        }
      );
      return;
    }
    callback();
    return;
  } else {
    // Resulting Z is above minimum - clear low-Z acknowledgment
    zLowWarningAcknowledged = false;
    zLowLastAcknowledgedResultZ = null;
  }

  // --- High Z check: resulting machine Z would exceed the maximum ---
  if (resultingZMm > Z_HOME_MAX_SAFE_MM) {
    // Re-prompt if the resulting Z has increased beyond what was previously acknowledged
    if (zHomeLastAcknowledgedResultZ !== null && resultingZMm > zHomeLastAcknowledgedResultZ) {
      zHomeWarningAcknowledged = false;
    }
    if (!zHomeWarningAcknowledged) {
      // zDeltaMm > 0 means the move itself would raise Z over the limit;
      // zDeltaMm === 0 means Z is already above the limit.
      const zIsRising = zDeltaMm > 0;
      confirmdlg(
        "High Z Position",
        `Warning: Machine Z position (${resultingZMm.toFixed(1)}mm) ` +
        `${zIsRising ? 'would exceed' : 'exceeds'} the safe maximum of ` +
        `${Z_HOME_MAX_SAFE_MM}mm. This may indicate an incorrect Z position ` +
        `after an alarm or power reset.<br><br>` +
        `Movement is still allowed for maintenance purposes (e.g. to release the ` +
        `Z-axis screws).<br><br>Do you want to proceed?`,
        (response) => {
          if (response === "yes") {
            zHomeWarningAcknowledged = true;
            zHomeLastAcknowledgedResultZ = resultingZMm;
            callback();
          }
        }
      );
      return;
    }
  } else {
    // Resulting Z is within safe range - clear acknowledgment so any future
    // high-Z movement triggers a new warning
    zHomeWarningAcknowledged = false;
    zHomeLastAcknowledgedResultZ = null;
  }
  callback();
};

/** Check the parameters used by jog and move commands,
 * and return them as a composite string */
const checkParams = (params = {}) => {
  if (!Object.keys(params).length) {
    addMessage("Could not perform Jog. No jog parameters supplied. Programmer error.");
    return "";
  }

  if (!("Z" in params) && !checkHomed()) {
    addMessage("Could not perform Jog. Belt lengths are unknown.");
    return "";
  }

  const s = [];
  for (key in params) {
    s.push(`${key}${params[key]}`);
  }
  return s.join("");
}

// Belt lengths and motor-current dials in the status section: refreshed on every machine.js
// state update (each status report). Lengths are machine values, always in mm (the heading says
// so); "unknown" when the machine reports it doesn't know a belt's length; "-" before any
// report. The dials use the Debug tab's scale and colours (debugging.js); the mA value is in
// the dial's tooltip.
const BELT_ARMS = ["tl", "tr", "bl", "br"];
const BELT_DIAL_CIRCUMFERENCE = 2 * Math.PI * 9; // r = 9 in the 24x24 dial
const updateBeltLengths = (s) => {
  for (const arm of BELT_ARMS) {
    const el = document.getElementById(`belt-length-${arm}`);
    if (!el) {
      return; // tab not loaded yet
    }
    const mm = s.belts ? s.belts[arm] : undefined;
    const unknown = mm === null;
    el.textContent = unknown ? "unknown" : Number.isFinite(mm) ? mm.toFixed(1) : "-";
    el.classList.toggle("belt-length-unknown", unknown);

    const dial = document.getElementById(`belt-current-${arm}`);
    const arc = dial ? dial.querySelector(".belt-current-dial-arc") : null;
    const adc = s.motorCurrent ? s.motorCurrent[arm] : undefined;
    if (arc && Number.isFinite(adc)) {
      const mA = convertAdcToMilliamps(adc);
      const percentage = Math.min((mA / MAX_CURRENT) * 100, 100);
      arc.style.strokeDashoffset = BELT_DIAL_CIRCUMFERENCE * (1 - percentage / 100);
      arc.style.stroke = currentGaugeColor(percentage);
      dial.setAttribute("title", `${arm.toUpperCase()} motor: ${Math.round(mA)} mA`);
    } else if (dial) {
      dial.setAttribute("title", `${arm.toUpperCase()} motor: no current reading (needs current firmware)`);
    }
  }
};
if (typeof machine !== "undefined") {
  machine.on("state", updateBeltLengths);
}

// After a job ends early the firmware reports it (STOPPED), and the job row becomes
// [Resume from line N] [Stop] [Discard stopped job]. N starts at the stopped line; the user
// can change it, e.g. to repeat a few lines before the problem.
let stoppedJobShown = null; // "line,file" of the record the line box was filled from
const showStoppedJob = (s) => {
  const resume = id("tablettab_gcode_resume");
  const discard = id("tablettab_gcode_discard");
  const play = id("tablettab_gcode_play");
  const status = id("systemStatus");
  if (!resume || !discard || !play || !status) {
    return;
  }
  const showing = !!s.stopped && !s.job && s.grbl !== "Run" && s.grbl !== "Hold";
  const key = s.stopped ? `${s.stopped.line},${s.stopped.file}` : null;
  if (s.stopped && key !== stoppedJobShown) {
    id("tablettab_resume_line").value = s.stopped.line; // a new record; keep edits to the same one
  }
  stoppedJobShown = key;
  const display = (el, on) => {
    const want = on ? "" : "none";
    if (el.style.display !== want) {
      el.style.display = want;
    }
  };
  // In Alarm the status (showing Alarm) keeps its place, because clicking it clears the alarm:
  // [Resume from line N] [Stop] [Alarm]. Discard comes back once the alarm is cleared.
  const alarmed = s.grbl === "Alarm";
  display(play, !showing);
  display(status, !showing || alarmed);
  display(resume, showing);
  display(discard, showing && !alarmed);
};
if (typeof machine !== "undefined") {
  machine.on("state", showStoppedJob);
}

const tabletResumeClick = (event) => {
  const stepButton = event.target.closest && event.target.closest(".job-resume-steps button");
  if (stepButton) {
    const input = id("tablettab_resume_line");
    const next = (Number(input.value) || 0) + Number(stepButton.dataset.step);
    input.value = Math.max(1, next);
    return;
  }
  if (event.target.closest && event.target.closest(".job-resume-line")) {
    return; // a tap in the line box, not on the button
  }
  const stopped = machine.state.stopped;
  if (!stopped) {
    return;
  }
  const line = Number(id("tablettab_resume_line").value);
  if (!Number.isInteger(line) || line < 1) {
    alertdlg("Resume", "Enter a line number from 1.");
    return;
  }
  if (!confirm(`Resume ${stopped.file} from line ${line}?\n\nThe machine raises Z, starts the spindle if the job had it on, moves to where line ${line} starts and lowers Z to it.`)) {
    return;
  }
  runButtonAction(id("tablettab_gcode_resume"), `Resume ${stopped.file} from line ${line}`, () => machine.resumeFile(stopped.file, line));
};

// Picking another file in the job selector drops a stopped job, so its Resume button can't then
// start partway into a file the user has moved on from. Picking the same file keeps it.
const samePath = (a, b) => a.replace(/^\/+/, "") === b.replace(/^\/+/, "");
const discardStoppedForOtherFile = (path) => {
  const stopped = typeof machine !== "undefined" ? machine.state.stopped : null;
  if (!stopped || samePath(stopped.file, path)) {
    return;
  }
  addMessage(`Discarding the stopped job (${stopped.file}): another file was selected`);
  machine.discardStopped().catch((err) => addMessage(`Discard stopped job failed: ${err.detail ?? err.reason}`));
};

if (typeof globalThis !== "undefined") {
  globalThis.__tabletStoppedTestApi = { samePath };
}

const tabletDiscardClick = () =>
  runButtonAction(id("tablettab_gcode_discard"), "Discard stopped job", machine.discardStopped);

/** {X: 10, Y: -2} in display units → {x: 10, y: -2} in mm, for machine actions */
const toMachineMm = (params) => {
  const mm = {};
  for (const [axis, value] of Object.entries(params)) {
    mm[axis.toLowerCase()] = fromDisplayUnitsToMm(Number(value));
  }
  return mm;
};

/** Describe a machine action failure in the message box (a Stop needs no message). */
const reportMachineFailure = (label) => (err) => {
  if (err.reason !== "reset") {
    addMessage(`${label} failed: ${err.detail ?? err.reason ?? err.message}`);
  }
};

/** Start a machine action from a click: failures, including bad arguments, go to the message box. */
const startMachineAction = (label, start) => {
  try {
    start().catch(reportMachineFailure(label));
  } catch (err) {
    reportMachineFailure(label)(err);
  }
};

/** Jog by {X, Y, Z} in display units, at the jog feed rate for the axis (controls.js). */
const jog = (params = {}) => {
  if (!checkParams(params)) {
    return; // no axes, or X/Y with unknown belt lengths (checkParams told the user)
  }
  const delta = toMachineMm(params);
  const feed = JogFeedrate(Object.keys(params)[0]); // mm/min
  addMessage(`Jog ${Object.entries(delta).map(([a, v]) => `${a.toUpperCase()}${Number(v.toFixed(3))}`).join(" ")} mm`);
  startMachineAction("Jog", () => machine.jog(delta, { feed }));
};

/** Rapid move to {X, Y, Z} in display units, in work coordinates. */
const move = (params = {}) => {
  if (!checkParams(params)) {
    return;
  }
  startMachineAction("Move", () => machine.moveTo(toMachineMm(params)));
};

/** Perform jog or move commands based on the supplied command */
const getMoveDistance = (isZMove, options = {}) => {
  if (options.distance !== undefined) {
    return options.distance;
  }

  return isZMove
    ? Number(getText('disZ')) || 0
    : Number(getText('disM')) || 0;
}

const sendMove = (cmd, options = {}) => {
  tabletClick();

  const distance = getMoveDistance(cmd.includes('Z'), options);

  // Convert a display-unit jog distance to mm for the safety threshold check.
  // MPOS is always in mm; jog distances match the current display unit (mm or inch).
  // Current machine Z and work-coordinate origin Z (both always in mm from firmware).
  // Null when position data has not yet arrived from the firmware.
  const machineZ  = MPOS && MPOS.length >= 3 ? MPOS[2] : null;
  const workZeroZ = WCO  && WCO.length  >= 3 ? WCO[2]  : null;

  // For commands that move Z to a specific work-coordinate target, compute the
  // expected change in machine Z (positive = rising).  When position data is
  // unavailable fall back to 0; checkZHomeAndProceed handles null MPOS separately.
  const deltaToWorkOriginZ = (machineZ !== null && workZeroZ !== null)
    ? workZeroZ - machineZ : 0;
  // Z_TOP moves to work Z=70; machine Z target = workZeroZ + 70.
  const deltaToZTop = (machineZ !== null && workZeroZ !== null)
    ? (workZeroZ + 70) - machineZ : 0;

  // Map each command to [action, zDeltaMm].
  // zDeltaMm = expected machine-Z change in mm:
  //   > 0  → rising  (check if result would exceed upper limit or Z home)
  //   = 0  → no Z change; check whether current machine Z already exceeds a limit
  //   < 0  → lowering (check if result would go below Z machine minimum)
  const jogMoveFnList = {
    G28:    [() => sendCommand('G28'),                         0],
    G30:    [() => sendCommand('G30'),                         0],
    X0Y0Z0: [() => move({ X: 0, Y: 0, Z: 0 }),  deltaToWorkOriginZ],
    X0:     [() => move({ X: 0 }),                             0],
    Y0:     [() => move({ Y: 0 }),                             0],
    Z0:     [() => move({ Z: 0 }),               deltaToWorkOriginZ],
    'X-Y+': [() => jog({ X: -distance, Y:  distance }),        0],
    'X+Y+': [() => jog({ X:  distance, Y:  distance }),        0],
    'X-Y-': [() => jog({ X: -distance, Y: -distance }),        0],
    'X+Y-': [() => jog({ X:  distance, Y: -distance }),        0],
    'X-':   [() => jog({ X: -distance }),                      0],
    'X+':   [() => jog({ X:  distance }),                      0],
    'Y-':   [() => jog({ Y: -distance }),                      0],
    'Y+':   [() => jog({ Y:  distance }),                      0],
    'Z-':   [() => jog({ Z: -distance }),   -fromDisplayUnitsToMm(distance)],
    'Z+':   [() => jog({ Z:  distance }),    fromDisplayUnitsToMm(distance)],
    'Z_TOP':[() => move({ Z: 70 }),                  deltaToZTop],
  };

  if (cmd in jogMoveFnList) {
    const [action, zDeltaMm] = jogMoveFnList[cmd];
    checkZHomeAndProceed(action, zDeltaMm);
  } else {
    addMessage(`Invalid jog/move command: ${cmd}`);
  }
}

const moveHome = () => {
  tabletClick();
  // machine.moveTo refuses X/Y until belt lengths are known; runButtonAction shows why.
  checkZHomeAndProceed(() => {
    runButtonAction(
      id("tablettab_move_to_xy_home"),
      "Move XY to Home",
      () => machine.moveTo({ x: 0, y: 0 })
    );
  });
}

// Allowed in any Maslow state, like a Z jog: machine.moveTo only refuses X/Y without belt lengths.
const moveZHome = () => {
  tabletClick();
  const go = () => runButtonAction(
    id("tablettab_move_to_z_home"),
    "Move Z to Home",
    () => machine.moveTo({ z: 0 })
  );

  // Z home is the work Z origin, at machine Z = WCO[2]. Only warn if that is below the machine minimum.
  const machineZ = MPOS && MPOS.length >= 3 ? MPOS[2] : null;
  const workZeroZ = WCO && WCO.length >= 3 ? WCO[2] : null;
  if (machineZ !== null && workZeroZ !== null && workZeroZ < Z_HOME_MIN_SAFE_MM) {
    checkZHomeAndProceed(go, workZeroZ - machineZ);
  } else {
    go();
  }
}

function saveSerialMessages() {
  // save off the serial messages
  const msgs = getValue('messages') || "";
  const link = document.createElement('a');
  link.setAttribute('href', `data:text/plain;charset=utf-8,${encodeURI(msgs)}`);
  link.setAttribute('download', "Maslow-serial.log");
  document.body.appendChild(link);
  link.click();
  document.body.removeChild(link);
}

/** Loaded Values of the maslow config, this can be a const because we only change the fields within it */
const loaded_values = {};
/** Work with the maslow config loaded values.
 * If `fieldName` is undefined, or `value` is undefined and `fieldname` is not in the values, then return the values we have.
 * If `value` is undefined, but `fieldname` exists, just return the value for `fieldname`
 * Otherwise set `fieldname` to the `value` and return it
 */
const loadedValues = (fieldName, value) => {
  if (typeof fieldName === "undefined") {
    return loaded_values;
  }
  if (typeof value === "undefined") {
    return !(fieldName in loaded_values)
      ? loaded_values
      : loaded_values[fieldName];
  }
  loaded_values[fieldName] = value;
  return loaded_values[fieldName];
};

function tabletShowMessage(msg, collecting) {
  if (collecting || !msg) {
    return;
  }
  if (valueStartsWith(msg, ["<", "ok", "\n", "\r"])) {
    return;
  }

  if (maslowInfoMsgHandling(msg)) {
    return;
  }

  if (valueStartsWith(msg, ["[GC"])) {
    return;
  }

  let errMsg = "";

  // Hide kinematics commands from the user log.  Capture fixedZ first because it controls
  // whether reported Z positions are meaningful enough to warrant safety warnings.
  if (valueStartsWith(msg, ["$/kinematics"])) {
    const fixedZPrefix = "$/kinematics/MaslowKinematics/fixedZ=";
    if (msg.startsWith(fixedZPrefix)) {
      fixedZEnabled = ["true", "1"].includes(msg.substring(fixedZPrefix.length).trim().toLowerCase());
      fixedZSettingLoaded = true;
      if (!fixedZEnabled && !startupZCheckDone && WCO && MPOS && MPOS.length >= 3) {
        startupZCheckDone = true;
        checkZHomeAndProceed(() => {}, 0);
      }
    }
    return; //We don't want to display these messages
  }

  //These are used for populating the Maslow configuration popup
  if (valueStartsWith(msg, ["$/Maslow_", "$/maslow_"])) {
    errMsg = maslowMsgHandling(msg.substring(9));
    return; //We don't want to display these messages
  }

  // Filter out motor current messages from console display (they're still processed for debugging)
  if (/\[MSG:INFO:\s*TLC:\s*[\d.]+\s*TRC:\s*[\d.]+\s*BLC:\s*[\d.]+\s*BRC:\s*[\d.]+\]/.test(msg)) {
    return; //We don't want to display these messages
  }

  addMessage(`${maslowErrorMsgHandling(msg) || msg}`);
}

function tabletShowResponse(response) { }

// Clear an alarm from the status button (it shows Alarm) or the GRBL panel's clear button. After
// an emergency stop the firmware has already left Ready to Cut, so the action button then offers
// Apply Tension, which checks the belts before the job can be resumed.
const clearAlarmFrom = (button) => runButtonAction(button, "Clear Alarm", () => machine.clearAlarm());

function clearAlarm() {
  if (typeof machineAlarmed === 'function' && machineAlarmed()) {
    clearAlarmFrom(id('systemStatus'))
  }
}

function setJogSelector(units) {
  let buttonDistances = [];
  let menuDistances = [];
  let selected = 0;
  if (units === "G20") {
    // Inches
    buttonDistances = [0.001, 0.01, 0.1, 1, 0.003, 0.03, 0.3, 3, 0.005, 0.05, 0.5, 5];
    menuDistances = [0.00025, 0.0005, 0.001, 0.003, 0.005, 0.01, 0.03, 0.05, 0.1, 0.3, 0.5, 1, 3, 5, 10, 30];
    selected = "1";
  } else {
    // millimeters
    buttonDistances = [0.1, 1, 10, 100, 0.3, 3, 30, 300, 0.5, 5, 50, 500];
    menuDistances = [0.005, 0.01, 0.03, 0.05, 0.1, 0.3, 0.5, 1, 3, 5, 10, 30, 50, 100, 300, 500, 1000];
    selected = "10";
  }
  // const buttonNames = [
  //   'jog00',
  //   'jog01',
  //   'jog02',
  //   'jog03',
  //   'jog10',
  //   'jog11',
  //   'jog12',
  //   'jog13',
  //   'jog20',
  //   'jog21',
  //   'jog22',
  //   'jog23',
  // ]
  //buttonNames.forEach( function(n, i) { setHTML(n, buttonDistances[i]); } );

  // var selector = id('jog-distance');
  // selector.length = 0;
  // selector.innerText = null;
  // menuDistances.forEach(function(v) {
  //     var option = document.createElement("option");
  //     option.textContent=v;
  //     option.selected = (v == selected);
  //     selector.appendChild(option);
  // });
}
function removeJogDistance(option, oldIndex) {
  //selector = id('jog-distance');
  //selector.removeChild(option);
  //selector.selectedIndex = oldIndex;
}
function addJogDistance(distance) {
  //selector = id('jog-distance');
  //var option = document.createElement("option");
  //option.textContent=distance;
  //option.selected = true;
  //return selector.appendChild(option);
}

var runTime = 0

function setButton(name, isEnabled, color, text) {
  const button = id(name);
  if (!button) {
    return;
  }
  button.disabled = !isEnabled;
  button.style.backgroundColor = color;
  button.innerText = text;
}

var playButtonHandler
function setPlayButton(isEnabled, color, text, click) {
  setButton('playBtn', isEnabled, color, text);
  playButtonHandler = click;
  // Update the parent div's background and redraw the canvas 2D content so the
  // visual state accurately reflects the intended button state.  CSS backgroundColor
  // on the canvas alone has no effect when the canvas has an opaque 2D fill.
  const playDiv = id('tablettab_gcode_play');
  const canvas = id('playBtn');
  if (canvas && canvas.getContext) {
    if (playDiv) {
      playDiv.style.backgroundColor = color;
    }
    const ctx = canvas.getContext('2d');
    if (ctx) {
      // canvas.width/height default to 300x150 per the HTML canvas spec
      const w = canvas.width || 300;
      const h = canvas.height || 150;
      ctx.clearRect(0, 0, w, h); // Make canvas transparent so div color shows through
      if (color !== gray && !jobStarting) {
        // Draw a centered white triangle to indicate an actionable state
        const centerX = w / 2;
        const centerY = h / 2;
        const size = Math.min(w, h) * 0.3;
        ctx.beginPath();
        ctx.strokeStyle = 'white';
        ctx.fillStyle = 'white';
        ctx.lineWidth = 1;
        ctx.lineCap = 'butt';
        ctx.lineJoin = 'miter';
        ctx.moveTo(centerX - size/2, centerY - size/2);
        ctx.lineTo(centerX - size/2, centerY + size/2);
        ctx.lineTo(centerX + size/2, centerY);
        ctx.closePath();
        ctx.fill();
        ctx.stroke();
      }
    }
  }
}
function doPlayButton() {
  if (playButtonHandler) {
    playButtonHandler()
  }
}

// var pauseButtonHandler
// function setPauseButton(isEnabled, color, text, click) {
//   setButton('pauseBtn', isEnabled, color, text);
//   pauseButtonHandler = click
// }
// function doPauseButton() {
//   if (pauseButtonHandler) {
//     pauseButtonHandler()
//   }
// }

const green = "#86f686";
const red = "#f64646";
const gray = "#f6f6f6";
const orange = "#ff9500";
const stopRed = "#ce654c";

// What the Start button shows. A job counts as running for as long as the firmware reports it
// (the SD field), not only while the machine is in Run: it is Idle for a moment whenever the
// planner runs dry (a dwell, a spindle spin-up, a slow SD read), and the button must not come
// back then. Every connection gets the same status report, so every tab agrees.
//   starting: this tab sent Start and the machine hasn't moved yet. The job shows in the report
//   as soon as the file is open, but a spindle spin-up or dwell at the top of the file can keep
//   it Idle for seconds after that; the spinner stays until the first move (Run or Hold).
const jobHasMoved = (s) => s.grbl === "Run" || s.grbl === "Hold";
const jobIsRunning = (s) => !!s.job || s.grbl === "Run" || s.grbl === "Hold";
const shouldShowJobBounds = (s, { ready, loaded, hasBounds }) =>
  ready && loaded && !jobIsRunning(s) && hasBounds;
const playButtonMode = (s, { loaded, starting }) => {
  if (starting) {
    return "starting";
  }
  if (s.grbl === "Hold") {
    return "resume";
  }
  if (jobIsRunning(s)) {
    return "running";
  }
  if (s.grbl === "Idle" && loaded && s.maslow === MASLOW_STATE_READY_TO_CUT) {
    return "ready";
  }
  return "off";
};

let jobStarting = false;

if (typeof globalThis !== "undefined") {
  globalThis.__tabletJobTestApi = { playButtonMode, jobHasMoved, jobIsRunning, shouldShowJobBounds };
}

let boundsJobRunning = typeof machine !== "undefined" && jobIsRunning(machine.state);
if (typeof machine !== "undefined") {
  machine.on("state", (s) => {
    const isRunning = jobIsRunning(s);
    if (isRunning !== boundsJobRunning) {
      boundsJobRunning = isRunning;
      if (typeof updateJobBoundsDisplay === "function") {
        updateJobBoundsDisplay();
      }
    }
  });
}

function setRunControls() {
  const s = typeof machine !== "undefined" ? machine.state : {};
  const mode = playButtonMode(s, { loaded: gCodeLoaded, starting: jobStarting });
  const playDiv = id("tablettab_gcode_play");
  if (playDiv) {
    playDiv.classList.toggle("machine-action-busy", mode === "starting");
  }
  switch (mode) {
    case "starting":
      setPlayButton(false, gray, 'Start', null) // grey, as while running, plus the spinner
      break
    case "resume":
      setPlayButton(true, green, 'Resume', resumeGCode)
      break
    case "ready":
      setPlayButton(true, green, 'Start', runGCode)
      break
    default:
      setPlayButton(false, gray, 'Start', null)
      break
  }
}

var grblReportingUnits = 0
var startTime = 0

var spindleDirection = ''
var spindleSpeed = ''

function stopAndRecover() {
  stopGCode()
  // To stop GRBL you send a reset character, which causes some modes
  // be reset to their default values.  In particular, it sets G21 mode,
  // which affects the coordinate display and the jog distances.
  requestModes()
}

var oldCannotClick = null

function scaleUnits(target) {
  //Scale the units to move when jogging down or up by 25.4 to keep them reasonable
  const distanceElement = id(target);
  const currentValue = Number(distanceElement.innerText);

  if (!Number.isNaN(currentValue)) {
    // When converting to inches, round to 3 decimal places for display
    if (gCodeModal.units == 'G20') {
      distanceElement.innerText = (currentValue / 25.4).toFixed(3);
    } else {
      // When converting to mm, round to 2 decimal places for display
      distanceElement.innerText = (currentValue * 25.4).toFixed(2);
    }
  } else {
    console.error('Invalid number in disM element');
  }
}

function tabletUpdateModal() {
  const newUnits = gCodeModal.units === "G21" ? "mm" : "Inch";
  const isInch = gCodeModal.units === "G20";
  id("tablettab_toggle_units").style.backgroundColor = isInch ? "#e6c800" : "#f2f0e4";

  if (getValue("tablettab_toggle_units") === newUnits) {
    return;
  }

  setText("tablettab_toggle_units", newUnits);
  setJogSelector(gCodeModal.units);
  scaleUnits("disM");
  scaleUnits("disZ");
}

function tabletGrblState(grbl, response) {
  // tabletShowResponse(response)
  const stateName = grbl.stateName;

  // Unit conversion factor - depends on both $13 setting and parser units
  let factor = 1.0;

  //  spindleSpeed = grbl.spindleSpeed;
  //  spindleDirection = grbl.spindle;
  //
  //  feedOverride = OVR.feed/100.0;
  //  rapidOverride = OVR.rapid/100.0;
  //  spindleOverride = OVR.spindle/100.0;

  const mmPerInch = 25.4;
  switch (gCodeModal.units) {
    case 'G20':
      factor = grblReportingUnits === 0 ? 1 / mmPerInch : 1.0
      break
    case 'G21':
      factor = grblReportingUnits === 0 ? 1.0 : mmPerInch
      break
  }

  const cannotClick = stateName === 'Run' || stateName === 'Hold'
  // Recompute the layout only when the state changes
  if (oldCannotClick !== cannotClick) {
    setDisabled('.dropdown-toggle', cannotClick)
    setDisabled('.axis-position .position', cannotClick)
    setDisabled('.axis-position .form-control', cannotClick)
    setDisabled('.axis-position .btn', cannotClick)
    setDisabled('.axis-position .position', cannotClick)
    // if (!cannotClick) {
    //     contractVisualizer();
    // }
  }
  oldCannotClick = cannotClick

  tabletUpdateModal()

  // When a stop was requested and the machine is now Idle or Alarm, cancel
  // further retries.  Idle = normal stop; Alarm = stop triggered an alarm
  // (e.g. watchdog fired mid-stop).  Either way the machine is no longer
  // running, so continuing to send $STOP would be harmful.
  if (_stopPending && (stateName === 'Idle' || stateName === 'Alarm')) {
    setStopPending(false);
    sendCommand('$MINFO'); // refresh Maslow status; its reply also resets the stop buttons
  }

  // The job row follows the job, not the momentary state (Idle between moves mid-job)
  setRunControls()

  if (grbl.spindleDirection) {
    switch (grbl.spindleDirection) {
      case "M3": spindleDirection = "CW"; break;
      case "M4": spindleDirection = "CCW"; break;
      case "M5": spindleDirection = "Off"; break;
      default: spindleDirection = ""; break;
    }
  }

  //setText('spindle-direction', spindleDirection);

  spindleSpeed = grbl.spindleSpeed ? Number(grbl.spindleSpeed) : "";
  //setText('spindle-speed', spindleSpeed);
  if (Number.isFinite(grbl.spindleSpeed)) {
    tabletShowSpindleState(grbl.spindleSpeed > 0);
  }

  const now = new Date();
  //setText('time-of-day', now.getHours() + ':' + String(now.getMinutes()).padStart(2, '0'));
  if (stateName === 'Run') {
    let elapsed = now.getTime() - startTime;
    if (elapsed < 0) {
      elapsed = 0;
    }
    let seconds = Math.floor(elapsed / 1000);
    const minutes = Math.floor(seconds / 60);
    seconds = seconds % 60;
    if (seconds < 10) {
      seconds = `0${seconds}`;
    };
    runTime = `${minutes}:${seconds}`;
  } else {
    startTime = now.getTime();
  }

  //setText('runtime', runTime);

  //setText('wpos-label', gCodeModal.wcs);
  const distanceText = gCodeModal.distance === 'G90' ? gCodeModal.distance : `<div style='color:red'>${gCodeModal.distance}</div>`;
  //setHTML('distance', distanceText);

  let stateText = '';
  if (stateName === 'Run') {
    const rateNumber = gCodeModal.units === 'G21'
      ? Number(grbl.feedrate).toFixed(0)
      : Number(grbl.feedrate / 25.4).toFixed(2)

    const rateText = rateNumber + (gCodeModal.units === 'G21' ? ' mm/min' : ' in/min')

    stateText = `${rateText} ${spindleSpeed} ${spindleDirection}`;
  } else {
    // var stateText = errorText == 'Error' ? "Error: " + errorMessage : stateName;
    stateText = stateName;
  }
  //setText('active-state', stateText);

  // var modeText = `${gCodeModal.distance} ${gCodeModal.wcs} ${gCodeModal.units} T${gCodeModal.tool} F${gCodeModal.feedrate} S${gCodeModal.spindle}`;

  if (grbl.sdLineNumber && ["Run", "Hold"].includes(stateName)) {
    if (gCodeDisplayable) {
      scrollToLine(grbl.sdLineNumber);
    }
  }
  // Always update tool position, even without GCode loaded
  tpDisplayer().reDrawTool(gCodeModal, arrayToXYZ(WPOS));

  const digits = gCodeModal.units === 'G20' ? 4 : 2;

  updatePositionDisplay(WPOS, MPOS, factor, digits);

  // On the first status update that has both WCO and MPOS data, proactively
  // show the Z safety popup if machine Z is already above the safe threshold.
  // This catches a corrupted Z position before the user touches any button.
  // WCO availability is used as the signal that full position data has arrived.
  if (!startupZCheckDone && fixedZSettingLoaded && WCO && MPOS && MPOS.length >= 3) {
    startupZCheckDone = true;
    checkZHomeAndProceed(() => {}, 0);
  }
}

const updatePositionDisplay = (wpos, mpos, factor, digits) => {
  ["x", "y", "z"].forEach((axis, index) => {
    if (wpos) {
      setTextContent(`wpos-${axis}`, Number(wpos[index] * factor).toFixed(digits));
    }
    if (mpos) {
      setTextContent(`mpos-${axis}`, Number(mpos[index] * factor).toFixed(digits));
    }
  });
};

globalThis.__tabletPositionTestApi = { updatePositionDisplay };

let gCodeFilename = '';

// Flag to prevent concurrent GCode state restoration attempts
let restoringGCodeState = false;

// GCode state persistence functions
const saveGCodeState = () => {
  if (gCodeFilename && gCodeLoaded) {
    store_localdata('gCodeFilename', gCodeFilename);
    store_localdata('gCodeLoaded', 'true');
    console.log(`GCode state saved: ${gCodeFilename}`);
  }
  // Note: We don't automatically clear state here if conditions aren't met
  // State should only be cleared explicitly via clearGCodeState()
};

const clearGCodeState = () => {
  delete_localdata('gCodeFilename');
  delete_localdata('gCodeLoaded');
  console.log('GCode state cleared');
};

const restoreGCodeState = () => {
  // Prevent concurrent restoration attempts
  if (restoringGCodeState) {
    console.log('GCode restoration already in progress, skipping');
    return;
  }

  const savedFilename = get_localdata('gCodeFilename');
  const savedLoaded = get_localdata('gCodeLoaded');

  if (savedFilename && savedLoaded === 'true') {
    console.log(`Restoring GCode state: ${savedFilename}`);
    restoringGCodeState = true;

    // Check if the file still exists by trying to load it
    // Note: encodeURIComponent encodes the entire SD path, matching the pattern used in
    // tabletLoadGCodeFile (lines 1105, 1130) for consistency with existing code
    fetch(encodeURIComponent(`SD${savedFilename}`), { method: 'HEAD' })
      .then((response) => {
        if (response.ok) {
          // File exists, load it
          const contentLength = response.headers.get('Content-Length');
          const size = contentLength ? parseInt(contentLength, 10) : 0;
          tabletLoadGCodeFile(savedFilename, size);
        } else {
          // File doesn't exist anymore, clear state
          console.log('Saved GCode file no longer exists, clearing state');
          clearGCodeState();
        }
      })
      .catch((error) => {
        console.log('Error checking GCode file, clearing state:', error);
        clearGCodeState();
      })
      .finally(() => {
        restoringGCodeState = false;
      });
  }
};

const tabletDOMActivate = () => {
  fullscreenIfMobile();
  setBottomHeight();
  // Restore GCode state when tablet tab is activated
  // This handles the case where the page was loaded but user navigates to tablet tab later
  // Only attempt restoration if no file is currently loaded and not already restoring
  if (!gCodeFilename && !restoringGCodeState) {
    // Delay is needed to ensure file list has been populated by files_refreshFiles()
    setTimeout(() => {
      // Check again after delay in case state changed
      if (!gCodeFilename) {
        restoreGCodeState();
      }
    }, FILE_LIST_LOAD_DELAY_MS);
  }
}

// Button event handlers - First Row
const Z_JOG_UP = "Z+";
const Z_JOG_DOWN = "Z-";

const tabletMoveZUp = () => sendMove(Z_JOG_UP);
const tabletMoveTopLeft = () => sendMove("X-Y+");
const tabletMoveTop = () => sendMove("Y+");
const tabletMoveTopRight = () => sendMove("X+Y+");
const tabletCalibrationOpen = () => {
  loadCornerValues();
  openModal("calibration-popup");
}
// Button event handlers - Second Row
const tabletMoveLeft = () => sendMove("X-");
const tabletMoveRight = () => sendMove("X+");
// Button event handlers - Third Row
const tabletMoveZDown = () => sendMove(Z_JOG_DOWN);
const tabletMoveBottomLeft = () => sendMove("X-Y-");
const tabletMoveBottom = () => sendMove("Y-");
const tabletMoveBottomRight = () => sendMove("X+Y-");
// Button event handlers - Fourth Row
const Z_STOP_INFO_TEXT =
  "z-stop is the lowest z position the machine can physically reach. " + 
  "<br><br>To change Z-stop, jog the z axis as low as possible, then Options &gt; Set Z-Stop";

/** Explain the z-stop (the "z-stop" links in the Set Z Home popup). */
const showZStopInfo = (event) => {
  event.preventDefault();
  alertdlg("Z-Stop", Z_STOP_INFO_TEXT);
}

const formatZMm = (mm) => Number.isFinite(mm) ? mm.toFixed(3) : "?";

/**
 * Check a new Z home from the Set Z Home popup. It is machine Z in mm, which $SETZSTOP sets
 * to 0 at the z-stop, so it is also the height above the z-stop. Returns {zHome} or {error}.
 * The Mini's spindle board has its own Z range, so there it only has to be a number.
 */
const checkZHome = (rawValue, mini = false) => {
  const zHome = parseNumericInput(rawValue);
  if (!Number.isFinite(zHome)) {
    return { error: "Enter the Z home in mm." };
  }
  if (!mini && zHome < Z_HOME_MIN_SAFE_MM) {
    return {
      error: `Z home can't be below the z-stop: ${formatZMm(zHome)} mm is ${formatZMm(-zHome)} mm under it, ` +
        "where the machine can't reach.",
    };
  }
  if (!mini && zHome > Z_HOME_MAX_SAFE_MM) {
    return { error: `Z home can't be more than ${Z_HOME_MAX_SAFE_MM} mm above the z-stop.` };
  }
  return { zHome };
}

if (typeof globalThis !== "undefined") {
  globalThis.__tabletZHomeTestApi = { checkZHome };
}

const closeSetZHomePopup = () => hideModal("set-z-home-popup");

/**
 * The Z typed in the Set Z Home popup is relative to the current Z home (the Z readout), so
 * add the current home's machine Z to get the new home in machine Z (mm above the z-stop).
 */
const typedZHomeMachineZ = () => {
  const { wco } = machine.state;
  return wco ? wco.z + parseNumericInput(id("setHomeZ")?.value) : NaN;
}

/** Show the typed Z as mm above the z-stop, in red when it can't be used. */
const updateSetZHomeAbove = () => {
  const above = id("setHomeZAbove");
  if (!above) {
    return;
  }
  const zHome = typedZHomeMachineZ();
  above.textContent = formatZMm(zHome);
  above.parentElement.classList.toggle("set-z-home-invalid", !!checkZHome(zHome, maslowIsMini()).error);
}

const openSetZHomePopup = () => {
  tabletClick();
  const { mpos, wco } = machine.state;
  const zInput = id("setHomeZ");
  if (zInput) {
    // Pre-fill with the current Z, so Set Home without changes puts Z home here.
    zInput.value = mpos && wco ? formatZMm(mpos.z - wco.z) : "";
  }
  setTextContent("currentZHomeValue", formatZMm(wco ? wco.z : NaN));
  updateSetZHomeAbove();
  openModal("set-z-home-popup");
  scheduleCallback(() => {
    zInput?.focus();
    zInput?.select();
  }, 0);
}

const confirmSetZHome = () => {
  const { zHome, error } = checkZHome(typedZHomeMachineZ(), maslowIsMini());
  if (error) {
    alertdlg("Set Z Home", error);
    return;
  }
  closeSetZHomePopup();
  startMachineAction("Set Z home", () =>
    machine.setWorkZero({ z: zHome }).then(() => {
      addMessage(`Z home set ${formatZMm(zHome)} mm above the z-stop`);
      refreshGcode();
    }));
}
// Button event handlers - Fifth Row - nothing special here, move on

// Send a command line over the WebSocket (wscommands.js), bypassing PAGEID routing and
// keeping it in order with everything else sent there.
// Returns true if the command was sent, false if the WebSocket is not open.
const sendViaWS = (cmd) => wsCommands.send(cmd);

// True when a stop has been requested but not yet confirmed delivered.
// onWSOpenCallback sends $STOP on every WebSocket (re)connect while this
// flag is set, so the command reaches the firmware before any auto-reports
// start flowing.
let _stopPending = false;

// Called from ws_source.onopen (socket.js) on every WebSocket (re)connect.
// Does NOT clear _stopPending — tabletGrblState clears it once the firmware
// confirms the machine is no longer running (stateName === 'Idle').
const onWSOpenCallback = () => {
  // [ESP800] has been read by now, so the board is known
  tabletShowBoardControls();

  // Reset startup Z check so the safety popup re-fires if machine Z is unsafe
  // after a reconnect or firmware restart.
  startupZCheckDone = false;
  fixedZSettingLoaded = false;
  fixedZEnabled = false;
  // Reset Z safety acknowledgment state so warnings re-fire after reconnect.
  zHomeWarningAcknowledged = false;
  zHomeLastAcknowledgedResultZ = null;
  zLowWarningAcknowledged = false;
  zLowLastAcknowledgedResultZ = null;
  if (_stopPending) {
    machine.stop().catch((err) => console.warn("Pending stop on connect failed:", err.detail ?? err.reason));
  }
  requestMachineState();
  _wsOpenedBefore = true;
};

let _wsOpenedBefore = false;

// Everything the UI needs to know about the machine, asked for on every new socket. Each socket
// is a new firmware channel, so per-channel settings (auto-report) start off again, and log
// lines sent while we were disconnected were missed. (The Maslow state needs no query: it is in
// every status report.)
const requestMachineState = () => {
  // Auto-report is per channel. Turn it back on unless the user picked polling or none.
  if (!_wsOpenedBefore || reportType === 'auto') {
    tryAutoReport();
  }
  SendRealtimeCmd(0x3f); // ? : current state and position now
  if (!_wsOpenedBefore) {
    SendPrinterCommand("$SS"); // startup log into the serial monitor, once per page load
  }
  SendPrinterCommand("$MINFO");
  requestModes();
  loadFixedZSetting();
  checkEncoderTeeth();
  loadCornerValues();
  if (typeof loadParkSettings === 'function') {
    loadParkSettings();
  }
};

// Stop button: machine.stop() ends running machine actions, then wsCommands.stop() sends 0x18 (soft reset: halts at once in any state, ends any
// job) and then $STOP (saves positions; Z stays where it stopped). _stopPending stays set until the
// firmware reports Idle or Alarm (tabletGrblState), so a stop sent while the socket was down
// is sent again on reconnect (onWSOpenCallback). It expires after STOP_PENDING_MS so an old
// stop is never replayed much later.
const STOP_PENDING_MS = 30000;
let _stopPendingTimer = null;
const setStopPending = (on) => {
  _stopPending = on;
  clearTimeout(_stopPendingTimer);
  if (on) {
    _stopPendingTimer = setTimeout(() => {
      if (_stopPending) {
        _stopPending = false;
        console.warn("Stop not confirmed by the machine within 30 s; no longer resending it");
      }
    }, STOP_PENDING_MS);
  }
};

const sendStopCommand = () => {
  setStopPending(true);
  machine.stop().catch((err) => {
    if (err.reason === "not-sent") {
      addMessage(`Stop not sent: connection to the machine is ${wsCommands.socketStatus()}. It will be sent when the connection comes back.`);
    } else {
      addMessage(`Stop failed: ${err.detail ?? err.reason}`);
    }
  });
};

// Button event handlers - Sixth Row
const tabletGCodeStop = () => {
  const stopBtn = id("tablettab_gcode_stop");
  if (stopBtn) {
    stopBtn.style.backgroundColor = orange;
  }
  addMessage("Stop Maslow and Gcode");
  sendStopCommand();
};

const resetStopButtonColors = () => {
  // tablettab_gcode_stop uses an inline style so we must set it explicitly
  const gcodeStopBtn = id("tablettab_gcode_stop");
  if (gcodeStopBtn) {
    gcodeStopBtn.style.backgroundColor = stopRed;
  }
  // tablettab_cal_stop uses the .stop-button CSS class with !important, so
  // removing the inline style lets the class rule take effect again
  const calStopBtn = id("tablettab_cal_stop");
  if (calStopBtn) {
    calStopBtn.style.removeProperty('background-color');
  }
};
// Control event handlers - Calibration Popup
const tabletCalPopupHide = () => hideModal("calibration-popup");

// Helper function to set focus back to tablet view
const returnFocusToTablet = () => {
  const tabletListener = id("tablet-listener");
  if (tabletListener) {
    tabletListener.focus();
  }
};

const tabletCalRetract = () => {
  runMachineAction("Retract All", machine.retractBelts);
  returnFocusToTablet();
};
const tabletCalExtend = () => {
  runMachineAction("Extend All", machine.extendBelts);
  returnFocusToTablet();
};
const tabletCalCalibrate = () => {
  const startCalibration = () => {
    runMachineAction("Find Anchors", machine.calibrate);
    scheduleCallback(() => { hideModal("calibration-popup"); }, 1000);
  };

  if (maslowFixedZEnabled()) {
    startCalibration();
    return;
  }

  confirmdlg(
    "Find Anchors",
    "Please confirm Z is fully lowered to continue",
    (response) => {
      if (response === "yes") {
        startCalibration();
      }
    }
  );
};
const tabletCalTense = () => {
  runMachineAction("Apply Tension", machine.applyTension);
};
// From the Setup popup: the popup stays open and its state label shows the outcome.
const tabletCalTenseClick = () => runButtonAction(id("tablettab_cal_tense"), "Apply Tension", machine.applyTension);
// const tabletCalZHome = () => onCalibrationButtonsClick("$TKSLK", "Home Z");
const tabletCalOpenConfig = () => {
  loadConfigValues();
  openModal("configuration-popup");
};
const tabletCalStop = () => {
  const stopBtn = id("tablettab_cal_stop");
  if (stopBtn) {
    stopBtn.style.setProperty('background-color', orange, 'important');
  }
  addMessage("Stop");
  sendStopCommand();
  returnFocusToTablet();
};
const tabletCalSetZStop = () => {
  runMachineAction("Set Z-Stop", machine.setZStop);
  returnFocusToTablet();
};
const tabletCalTest = () => {
  onCalibrationButtonsClick("$TEST", "Test");
  scheduleCallback(() => { hideModal("calibration-popup"); }, 1000);
};
const tabletCalRelax = () => {
  runMachineAction("Release Tension", machine.releaseTension);
  returnFocusToTablet();
};

// Handler for the new Maslow action button (below Setup button)
const handleMaslowActionButtonClick = () => {
  if (typeof maslowStatus === 'undefined') {
    return;
  }

  // Execute action based on Maslow state
  switch (maslowStatus.state) {
    case 0: // UNKNOWN - Apply Tension if some belt lengths are known, else Retract
      if (unknownStateAction() === 'Apply Tension') {
        tabletCalTense();
      } else {
        tabletCalRetract();
      }
      break;
    case 2: // RETRACTED - Extend
      tabletCalExtend();
      break;
    case 4: // EXTENDEDOUT - Apply Tension
      tabletCalTense();
      break;
    case 10: // TENSIONED - the belts don't fit the saved anchors: Find Anchors
      tabletCalCalibrate();
      break;
    case 7: // READY_TO_CUT - Park: lift Z to safe height (work coords), then move to park position (machine coords)
    {
      const lv = globalThis.loadedValues || {};
      const parkZ = parseFloat(lv.parkZ);
      const parkX = parseFloat(lv.parkX);
      const parkY = parseFloat(lv.parkY);
      const safeZ = isNaN(parkZ) ? 2.0 : parkZ;
      const targetX = isNaN(parkX) ? 0.0 : parkX;
      const targetY = isNaN(parkY) ? 0.0 : parkY;
      const selectedUnits = gCodeModal.units;
      // Park position values are stored in mm. Embed G21 in each command so
      // the unit mode is set atomically with the move, regardless of current
      // unit setting (G20 inches mode would otherwise treat mm values as
      // inches, causing amplified movements).
      sendCommand(`G21 G90 G0 Z${safeZ}`);
      sendCommand(`G21 G53 G0 Y${targetY} X${targetX}`);
      if (selectedUnits === 'G20') {
        sendCommand('G20');
      }
      addMessage(`Parking: raising Z to ${safeZ}mm above Z home, then moving to machine X=${targetX}, Y=${targetY}`);
      break;
    }
  }
};


// Control event handlers - Configuration Popup
const tabletConfigPopupHide = () => hideModal("configuration-popup");

// Control event handlers - Optional Settings Popup
const tabletOptionalSettingsPopupHide = () => hideModal("optional-settings-popup");
const tabletCalOpenOptionalSettings = () => openModal("optional-settings-popup");

// Control event handlers - Spindle Toggle
// The button follows the spindle speed the machine reports (the FS: field of each status
// report), not its own click history: a job or a stop also turns the spindle on and off, and a
// button that only remembered its last click would send M3 to a spindle that is already running.
let tabletSpindleOn = false;
// Spindle On speed: the 36 V board's G474 drive runs to 24000 RPM (20000 leaves voltage headroom for a cut); the 24 V
// Mini's spindle board tops out at 12000.
const tabletSpindleRpm = () => (maslowBoard === "unified36v" ? 20000 : 12000);

const tabletShowSpindleState = (on) => {
  tabletSpindleOn = on;
  const btn = id("tablettab_spindle_toggle");
  if (btn) {
    btn.textContent = on ? "Spindle Off" : "Spindle On";
    btn.classList.toggle("stop-button", on);
    btn.classList.toggle("green-button", !on);
  }
};

const tabletToggleSpindle = () => {
  if (tabletSpindleOn) {
    sendCommand("M5");
    addMessage("Spindle OFF");
  } else {
    const rpm = tabletSpindleRpm();
    sendCommand(`M3 S${rpm}`);
    addMessage(`Spindle ON (${rpm} RPM)`);
  }
  tabletShowSpindleState(!tabletSpindleOn);
};

// Control event handler - Spindle Z Homing (test button next to Spindle On/Off)
const tabletSpindleHome = () => {
  sendCommand("$Spindle/Home");
  addMessage("Spindle Z homing triggered");
};

// Control event handler - Remove Tool (raise the Z until the tool clears the beam)
const tabletSpindleRemoveTool = () => {
  sendCommand("$Spindle/RemoveTool");
  addMessage("Tool removal triggered");
};

// Control event handlers - Work Area Popup
const getWorkAreaValues = () => {
  const lv = globalThis.loadedValues || {};
  return {
    areaX: parseFloat(lv.workAreaX) || 0,
    areaY: parseFloat(lv.workAreaY) || 0,
    offX: parseFloat(lv.workAreaCenterOffsetX) || workAreaDefaults.offX,
    offY: parseFloat(lv.workAreaCenterOffsetY) || workAreaDefaults.offY,
  };
};

const tabletWorkAreaPopupHide = () => hideModal("work-area-popup");



const tabletOpenWorkAreaPopup = () => {
  const { areaX, areaY, offX, offY } = getWorkAreaValues();

  const elX = id("workAreaX");
  const elY = id("workAreaY");
  const elOffX = id("workAreaCenterOffsetX");
  const elOffY = id("workAreaCenterOffsetY");
  const elCurrent = id("work-area-current-values");

  if (elX) elX.value = areaX;
  if (elY) elY.value = areaY;
  if (elOffX) elOffX.value = offX;
  if (elOffY) elOffY.value = offY;
  const auto = getAutoWorkArea();
  const showArea = (area, autoArea) => area || `auto (${Math.round(autoArea)})`;
  if (elCurrent) elCurrent.textContent = `Current: ${showArea(areaX, auto.x)}, ${showArea(areaY, auto.y)}, ${offX}, ${offY}`;

  openModal("work-area-popup");
};

const tabletSaveWorkArea = () => {
  const elX = id("workAreaX");
  const elY = id("workAreaY");
  const elOffX = id("workAreaCenterOffsetX");
  const elOffY = id("workAreaCenterOffsetY");

  const newX = elX ? elX.value.trim() : "";
  const newY = elY ? elY.value.trim() : "";
  const newOffX = elOffX ? elOffX.value.trim() : "";
  const newOffY = elOffY ? elOffY.value.trim() : "";

  const lv = globalThis.loadedValues || {};
  const keys = [
    { field: "workAreaX", cmd: "Maslow_Work_Area_X", newVal: newX },
    { field: "workAreaY", cmd: "Maslow_Work_Area_Y", newVal: newY },
    { field: "workAreaCenterOffsetX", cmd: "Maslow_Work_Area_Center_Offset_X", newVal: newOffX },
    { field: "workAreaCenterOffsetY", cmd: "Maslow_Work_Area_Center_Offset_Y", newVal: newOffY },
  ];

  for (const k of keys) {
    if (k.newVal !== "" && k.newVal !== String(lv[k.field] || "")) {
      SendPrinterCommand(`$/${k.cmd}=${k.newVal}`);
      if (!globalThis.loadedValues) globalThis.loadedValues = {};
      globalThis.loadedValues[k.field] = k.newVal;
    }
  }

  saveMaslowYaml();
  scheduleCallback(() => {
    hideModal("work-area-popup");
    hideModal("optional-settings-popup");
  }, 1000);
};

const parkDefaults = { x: 0.0, y: 0.0, z: 2.0 };

const getParkValues = () => {
  const lv = globalThis.loadedValues || {};
  return {
    x: isNaN(parseFloat(lv.parkX)) ? parkDefaults.x : parseFloat(lv.parkX),
    y: isNaN(parseFloat(lv.parkY)) ? parkDefaults.y : parseFloat(lv.parkY),
    z: isNaN(parseFloat(lv.parkZ)) ? parkDefaults.z : parseFloat(lv.parkZ),
  };
};

const tabletParkPopupHide = () => hideModal("park-popup");

const tabletOpenParkPopup = () => {
  const { x, y, z } = getParkValues();

  const elX = id("parkX");
  const elY = id("parkY");
  const elZ = id("parkZ");
  const elCurrent = id("park-current-values");

  if (elX) elX.value = x;
  if (elY) elY.value = y;
  if (elZ) elZ.value = z;
  if (elCurrent) elCurrent.textContent = `Current: X=${x}, Y=${y}, Z=${z}`;

  openModal("park-popup");
};

const tabletSavePark = () => {
  const elX = id("parkX");
  const elY = id("parkY");
  const elZ = id("parkZ");

  const newX = elX ? elX.value.trim() : "";
  const newY = elY ? elY.value.trim() : "";
  const newZ = elZ ? elZ.value.trim() : "";

  const lv = globalThis.loadedValues || {};
  const keys = [
    { field: "parkX", cmd: "Maslow_Park_X", newVal: newX },
    { field: "parkY", cmd: "Maslow_Park_Y", newVal: newY },
    { field: "parkZ", cmd: "Maslow_Park_Z", newVal: newZ },
  ];

  for (const k of keys) {
    if (k.newVal !== "" && k.newVal !== String(lv[k.field] || "")) {
      SendPrinterCommand(`$/${k.cmd}=${k.newVal}`);
      if (!globalThis.loadedValues) globalThis.loadedValues = {};
      globalThis.loadedValues[k.field] = k.newVal;
    }
  }

  saveMaslowYaml();
  scheduleCallback(() => {
    hideModal("park-popup");
    hideModal("optional-settings-popup");
  }, 1000);
};

const scaleThicknessDefaults = { scaleX: 1.0, scaleY: 1.0, workThickness: 0.0, spoilboardThickness: 0.0 };
const applyTensionBeltLimitDefaults = { retractionLimit: 300.0, extendDist: 2600.0 };

const getScaleThicknessValues = () => {
  const lv = globalThis.loadedValues || {};
  return {
    scaleX: isNaN(parseFloat(lv.scaleX)) ? scaleThicknessDefaults.scaleX : parseFloat(lv.scaleX),
    scaleY: isNaN(parseFloat(lv.scaleY)) ? scaleThicknessDefaults.scaleY : parseFloat(lv.scaleY),
    workThickness: isNaN(parseFloat(lv.workThickness)) ? scaleThicknessDefaults.workThickness : parseFloat(lv.workThickness),
    spoilboardThickness: isNaN(parseFloat(lv.spoilboardThickness)) ? scaleThicknessDefaults.spoilboardThickness : parseFloat(lv.spoilboardThickness),
  };
};

const tabletScaleThicknessPopupHide = () => hideModal("scale-thickness-popup");

// Belt stretch compensation lives under kinematics, so it is read and written here rather than through
// loadedValues (which only carries $/Maslow_ settings). null until read, or on firmware without it.
const BELT_STRETCH_SETTING = "kinematics/MaslowKinematics/beltStretchCompensation";
let beltStretchLoaded = null;

const loadBeltStretchCheckbox = () => {
  const el = id("beltStretchCompensation");
  if (!el) return;
  el.disabled = true;
  machine.getSetting(BELT_STRETCH_SETTING).then((value) => {
    beltStretchLoaded = ["true", "1"].includes(value.trim().toLowerCase());
    el.checked = beltStretchLoaded;
    el.disabled = false;
    el.title = "";
  }).catch(() => {
    beltStretchLoaded = null;
    el.checked = false;
    el.title = "This firmware doesn't have belt stretch compensation";
  });
};

const tabletOpenScaleThicknessPopup = () => {
  const { scaleX, scaleY, workThickness, spoilboardThickness } = getScaleThicknessValues();

  const elScaleX = id("scaleX");
  const elScaleY = id("scaleY");
  const elWorkThickness = id("workThickness");
  const elSpoilboardThickness = id("spoilboardThickness");
  const elCurrent = id("scale-thickness-current-values");

  if (elScaleX) elScaleX.value = scaleX;
  if (elScaleY) elScaleY.value = scaleY;
  if (elWorkThickness) elWorkThickness.value = workThickness;
  if (elSpoilboardThickness) elSpoilboardThickness.value = spoilboardThickness;
  if (elCurrent) elCurrent.textContent = `Current: Scale X=${scaleX}, Scale Y=${scaleY}, Work=${workThickness}mm, Spoilboard=${spoilboardThickness}mm`;
  loadBeltStretchCheckbox();

  openModal("scale-thickness-popup");
};

const tabletSaveScaleThickness = () => {
  const elScaleX = id("scaleX");
  const elScaleY = id("scaleY");
  const elWorkThickness = id("workThickness");
  const elSpoilboardThickness = id("spoilboardThickness");

  const newScaleX = elScaleX ? elScaleX.value.trim() : "";
  const newScaleY = elScaleY ? elScaleY.value.trim() : "";
  const newWorkThickness = elWorkThickness ? elWorkThickness.value.trim() : "";
  const newSpoilboardThickness = elSpoilboardThickness ? elSpoilboardThickness.value.trim() : "";

  const lv = globalThis.loadedValues || {};
  const keys = [
    { field: "scaleX", cmd: "Maslow_Scale_X", newVal: newScaleX },
    { field: "scaleY", cmd: "Maslow_Scale_Y", newVal: newScaleY },
    { field: "workThickness", cmd: "Maslow_workThickness", newVal: newWorkThickness },
    { field: "spoilboardThickness", cmd: "Maslow_spoilboardThickness", newVal: newSpoilboardThickness },
  ];

  for (const k of keys) {
    if (k.newVal !== "" && k.newVal !== String(lv[k.field] || "")) {
      SendPrinterCommand(`$/${k.cmd}=${k.newVal}`);
      if (!globalThis.loadedValues) globalThis.loadedValues = {};
      globalThis.loadedValues[k.field] = k.newVal;
    }
  }

  // Write the stretch setting before the config is saved, so $CO includes it
  const elBeltStretch = id("beltStretchCompensation");
  const beltStretchOn = !!(elBeltStretch && elBeltStretch.checked);
  const beltStretchWrite = beltStretchLoaded !== null && beltStretchOn !== beltStretchLoaded
    ? machine.setSetting(BELT_STRETCH_SETTING, beltStretchOn).then(() => {
      beltStretchLoaded = beltStretchOn;
      addMessage(`Belt stretch compensation ${beltStretchOn ? "on" : "off"}: takes effect at the next Apply Tension`);
    }).catch((err) => addMessage(`Belt stretch compensation not changed: ${err.detail ?? err.reason}`))
    : Promise.resolve();
  beltStretchWrite.then(saveMaslowYaml);
  scheduleCallback(() => {
    hideModal("scale-thickness-popup");
    hideModal("optional-settings-popup");
  }, 1000);
};

const tabletApplyTensionLimitPopupHide = () => hideModal("apply-tension-limit-popup");

const getApplyTensionLimitValues = () => {
  const lv = globalThis.loadedValues || {};
  return {
    retractionLimit: isNaN(parseFloat(lv.applyTensionBeltRetractionLimit))
      ? applyTensionBeltLimitDefaults.retractionLimit
      : parseFloat(lv.applyTensionBeltRetractionLimit),
    extendDist: isNaN(parseFloat(lv.extendDist))
      ? applyTensionBeltLimitDefaults.extendDist
      : parseFloat(lv.extendDist),
  };
};

const tabletOpenApplyTensionLimitPopup = () => {
  const { retractionLimit, extendDist } = getApplyTensionLimitValues();

  const elRetractionLimit = id("applyTensionBeltRetractionLimit");
  const elExtendDist = id("applyTensionExtendDist");
  const elCurrent = id("apply-tension-limit-current-values");

  if (elRetractionLimit) elRetractionLimit.value = retractionLimit;
  if (elExtendDist) elExtendDist.value = extendDist;
  if (elCurrent) elCurrent.textContent = `Current: Belt Retraction Limit=${retractionLimit}mm, Extend Dist=${extendDist}mm`;

  openModal("apply-tension-limit-popup");
};

const tabletSaveApplyTensionLimit = () => {
  const elRetractionLimit = id("applyTensionBeltRetractionLimit");
  const elExtendDist = id("applyTensionExtendDist");

  const newRetractionLimit = elRetractionLimit ? elRetractionLimit.value.trim() : "";
  const newExtendDist = elExtendDist ? elExtendDist.value.trim() : "";

  const lv = globalThis.loadedValues || {};
  const keys = [
    { field: "applyTensionBeltRetractionLimit", cmd: "Maslow_Apply_Tension_Belt_Retraction_Limit", newVal: newRetractionLimit },
    { field: "extendDist", cmd: "Maslow_Extend_Dist", newVal: newExtendDist },
  ];

  for (const k of keys) {
    if (k.newVal !== "" && k.newVal !== String(lv[k.field] || "")) {
      SendPrinterCommand(`$/${k.cmd}=${k.newVal}`);
      if (!globalThis.loadedValues) globalThis.loadedValues = {};
      globalThis.loadedValues[k.field] = k.newVal;
    }
  }

  saveMaslowYaml();
  scheduleCallback(() => {
    hideModal("apply-tension-limit-popup");
    hideModal("optional-settings-popup");
  }, 1000);
};

// Control event handlers - Common
const tabletPopupStopProp = (event) => event.stopPropagation();

function tabletInit() {
  // put in a timeout to allow things to settle. when they were here at startup ui froze from time to time.
  setTimeout(() => {
    showVersionNumber();

    // Machine queries ($SS, $MINFO, ?, $G, corner values) go over the socket from
    // requestMachineState() once it opens. These two are HTTP request/response.
    files_refreshFiles("/");
    loadConfigValues();

    numpad.attach({ target: "disM", axis: "D" });
    numpad.attach({ target: "disZ", axis: "Z" });
    //numpad.attach({target: "wpos-y", axis: "Y"});
    //numpad.attach({target: "wpos-z", axis: "Z"});
    //numpad.attach({target: "wpos-a", axis: "A"});

    setJogSelector('mm');
    loadJogDists();

    // Set WiFi SSID pattern validation dynamically
    const wifiSSIDInput = id("wifiSSID");
    if (wifiSSIDInput) {
      wifiSSIDInput.setAttribute("pattern", SSID_PATTERN);
      wifiSSIDInput.setAttribute("title", SSID_PATTERN_TITLE);
      
      // Add input filter to restrict characters in real-time
      wifiSSIDInput.addEventListener("input", function(e) {
        const input = e.target;
        const cursorPosition = input.selectionStart;
        const oldValue = input.value;
        
        // If the current value doesn't match the pattern, filter it
        if (!getSSIDFullPatternRegex().test(oldValue)) {
          // Remove invalid characters using the shared char pattern
          const newValue = oldValue.split('').filter(char => {
            return getSSIDCharPatternRegex().test(char);
          }).join('');
          
          input.value = newValue;
          // Restore cursor position (adjusted for removed characters)
          const removedCount = oldValue.length - newValue.length;
          input.setSelectionRange(cursorPosition - removedCount, cursorPosition - removedCount);
        }
      });
    }

    id("tablettablink").addEventListener("DOMActivate", tabletDOMActivate, false);

    // Buttons - First Row
    id("tablettab_zUp").addEventListener("click", tabletMoveZUp);
    id("tablettab_topLeft").addEventListener("click", tabletMoveTopLeft);
    id("tablettab_top").addEventListener("click", tabletMoveTop);
    id("tablettab_topRight").addEventListener("click", tabletMoveTopRight);
    id("calibrationBTN").addEventListener("click", tabletCalibrationOpen);

    // Buttons - Second Row
    id("tablettab_left").addEventListener("click", tabletMoveLeft);
    id("tablettab_right").addEventListener("click", tabletMoveRight);
    id("tablettab_options_btn").addEventListener("click", tabletCalOpenOptionalSettings);

    // Buttons - Third Row
    id("tablettab_zDown").addEventListener("click", tabletMoveZDown);
    id("tablettab_bottomLeft").addEventListener("click", tabletMoveBottomLeft);
    id("tablettab_bottom").addEventListener("click", tabletMoveBottom);
    id("tablettab_bottomRight").addEventListener("click", tabletMoveBottomRight);

    // Buttons - Fourth Row
    id("tablettab_set_z_home").addEventListener("click", openSetZHomePopup);
    id("tablettab_move_to_xy_home").addEventListener("click", moveHome);
    id("tablettab_move_to_z_home").addEventListener("click", moveZHome);
    id("tablettab_toggle_units").addEventListener("click", toggleUnits);
    id("tablettab_set_xy_home").addEventListener("click", openSetHomePopup);

    // Buttons - Set Home Pop-up
    id("set-home-popup").addEventListener("click", () => hideModal("set-home-popup"));
    id("set_home_popup_content").addEventListener("click", tabletPopupStopProp);
    id("tablettab_set_home_cancel").addEventListener("click", () => hideModal("set-home-popup"));
    id("tablettab_set_home_confirm").addEventListener("click", confirmSetHome);

    // Buttons - Set Z Home Pop-up
    id("set-z-home-popup").addEventListener("click", closeSetZHomePopup);
    id("set_z_home_popup_content").addEventListener("click", tabletPopupStopProp);
    id("setHomeZ").addEventListener("input", updateSetZHomeAbove);
    document.querySelectorAll("#set-z-home-popup .z-stop-link").forEach((link) => link.addEventListener("click", showZStopInfo));
    id("tablettab_set_z_home_cancel").addEventListener("click", closeSetZHomePopup);
    id("tablettab_set_z_home_confirm").addEventListener("click", confirmSetZHome);

    // Controls - Fifth Row
    id("filelist").addEventListener("change", selectFile);
    id("tablettab_gcode_upload").addEventListener("click", files_select_upload);
    id("tablettab_gcode_delete").addEventListener("click", tabletDeleteGCodeFile);

    // Buttons - Sixth Row
    id("tablettab_gcode_play").addEventListener("click", doPlayButton);
    // id("tablettab_gcode_pause").addEventListener("click", doPauseButton);
    id("tablettab_gcode_stop").addEventListener("click", tabletGCodeStop);
    id("tablettab_gcode_resume").addEventListener("click", tabletResumeClick);
    id("tablettab_gcode_discard").addEventListener("click", tabletDiscardClick);
    id("systemStatus").addEventListener("click", clearAlarm);
    
    // New Maslow action button (below Setup)
    id("maslowActionButton").addEventListener("click", handleMaslowActionButtonClick);

    id("tablettab_save_serial_msg").addEventListener("click", saveSerialMessages);
    
    // Trace boundary and release tension buttons
    id("tablettab_trace_boundary").addEventListener("click", traceBoundary);
    id("tablettab_release_tension").addEventListener("click", tabletCalRelax);

    // Buttons - Calibration Pop-up
    id("calibration-popup").addEventListener("click", tabletCalPopupHide);
    id("calibration_popup_content").addEventListener("click", tabletPopupStopProp);
    id("tablettab_cal_retract").addEventListener("click", tabletCalRetract);
    id("tablettab_cal_extend").addEventListener("click", tabletCalExtend);
    id("tablettab_cal_calibrate").addEventListener("click", tabletCalCalibrate);
    id("tablettab_cal_tense").addEventListener("click", tabletCalTenseClick);
    // id("tablettab_cal_homez").addEventListener("click", tabletCalZHome);
    id("tablettab_cal_config").addEventListener("click", tabletCalOpenConfig);
    id("tablettab_cal_stop").addEventListener("click", tabletCalStop);
    id("tablettab_cal_zstop").addEventListener("click", tabletCalSetZStop);
    id("tablettab_cal_test").addEventListener("click", tabletCalTest);
    id("tablettab_cal_relax").addEventListener("click", tabletCalRelax);

    // Buttons - Optional Settings Pop-up
    id("optional-settings-popup").addEventListener("click", tabletOptionalSettingsPopupHide);
    id("optional_settings_popup_content").addEventListener("click", tabletPopupStopProp);
    id("tablettab_cal_work_area").addEventListener("click", tabletOpenWorkAreaPopup);
    id("tablettab_cal_park").addEventListener("click", tabletOpenParkPopup);
    id("tablettab_cal_scale_thickness").addEventListener("click", tabletOpenScaleThicknessPopup);
    id("tablettab_spindle_toggle").addEventListener("click", tabletToggleSpindle);
    id("tablettab_spindle_home").addEventListener("click", tabletSpindleHome);
    id("tablettab_spindle_remove_tool").addEventListener("click", tabletSpindleRemoveTool);
    id("tablettab_cal_apply_tension_limit").addEventListener("click", tabletOpenApplyTensionLimitPopup);

    // Buttons - Work Area Pop-up
    id("work-area-popup").addEventListener("click", tabletWorkAreaPopupHide);
    id("work_area_popup_content").addEventListener("click", tabletPopupStopProp);
    id("tablettab_work_area_cancel").addEventListener("click", tabletWorkAreaPopupHide);
    id("tablettab_work_area_save").addEventListener("click", tabletSaveWorkArea);

    // Buttons - Park Pop-up
    id("park-popup").addEventListener("click", tabletParkPopupHide);
    id("park_popup_content").addEventListener("click", tabletPopupStopProp);
    id("tablettab_park_cancel").addEventListener("click", tabletParkPopupHide);
    id("tablettab_park_save").addEventListener("click", tabletSavePark);

    // Buttons - Scale and Thickness Pop-up
    id("scale-thickness-popup").addEventListener("click", tabletScaleThicknessPopupHide);
    id("scale_thickness_popup_content").addEventListener("click", tabletPopupStopProp);
    id("tablettab_scale_thickness_cancel").addEventListener("click", tabletScaleThicknessPopupHide);
    id("tablettab_scale_thickness_save").addEventListener("click", tabletSaveScaleThickness);

    // Buttons - Apply Tension Belt Limit Pop-up
    id("apply-tension-limit-popup").addEventListener("click", tabletApplyTensionLimitPopupHide);
    id("apply_tension_limit_popup_content").addEventListener("click", tabletPopupStopProp);
    id("tablettab_apply_tension_limit_cancel").addEventListener("click", tabletApplyTensionLimitPopupHide);
    id("tablettab_apply_tension_limit_save").addEventListener("click", tabletSaveApplyTensionLimit);

    // Buttons - Configuration Pop-up
    id("configuration-popup").addEventListener("click", tabletConfigPopupHide);
    id("configuration_popup_content").addEventListener("click", tabletPopupStopProp);
    id("tablettab_config_save").addEventListener("click", saveConfigValues);

  }, 1000);
}

const showGCode = (gcode, append = false, updateToolpath = true) => {
  const isLoadStatusText = gcode === "Loading GCode file..." || gcode.startsWith("Error loading GCode file:");
  if (!append && gcode !== "" && !isLoadStatusText && typeof clearFindAnchorsTrace === "function") {
    clearFindAnchorsTrace();
    if (typeof resetToolpathZoom === "function") {
      resetToolpathZoom(); // a new file starts fitted
    }
  }

  gCodeLoaded = gcode !== "";
  if (!gCodeLoaded) {
    _gcodeRaw = "";
    setValue("tablettab_gcode", "(No GCode loaded)");
    tpDisplayer().clear();
    if (typeof updateJobBoundsDisplay === "function") {
      updateJobBoundsDisplay();
    }
  } else {
    let startLine;
    if (append) {
      startLine = (_gcodeRaw.match(/\n/g) || []).length + 1;
      _gcodeRaw += gcode;
    } else {
      startLine = 1;
      _gcodeRaw = gcode;
    }
    const lines = gcode.split("\n");
    const endsWithNewline = lines.length > 0 && lines[lines.length - 1] === "";
    if (endsWithNewline) lines.pop();
    const numbered = lines.map((line, i) => `(${startLine + i}) ${line}`).join("\n") + (endsWithNewline ? "\n" : "");
    if (append) {
      setValue("tablettab_gcode", (getValue("tablettab_gcode") || "") + numbered);
    } else {
      setValue("tablettab_gcode", numbered);
    }
    if (gCodeDisplayable && updateToolpath) {
      tpDisplayer().showToolpath(_gcodeRaw, gCodeModal, arrayToXYZ(WPOS));
      updateJobBoundsDisplay();
    }
  }

  // TODO: this needs to take into account error states
  setRunControls();
}

function nthLineEnd(str, n) {
  if (n <= 0) {
    return 0;
  }
  const L = str.length;
  let i = -1;
  let count = n;
  while (count-- && i++ < L) {
    i = str.indexOf('\n', i);
    if (i < 0) {
      break;
    }
  }
  return i;
}

function scrollToLine(lineNumber) {
  const gCodeLines = id("tablettab_gcode");
  const lineHeight = Number.parseFloat(getComputedStyle(gCodeLines).getPropertyValue('line-height'));
  const gCodeText = gCodeLines.value;

  gCodeLines.scrollTop = Math.max(0, (lineNumber - 1) * lineHeight - (gCodeLines.clientHeight / 2) + (lineHeight / 2))

  let start;
  let end;
  if (lineNumber <= 0) {
    start = 0;
    end = 1;
  } else {
    start = lineNumber <= 1 ? 0 : nthLineEnd(gCodeText, lineNumber - 1) + 1;
    end = gCodeText.indexOf("\n", start);
  }

  gCodeLines.select();
  gCodeLines.setSelectionRange(start, end);
}

// Start the loaded file. The button shows a spinner from the click until the machine moves
// (or the job ends or fails), and ignores clicks meanwhile: a second $SD/Run sent while
// the first job runs would wait in the firmware and start the file again when the job ends.
// The firmware starts the moves itself; no cycle start is needed.
function runGCode() {
  if (jobStarting || !gCodeFilename) {
    return;
  }
  const path = gCodeFilename;
  const label = `Start ${path}`;
  addMessage(`Starting File: ${path}`);
  let started = false;
  const finishStarting = () => {
    if (jobStarting) {
      jobStarting = false;
      setRunControls();
    }
  };
  const offState = machine.on("state", (s) => {
    if (jobHasMoved(s) && !started) {
      started = true;
      finishStarting();
    }
  });
  jobStarting = true;
  setRunControls();
  const op = machine.runFile(path);
  op.then(
    () => {},
    (err) => {
      if (err.reason === "reset") {
        addMessage(`${label} stopped`);
        return;
      }
      const detail = err.detail ?? err.reason;
      addMessage(`${label} failed: ${detail}`);
      if (!started) {
        alertdlg(label, detail); // a job error after the start is in the log of every connection
      }
    },
  ).finally(() => {
    offState();
    finishStarting();
  });
}

function finalizeGCodePreviewLoad() {
  // Save GCode state after successful load
  saveGCodeState();
  // Restore ping monitoring after preview completes
  restorePingAfterUpload();
  Monitor_output_Update("[Preview] GCode preview loaded successfully\n");

  // Validate only after load/preview completion.
  const home = getCurrentHomeInMm();
  if (!checkLoadedJobWithinWorkArea(home.x, home.y, "Loaded GCode is outside work area", false, true)) {
    alertdlg("Warning", OUT_OF_BOUNDS_WARNING_TEXT);
  }
}

function tabletLoadGCodeFile(path, size) {
  gCodeFilename = path
  resetLoadBoundsWarningState();
  if ((Number.isNaN(size) && size.endsWith('GB')) || size > 10000000) {
    showGCode('GCode file too large to display (> 1MB)');
    gCodeDisplayable = false;
    tpDisplayer().clear();
  } else {
    gCodeDisplayable = true;
    
    // Log loading start
    Monitor_output_Update(`[Preview] Loading GCode file: ${path}\n`);
    
    // Disable ping monitoring during GCode loading and preview rendering
    disablePingForUpload();
    
    // Use sequential loading for files larger than 10KB for better user experience
    if (size > 10000) {
      tabletLoadGCodeFileSequentially(path);
    } else {
      fetch(encodeURIComponent(`SD${gCodeFilename}`))
        .then((response) => response.text())
        .then((gcode) => {
          showGCode(gcode);
          finalizeGCodePreviewLoad();
        })
        .catch((error) => {
          // Restore ping monitoring on error
          restorePingAfterUpload();
          Monitor_output_Update(`[Preview] Failed to load GCode: ${error.message}\n`);
          console.error('Error loading GCode file:', error);
        });
    }
  }
}

async function tabletLoadGCodeFileSequentially(path) {
  try {
    // Clear existing content and show loading message
    showGCode("Loading GCode file...", false, false);
    
    const response = await fetch(encodeURIComponent(`SD${path}`));
    if (!response.ok) {
      throw new Error(`HTTP error! status: ${response.status}`);
    }
    
    const reader = response.body.getReader();
    const decoder = new TextDecoder();
    let buffer = "";
    let lineCount = 0;
    let chunkCount = 0;
    let isFirstChunk = true;
    const TOOLPATH_UPDATE_INTERVAL = 10; // Update toolpath every 10 chunks for progressive display
    
    while (true) {
      const { done, value } = await reader.read();
      
      if (done) {
        // Process any remaining content in buffer
        if (buffer.trim()) {
          if (isFirstChunk) {
            showGCode(buffer, false, true);
            isFirstChunk = false;
          } else {
            showGCode(buffer, true, true);
          }
        }
        break;
      }
      
      // Decode the chunk and add to buffer
      const chunk = decoder.decode(value, { stream: true });
      buffer += chunk;
      
      // Process complete lines
      const lines = buffer.split('\n');
      // Keep the last incomplete line in buffer
      buffer = lines.pop() || "";
      
      if (lines.length > 0) {
        lineCount += lines.length;
        chunkCount++;
        const content = lines.join('\n') + '\n';
        
        // Determine if we should update toolpath for this chunk
        const shouldUpdateToolpath = (chunkCount % TOOLPATH_UPDATE_INTERVAL === 0);
        
        if (isFirstChunk) {
          // Replace loading message with first chunk and show initial toolpath
          showGCode(content, false, true);
          isFirstChunk = false;
        } else {
          // Append subsequent chunks with periodic toolpath updates
          showGCode(content, true, shouldUpdateToolpath);
        }
        
        // Process in chunks of approximately 1000 lines for better UX
        if (lineCount % 1000 === 0) {
          // Add a small delay to allow UI to update and prevent blocking
          await yieldToEventLoop();
        }
      }
    }
    
    // Final toolpath update to ensure everything is displayed
    if (gCodeDisplayable) {
      tpDisplayer().showToolpath(_gcodeRaw, gCodeModal, arrayToXYZ(WPOS));
      updateJobBoundsDisplay();
    }

    finalizeGCodePreviewLoad();
    
  } catch (error) {
    console.error('Error loading GCode file:', error);
    showGCode(`Error loading GCode file: ${error.message}`);
    
    // Restore ping monitoring on error
    restorePingAfterUpload();
    Monitor_output_Update(`[Preview] Failed to load GCode: ${error.message}\n`);
  }
}

function selectFile() {
  tabletClick()
  const filelist = id("filelist");
  const index = Number(filelist.options[filelist.selectedIndex].value);
  if (index === -3) {
    // No files
    updateDeleteButtonState();
    return;
  }
  if (index === -2) {
    // Blank entry selected
    updateDeleteButtonState();
    return;
  }
  if (index === -4) {
    // Clear GCode from memory
    gCodeFilename = "";
    gCodeDisplayable = false;
    showGCode("");
    clearGCodeState();
    // Reset dropdown to the first option (legend)
    filelist.selectedIndex = 0;
    updateDeleteButtonState();
    addMessage("GCode cleared from memory");
    return;
  }
  if (index === -1) {
    // Go up
    gCodeFilename = "";
    clearGCodeState();
    files_go_levelup()
    updateDeleteButtonState();
    return
  }
  const file = files_file_list[index];
  const filename = file.name;
  if (file.isdir) {
    gCodeFilename = "";
    clearGCodeState();
    files_enter_dir(filename);
  } else {
    const path = `${files_currentPath()}${filename}`;
    discardStoppedForOtherFile(path);
    tabletLoadGCodeFile(path, file.size);
  }
  updateDeleteButtonState();
}
// function toggleDropdown() {
//   id("tablet-dropdown-menu").classList.toggle("show");
// }
// function hideMenu() {
//   toggleDropdown();
// }
// function menuFullscreen() {
//   toggleFullscreen();
//   hideMenu();
// }
// function menuReset() {
//   stopAndRecover();
//   hideMenu();
// }
// function menuUnlock() {
//   sendCommand("$X");
//   hideMenu();
// }
// function menuHomeAll() {
//   sendCommand("$H");
//   hideMenu();
// }
// function menuHomeA() {
//   sendCommand("$HA");
//   hideMenu();
// }
// function menuSpindleOff() {
//   sendCommand("M5");
//   hideMenu();
// }

function requestModes() {
  sendCommand("$G");
}

const cycleDistance = (up) => {
  //var sel = id('jog-distance');
  //var newIndex = sel.selectedIndex + (up ? 1 : -1);
  //if (newIndex >= 0 && newIndex < sel.length) {
  //    tabletClick();
  //    sel.selectedIndex = newIndex;
  //}
}

/** "Click" on the named button/element */
const clickon = (name) => {
  //    $('[data-route="workspace"] .btn').removeClass('active');
  const button = id(name);
  button.classList.add("active");
  button.dispatchEvent(new Event("click"));
}
let ctrlDown = false;
let oldIndex = null;
let newChild = null;

function shiftUp() {
  if (!newChild) {
    return;
  }
  removeJogDistance(newChild, oldIndex);
  newChild = null;
}
function altUp() {
  if (!newChild) {
    return;
  }
  removeJogDistance(newChild, oldIndex);
  newChild = null;
}

function shiftDown() {
  if (newChild) {
    return;
  }
  const sel = id('jog-distance');
  const distance = sel.value;
  oldIndex = sel.selectedIndex;
  newChild = addJogDistance(distance * 10);
}
function altDown() {
  if (newChild) {
    return;
  }
  const sel = id('jog-distance');
  const distance = sel.value;
  oldIndex = sel.selectedIndex;
  newChild = addJogDistance(distance / 10);
}

/** Reports whether a text input box has focus - see the next comment.
 * TODO: Currently this is always false. Maybe we should remove all usages of it
 */
var isInputFocused = false
function tabletIsActive() {
  const elem = id("tablettab");
  return !elem ? false : elem.style.display !== "none";
}

function handleKeyDown(event) {
  // When we are in a gCodeModal input field like the MDI text boxes
  // or the numeric entry boxes, disable keyboard jogging so those
  // keys can be used for text editing.
  if (!tabletIsActive()) {
    return;
  }
  
  // Check if an input or textarea element has focus
  const activeElement = document.activeElement;
  if (activeElement && (activeElement.tagName === 'INPUT' || activeElement.tagName === 'TEXTAREA')) {
    return;
  }
  
  if (isInputFocused) {
    return;
  }

  const dirKeyToBtnId = {
    'ArrowRight': 'jog-x-plus',
    'ArrowLeft': 'jog-x-minus',
    'ArrowUp': 'jog-y-plus',
    'ArrowDown': 'jog-y-minus',
    'PageUp': 'jog-z-plus',
    'PageDown': 'jog-z-minus',
  }
  if (event.key in dirKeyToBtnId) {
    clickon(dirKeyToBtnId[event.key]);
    event.preventDefault();
    return;
  }

  const mathKeyToDir = {
    '=': true,
    '+': true,
    '-': false,
  }
  if (event.key in mathKeyToDir) {
    cycleDistance(mathKeyToDir[event.key]);
    event.preventDefault();
    return;
  }

  switch (event.key) {
    case 'Escape':
    case 'Pause':
      //clickon('pauseBtn')
      break
    case 'Shift':
      shiftDown()
      break
    case 'Control':
      ctrlDown = true
      break
    case 'Alt':
      altDown()
      break
    default:
      console.warn(`Received an unmatched keydown event for ${event.key}`);
  }
}

function handleKeyUp(event) {
  if (!tabletIsActive()) {
    return;
  }
  if (isInputFocused) {
    return;
  }
  switch (event.key) {
    case 'Shift': shiftUp(); break;
    case 'Control': ctrlDown = false; break;
    case 'Alt': altUp(); break;
  }
}

function mdiEnterKey(event) {
  if (event.key === "Enter") {
    MDIcmd(event.target.value);
    event.target.blur();
  }
}

// The listener could be added to the tablettab element by setting tablettab's
// contentEditable property.  The problem is that it is too easy for tablettab
// to lose focus, in which case it does not receive keys.  The solution is to
// delegate the event to window and then have the handler check to see if the
// tablet is active.
window.addEventListener("keydown", handleKeyDown);
window.addEventListener("keyup", handleKeyUp);

function saveJogDists() {
  localStorage.setItem("disM", getText("disM"));
  localStorage.setItem("disZ", getText("disZ"));
}

function loadJogDists() {
  const disM = localStorage.getItem("disM");
  if (disM != null) {
    setText("disM", disM);
  }
  const disZ = localStorage.getItem("disZ");
  if (disZ != null) {
    setText("disZ", disZ);
  }
}

function fullscreenIfMobile() {
  if (/Mobi|Android/i.test(navigator.userAgent)) {
    toggleFullscreen();
  }
}

// setMessageHeight(), with these helper functions, adjusts the size of the message
// window to fill the height of the screen.  It would be nice if we could do that
// solely with CSS, but I did not find a way to do that.  Everything I tried either
// a) required setting a fixed message window height, or
// b) the message window would extend past the screen bottom when messages were added
function height(element) {
  return element?.getBoundingClientRect()?.height;
}
function heightId(eid) {
  return height(id(eid));
}
function bodyHeight() {
  return height(document.body);
}
function controlHeight() {
  return heightId('nav-panel') + heightId('axis-position') + heightId('setAxis');
}
function setBottomHeight() {
  if (!tabletIsActive()) {
    return;
  }
  const residue = bodyHeight() - heightId('navbar') - controlHeight();
  const tStyle = getComputedStyle(id('tablettab'));
  let tPad = Number.parseFloat(tStyle.paddingTop) + Number.parseFloat(tStyle.paddingBottom);
  tPad += 20;
}
window.onresize = setBottomHeight

const tabletDocumentClick = (event) => {
  const elemIdsToTest = ["calibration-popup", "calibrationBTN", "numPad"];
  const turnOffCalPopup = elemIdsToTest.every((elemId) => {
    const elem = document.getElementById(elemId);
    return !elem || !elem.contains(event.target);
  });
  if (turnOffCalPopup) {
    document.getElementById("calibration-popup").style.display = "none";
  }
};

document.addEventListener('click', tabletDocumentClick);

/* Calibration modal */

const openModal = (modalId) => {
  const modal = document.getElementById(modalId);

  if (modal) {
    modal.style.display = "flex";
  }
};

const hideModal = (modalId) => {
  const modal = document.getElementById(modalId);

  if (modal) {
    modal.style.display = "none";
  }
};

/**
 * Run a machine action for a button: show its label, then say how it ended (finished, failed
 * with the reason, or stopped). $MINFO refreshes the Maslow status 1 s after the start, as
 * before, and again when the action ends.
 */
const runMachineAction = async (label, action) => {
  addMessage(label);
  scheduleCallback(() => { sendCommand('$MINFO'); }, 1000);
  try {
    await action();
    addMessage(`${label} finished`);
  } catch (err) {
    addMessage(err.reason === "reset" ? `${label} stopped` : `${label} failed: ${err.detail ?? err.reason}`);
  }
  sendCommand('$MINFO');
};

const BUTTON_WARNING_MS = 2500;

/**
 * Run a machine action from a button that stays on screen (the Setup popup).
 * - Until the firmware accepts the command: the button shows a spinner and ignores clicks.
 * - Not accepted (not sent, disconnected, error:N): the button briefly shows a warning.
 * - Accepted, then the operation fails (e.g. the firmware refused it from this state): an
 *   error dialog with the reason. A STOP (reset) only gets a log line.
 * - Accepted and finished: nothing more; the state label shows the new state.
 */
const runButtonAction = async (button, label, action) => {
  if (!button || button.classList.contains("machine-action-busy")) {
    return;
  }
  addMessage(label);
  const op = action();
  op.catch(() => {}); // handled below; a rejected .accepted means the operation rejects too
  button.classList.add("machine-action-busy");
  try {
    await op.accepted;
  } catch (err) {
    addMessage(`${label} not sent: ${err.detail ?? err.reason}`);
    if (err.reason === "not-ready") {
      alertdlg(label, err.detail); // refused for a reason the user needs to read, not a lost click
    } else {
      showButtonWarning(button, err.reason === "rejected" ? "Rejected" : "Not sent");
    }
    return;
  } finally {
    button.classList.remove("machine-action-busy");
  }
  try {
    await op;
  } catch (err) {
    if (err.reason === "reset") {
      addMessage(`${label} stopped`);
      return;
    }
    const detail = err.detail ?? err.reason;
    addMessage(`${label} failed: ${detail}`);
    alertdlg(label, detail);
  }
};

/** Swap a button's contents for a short warning, then put them back (icons included). */
const showButtonWarning = (button, text) => {
  if (button.classList.contains("machine-action-warning")) {
    return;
  }
  const original = [...button.childNodes];
  button.textContent = text;
  button.classList.add("machine-action-warning");
  scheduleCallback(() => {
    button.replaceChildren(...original);
    button.classList.remove("machine-action-warning");
  }, BUTTON_WARNING_MS);
};

// For commands that aren't machine actions ($TEST).
const onCalibrationButtonsClick = async (command, msg = "") => {
  if (msg) {
    addMessage(msg);
  }
  sendCommand(command);

  //Prints out the index.html version number when test is pressed
  if (command === '$TEST') {
    addMessage(`Index.html Version: ${versionNumber}`);
  }

  if (command !== '$MINFO') {
    scheduleCallback(() => { sendCommand('$MINFO'); }, 1000);
  }
}

/* Calibration modal END */

// File deletion functionality
function tabletDeleteGCodeFile() {
  const filelist = id("filelist");
  const selectedIndex = filelist.selectedIndex;
  
  if (selectedIndex <= 0 || !gCodeFilename) {
    return; // No file selected or invalid selection
  }
  
  const selectedOption = filelist.options[selectedIndex];
  const filename = selectedOption.text;
  
  // Show confirmation dialog (using the same pattern as SPIFFS dialog)
  confirmdlg(
    translate_text_item("Please Confirm"), 
    translate_text_item("Confirm deletion of file: ") + filename, 
    processTabletFileDelete
  );
}

function processTabletFileDelete(answer) {
  if (answer !== "yes") {
    return;
  }
  
  if (!gCodeFilename) {
    return;
  }
  
  // Disable the delete button immediately to prevent multiple clicks
  const deleteBtn = id("tablettab_gcode_delete");
  if (deleteBtn) {
    deleteBtn.style.opacity = "0.5";
    deleteBtn.style.pointerEvents = "none";
    deleteBtn.setAttribute("disabled", "true");
  }
  
  machine.files.delete(gCodeFilename).then(tabletFileDeleteSuccess, tabletFileDeleteFailed);
}

function tabletFileDeleteSuccess(response) {
  // Remember the deleted file name for logging
  const deletedFile = gCodeFilename;

  // Clear the selected file and reset dropdown
  gCodeFilename = "";
  showGCode(""); // Clear the GCode display

  // Clear the saved GCode state
  clearGCodeState();

  // Reset the dropdown to the first option immediately
  const filelist = id("filelist");
  if (filelist) {
    filelist.selectedIndex = 0;
  }
  
  addMessage("File deleted successfully: " + deletedFile.split('/').pop());
  
  // Wait a short moment for server-side cleanup, then refresh the file list
  setTimeout(() => {
    files_refreshFiles(files_currentPath());
  }, 500); // 500ms delay to ensure server-side delete completes
}

function tabletFileDeleteFailed(err) {
  // Re-enable the delete button
  const deleteBtn = id("tablettab_gcode_delete");
  if (deleteBtn && gCodeFilename) {
    deleteBtn.style.opacity = "1";
    deleteBtn.style.pointerEvents = "auto";
    deleteBtn.removeAttribute("disabled");
  }
  
  addMessage("Failed to delete file: " + (err.detail ?? err.reason));
}

function updateDeleteButtonState() {
  const filelist = id("filelist");
  const deleteBtn = id("tablettab_gcode_delete");
  const selectedIndex = filelist.selectedIndex;
  
  // Enable delete button only if a valid file is selected (not "Load File..." or directory)
  if (selectedIndex > 0 && gCodeFilename) {
    deleteBtn.style.opacity = "1";
    deleteBtn.style.pointerEvents = "auto";
    deleteBtn.removeAttribute("disabled");
  } else {
    deleteBtn.style.opacity = "0.5";
    deleteBtn.style.pointerEvents = "none";
    deleteBtn.setAttribute("disabled", "true");
  }
}
