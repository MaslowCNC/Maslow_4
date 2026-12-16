# Issues log: current WebUI and firmware

Things that fail or behave badly in the current WebUI and firmware, found while testing on the machine.
Two uses:

- **Fix the current (legacy) WebUI and firmware,** so the old UI keeps working while the rewrite happens.
- **Make sure the new UI handles each one,** whether or not the firmware is fixed.

Each entry says what happened, the evidence, the cause if known, the fix for the current UI or firmware,
and what the new UI must do. Design decisions and planned firmware features live in `REWRITE.md`; this
file is only for things that go wrong.

Status: **open**, **fixed in** (commit or PR), or **recheck** (seen on older firmware).

## Session 2026-11-06, firmware Maslow-Mini 3448d81f

| # | Area | Status |
|---|---|---|
| 1 | WebUI: a button press never reaches the board | open |
| 2 | Firmware and WebUI: heartbeat format mismatch, page drops every 20 to 30 s | open, cause found |
| 3 | WebUI: a lost connection isn't obvious | open |
| 4 | WebUI: reconnect loop never succeeds | open |
| 5 | Firmware: boot restored "retracted" with the belts about 680 mm out | open, needs a repeat |
| 6 | Firmware: OTA update failed at 39% | open, needs a repeat |
| 7 | Firmware: belt lengths only arrive every 20 s or so | open |
| 8 | Firmware: Extend overshoots the target by 12 to 23 mm | open, minor |
| 9 | WebUI: Apply tension's warning never shown, because the page had disconnected | open |
| 10 | Firmware and UI: Extend leaves more slack than Apply tension allows | open |
| 11 | WebUI: a failed Apply tension looks like it worked | open |
| 12 | Firmware: the board reset during Find anchors | open, cause not known |
| 13 | WebUI: an `ERR` line that isn't a failure | open, minor |
| 14 | WebUI: startup commands fail with HTTP 500 before the page has an ID | open |
| 15 | Firmware: Find anchors reports "saving configuration failed" when the save worked | open |
| 16 | Firmware: Find anchors gives no total, so progress can't be shown | open |
| 17 | Spindle: over-current 1 s after spin-up, before cutting | open, cause not known |
| 18 | Firmware: belts kept moving about 3.4 s after the job was stopped | open |
| 19 | Firmware: the `SD:` percentage is how much of the file was read, not progress | open |
| 20 | WebUI: Trace Boundary disappears | open, needs details |

### 1. A button press never reaches the board

- **What happened:** Extend was pressed in a page that had been open since the failed firmware update.
  Nothing happened. A newly opened page's Extend worked at once (13:17:19).
- **Evidence:** no `Extending all belts` or `WebUI: Request` line in the board log between 13:16 and
  13:17:00; the board answered telnet the whole time.
- **Cause:** the old page had most likely lost its WebSocket without showing it (see 2 to 4).
- **Fix in the current UI:** don't let a button look like it worked when the page is disconnected. Grey
  out action buttons while `http_communication_locked` or the socket isn't open.
- **New UI must:** show Connecting or Not responding, and disable actions, whenever the connection is
  down. A pressed button should show it's waiting, and say so if no reply comes.

### 2. Heartbeat lost during belt motion

- **What happened:** about 30 to 50 s into an Extend, the page stopped hearing the board's PING. After
  20 s the page logged `No heart beat for more than 20s` and disabled itself.
- **Evidence:** the page's `MINFO` requests came at 13:17:28 and 13:17:51, then stopped. The board kept
  running and logged `All belts extended to 1200.000mm` at 13:18:47, which the page never got.
- **Cause, confirmed:** the heartbeat format changed under the page. The upstream FluidNC v3.9.9 merge
  (16a2b4923 on Maslow-Main, 2026-09-01; into `Maslow-Mini` with 6e0bb9c56 on 2026-10-26) replaced
  `PING:<id>` with plain `PING\n` in `WSChannels::sendPing()`. `socket.js` only counts `PING:<id>`, so on
  this firmware every page disconnects itself 20 to 30 s after connecting, even with the board idle. The
  console showed it at 13:38: `Connected`, the state arrived, then `No heart beat for more than 20s` and
  `Disconnected` with no motion. Reconnects then succeed or fail by chance, more often failing while
  the belts move (see 4).
- **Fix:** either make `socket.js` count any message starting with `PING` (one line, fixes the legacy UI
  at once), or send `PING:<id>` from the firmware again, redoing the page ID fix from draft PR
  MaslowCNC/Maslow_4#1129 on the rewritten `WSChannel.cpp`. Doing both is safest.
- **Earlier suspects, kept for reference:**
  - **The heartbeat's format.** `WSChannels::sendPing()` sends `PING\n` every 10 s
    (`WebUIServer.cpp`), but `socket.js` only counts a message as a heartbeat when it splits on `:` into
    two or more parts (`PING:<id>`, around line 282). The only `PING:` the board sends is its reply to a
    `PING:` from the page, which the current page doesn't seem to send. If the heartbeat is never
    counted, the 20 s timer runs out whenever nothing else resets it.
  - **Dropped messages during motion.** In a motion state (Extend and Apply tension run as Homing),
    `WSChannel::send_frame()` drops messages when the client's queue is full, logging only at debug
    level (`Websocket queue full… dropping`). With status reports every 50 ms, the queue fills while the
    belts move, and PING goes out through the same server.
- **Fix:** confirm which one by watching the page's console and the board's debug log during an Extend.
  Then either send the heartbeat in the format the page expects (or make the page count `PING` and any
  incoming message as a heartbeat), and never drop the heartbeat when the queue is full.
- **New UI must:** treat a missing heartbeat as Not responding, keep the last known state visible but
  marked out of date, and ask for the state again (`$GSTATE`, `$MINFO`) as soon as it reconnects.

### 3. A lost connection isn't obvious

- **What happened:** after the heartbeat was lost, the page still showed "Extending" while the machine
  had finished and gone to Belts extended.
- **Evidence:** `Disable_interface(true)` ran (console: `No heart beat for more than 20s`, then
  `Disconnected`); it should show the disconnect dialog and add "(Disabled)" to the tab title, but the
  user didn't notice either.
- **Fix in the current UI:** check that the disconnect dialog actually shows over the tablet UI, and make
  it hard to miss.
- **New UI must:** the Not responding state replaces the whole top bar, so stale state can't be mistaken
  for live state.

### 4. Reconnect loop never succeeds

- **What happened:** the disconnected page tried to reconnect about 109 times over about 5½ minutes,
  and every try failed. Reloading the page connected at once (13:25:22).
- **Evidence:** console: `WebSocket connection to 'ws://maslow.local/' failed: WebSocket is closed before
  the connection is established`, repeated. The board logged no request during that time.
- **Cause:** `Disable_interface()` starts `setInterval(startSocket, 3000)`, and `startSocket()` closes the
  previous socket first. So each attempt is closed by the next one after 3 s, before it can finish. When
  connecting from the open page takes longer than 3 s (the `.local` lookup can be slow), it can never
  succeed. `onclose` also schedules its own `setTimeout(startSocket, 3000)`, so two retry paths can
  overlap.
- **Fix in the current UI (`www/js/socket.js`):** start a new attempt only after the previous one has
  failed or timed out (for example 10 s), with backoff, and use one retry path instead of two.
- **New UI must:** retry the same way, and offer a Reload button if it can't reconnect after a while.

### 5. Boot restored "retracted" with the belts about 680 mm out

- **What happened:** after a restart the board came back as `RETRACTED` with belt lengths near 0. The
  next Retract then wound in 669 to 695 mm of belt on every arm.
- **Evidence:** `Current state: 2` with `tl: -0.495` at 13:01:17, then at 13:04:38 `Belts pulled tight with
  offsets TL:-680.997 TR:-695.054 BL:-689.196 BR:-669.349`.
- **Cause:** not known. Maybe the saved positions were wrong, for example from an earlier false retract
  under tension, or the boot restore misread them.
- **To do:** repeat on purpose: note the belts' real state, restart, and compare what the board restores.
- **Repeat at 14:32, not reproduced:** power cycled from Ready to cut with TL 838.745, TR 700.058,
  BL 717.599, BR 515.428. The board came back as `EXTENDEDOUT` (state 4, never Ready to cut) with every
  length within 0.02 mm. So the restore works when the board was shut down from a known state; this
  morning's bad restore probably came from what was saved before then, for example after a false
  retract or a reset in the middle of a step. Keep an eye out for it.
- **New UI must:** never trust "belt lengths known" blindly after a reboot. The check by eye after a
  retract stays, and Confirm the work area should show the restored lengths.

### 6. OTA update failed at 39%

- **What happened:** a firmware upload through the WebUI stopped with `Update failed` at 39% (13:04:15).
- **Evidence:** during the upload, `Encoder I2C error` and `Bad connection on Top Right encoder` /
  `Bottom Right encoder` warnings, and `Slow Maslow.update took 10x ms` several times.
- **Cause:** not known. The upload may compete with the encoder and update loop.
- **To do:** retry an upload and see whether it fails at the same point.
- **New UI must:** show upload progress, say clearly when it fails, and not leave the page in a broken
  state afterwards (the page used for this upload is the one that went stale in 1).

### 7. Belt lengths only arrive every 20 s or so

- **What happened:** during Extend, the only belt lengths were in `MINFO`, which the page asks for about
  every 23 s. BL went from 322 mm to 1223 mm with nothing in between.
- **Fix:** the planned live report (see `REWRITE.md`, Device details tabs).
- **New UI must:** not show belt lengths as live unless they are.

### 8. Extend overshoots the target by 12 to 23 mm

- **What happened:** after Extend finished at 1200 mm, `MINFO` showed 1213 to 1223 mm, with `etl` to
  `ebr` between 12 and 23 mm.
- **Cause:** probably the belts paying out a little more after reaching the target, as the user kept
  pulling.
- **Note:** goes away with the planned Done extending change, which drops the fixed target.

### 9. Apply tension's warning never shown, because the page had disconnected

- **What happened:** Apply tension stopped after 10 s with the 300 mm warning, and no dialog appeared.
- **Evidence:** the board logged `Maslow Apply Tension retraction warning: Belt Top Right retracted
  300.140mm…` at 13:28:11 and went back to `Current state: 4`. The page's last check-in was at
  13:28:08; it stopped polling during the belt motion, as in 2.
- **Cause:** the same lost heartbeat as 2. `maslow.js` would have shown an "Apply Tension Warning"
  dialog with Cancel and Continue (`$TKSLK`), but the page never got the message.
- **Fix:** same as 2. Also, a warning that changes what the user should do shouldn't exist only as a
  one-time log line: the board should report the last Apply tension result so a reconnecting page can
  still show it.
- **New UI must:** after reconnecting, ask for the state and the last step's result, and show the
  warning then.

### 10. Extend leaves more slack than Apply tension allows

- **What happened:** with all belts extended to the 1200 mm target (plus the overshoot in 8), Apply
  tension wound in more than 300 mm on the top right belt and stopped, as if the belt weren't attached.
- **Cause:** Extend pays every belt out to the work area's target length, which can be far past where
  the anchor actually is. Apply tension then has more slack to take up than its 300 mm limit.
- **Fix:** the planned Done extending change, so belts are only as long as the anchors need. Until
  then, the current UI's Continue button lets the user keep going.
- **New UI must:** treat this result separately from "the position doesn't fit the anchors". It means
  "check every belt is attached", then Continue applying tension or Retract, never Find anchors.

### 11. A failed Apply tension looks like it worked

- **What happened:** the second Apply tension wound the belts tight, so from the machine it looked
  finished. After a reload the page showed Belts extended, as if the state had jumped back.
- **Evidence:** at 13:32:53 the board logged `[MSG:ERR: Apply Tension failed: the measured belt lengths
  (TL: 814.061 TR: 807.633) do not fit the anchor locations, maybe try running Find Anchors again?]` and
  went back to `Current state: 4`. This is the `20493b1b` fallback working as intended.
- **Cause:** the current UI only shows this as a line in the log, with no dialog or prompt.
- **Fix in the current UI:** show the error as a dialog with a Find anchors button, like the retraction
  warning has.
- **New UI must:** show "Couldn't confirm the position" and move the user to Find anchors (the map's
  "Position confirmed? no" branch), separately from the 300 mm "belt may not be attached" result in 10.
  A firmware report of the last Apply tension result would make this reliable across reloads.

### 12. The board reset during Find anchors

- **What happened:** about a minute into Find anchors, after the first measured point, the board reset.
  It came back in `UNKNOWN` (state 0) with every belt length at 0, so the page correctly showed Belt
  lengths unknown. Find anchors didn't finish.
- **Evidence:** the last status was `<Home|…>` at 13:37:35, then this server's telnet connection was
  reset by the board at 13:37:45, and the board was back in `<Idle|…>` at 13:37:51 with `Current state: 0`,
  `homed: false`. The boot messages, including the reset reason, were missed while reconnecting.
- **Cause:** not known yet. Candidates: a crash or watchdog reset, or a brownout from the motors while
  measuring. It wasn't the Maslow emergency stop, which goes to Alarm instead of resetting.
- **To do:** get the reset reason (from the serial console, or `[ESP420]` if it reports it), and try
  Find anchors again to see whether it resets at the same point.
- **New UI must:** handle a reset in the middle of a step: show Not responding, then Connecting, then
  the state the board comes back in (here Belt lengths unknown), with a message that the step didn't
  finish.

### 13. An `ERR` line that isn't a failure

- **What happened:** Find anchors logged `[MSG:ERR: Center point off by over 100.000mm]`, then
  `Frame size successfully adjusted to: 1178.300 x 1178.300` and carried on measuring.
- **Why it matters:** a UI that treats every `[MSG:ERR:` as "the step failed" would stop or alarm here.
- **New UI must:** decide success or failure from the state and from known result messages, not from
  the `ERR` prefix. The firmware could log this one as a warning.

### 14. Startup commands fail with HTTP 500 before the page has an ID

- **What happened:** on every page load, the first commands go over HTTP with an empty page ID and the
  board answers `500 (Internal Server Error)`: `$Report/Interval=50`, `?`, `$SS`, `$MINFO`, `$G` and
  `$GSTATE`. The page recovers once its WebSocket opens and the board sends `CURRENT_ID`, and then asks
  for the state again.
- **Evidence:** console on the 13:45 load: `GET http://maslow.local/command?commandText=…&PAGEID= 500`
  for each of those, then `Connected`, `connection id = 3`, and the state.
- **Cause:** the page sends commands before `CURRENT_ID` has set its page ID, and the board rejects a
  command with no page ID. (Since the heartbeat no longer carries an ID, `CURRENT_ID` is the only way
  the page learns it.)
- **Fix in the current UI:** queue commands until the WebSocket is open and the page ID is known, or
  send these first commands over the WebSocket instead of HTTP.
- **New UI must:** stay in Connecting until it has a connection and an ID, and only then ask for the
  state.

### 15. Find anchors reports "saving configuration failed" when the save worked

- **What happened:** Find anchors finished at 14:03:14 and logged `[MSG:ERR: Find Anchors completed, but
  saving configuration failed: 115]`, then went to Ready to cut.
- **Evidence:** `maslow.yaml` on the board grew from 6,189 to 7,093 bytes and holds the new anchors
  (`tlX: -4.042199`, `trX: 1395.804688`, …) and `Maslow_Extend_Dist: 790.206421`, matching the final fit.
- **Cause:** error 115 is `Error::Deferred` ("handed to cmd_queue, ack comes later", `Error.h`), added
  with the FluidNC 3.9.9 merge. `Calibration.cpp` runs `$CO` and treats anything but `Error::Ok` as a
  failure (around line 1200), so a deferred save is reported as failed.
- **Fix:** treat `Error::Deferred` as success there, or wait for the deferred result before logging.
- **New UI must:** not tell the user the anchors weren't saved because of this line.

### 16. Find anchors gives no total, so progress can't be shown

- **What happened:** Find anchors took about 10.7 minutes (13:52:31 to 14:03:14) for 33 points, about
  15 s each, plus three re-fits. The board logs `Measured waypoint N` and the coordinates, but never
  how many points there will be.
- **What it measures:** 6 starting points, the center, then rings of the grid (8 and 16 points for a
  5×5), plus a closing point. It re-fits after the starting points and each ring, logging the fit
  quality (`rms=0.437mm max=1.160mm`). The grid size (3×3 to 9×9) is chosen from the frame size.
- **Fix:** report the total with each point (`Measured waypoint 18 of 33`), and the latest fit quality.
- **New UI must:** show progress for Find anchors: point N of total, time left, and which part of the
  grid is done.

### 17. Spindle over-current 1 s after spin-up, before cutting

- **What happened:** the first job (`rect_80mm_40passes.gcode`) turned the spindle on at 13,000 rpm,
  and about 1 s later the spindle board stopped it with a driver over-current.
- **Evidence:** 14:20:55.4 `state: Idle - Tool Loaded -> Spindle On`; 14:20:56.4 `driver over-current
  (nFAULT retries) - spindle stopped; re-home the Z, then send a new speed`, `fault 2`. The bit was
  still above the work: Z was at −5.36 machine, with work Z zero at −9.00. A trip recording was saved to
  `/spindle_trip.csv` (322 lines).
- **Cause:** not known. Not a cut, since the bit hadn't reached the work. From the trip recording
  (saved as `tools/maslow-mcp/logs/downloads/spindle_trip.csv`, 318 samples from −1011 to +146 ms):
  - Both spindle motors were ramping together, reaching about 4,830 rpm of the 13,000 asked for when
    the board stopped them at t = 0.
  - Their voltage limit (`vlim`) climbed to about 5.97 V and flattened out for the last 30 ms, while
    the phase lag grew from about 10° to 41° and `iq` kept rising. The motors look voltage-limited,
    falling behind the ramp.
  - Phase current samples repeatedly read about 11.6 A on both motors from the start of the ramp,
    which looks like the current measurement's ceiling rather than a real reading.
  - Only motor 1's driver flagged faults: `nFAULT` edges start 467 ms before the trip, in 27 samples.
    Motor 2's never did. The trip was the board's `nFAULT retries` limit on motor 1.
  - So: a spin-up that outran the available voltage, with motor 1's driver tripping. Worth checking
    the spin-up ramp and voltage limit settings, and whether motor 1 or its driver differs from motor 2.
    This is a reading of the data, not a confirmed cause.
- **What went right:** the recovery followed our design: the job ended, Z re-homed, and the board
  logged `work Z zero restored (-9.000 mm) - ready to cut`, all within about 8 s.

### 18. Belts kept moving about 3.4 s after the job was stopped

- **What happened:** after the spindle fault, the board logged `ending the job ($STOP)` at 14:20:56.8,
  but the status stayed `Run` and the sled moved from X 60.3 to X 18.3 at 1,200 mm/min until 14:21:00.2.
- **Cause:** probably moves already queued in the planner finishing after Stop. This is the same thing
  `haltMotion()` is meant to prevent for the Stop button.
- **Why it matters:** Stop has to stop the belts at once, especially after a fault.
- **To do:** press Stop during a job and time how long the belts keep moving.

### 19. The `SD:` percentage is how much of the file was read, not progress

- **What happened:** 2 s into the job, the status said `SD:63.79,/sd/rect_80mm_40passes.gcode,217`, so
  63.79% at line 217 of a 40-pass job.
- **Cause:** the firmware reads the file ahead of the motion, and the percentage counts bytes read.
- **New UI must:** not show that number as job progress. It needs the line being executed, or a
  firmware report of real progress.

### 20. Trace Boundary disappears

- **What happened:** the Trace Boundary button disappeared while the machine was in Ready to cut.
- **Cause, likely:** `updateJobBoundsDisplay()` (`toolpath-displayer.js`) only shows it when the page
  has state Ready to cut, a G-code file loaded with a name, and a bounding box it could compute. Any of
  those missing hides it, with no message.
- **To do:** note whether a file was loaded and showing a toolpath when it disappeared.
- **New UI must:** keep Trace boundary next to Run, available whenever Run is.

Also seen while starting the job: `Slow command took 128 ms: $sd/run=…`, `Current T:-1 Selected T:1`, and
`20 (Unsupported GCode command) … at line 215`, probably a tool change the firmware doesn't support.
Worth checking what line 215 is.

## Session 2026-11-11, firmware firmwareRewrite ab0650f5 (Maslow-Main with #1132)

Tested from the new UI (`webui/`, `?device=machine`) on a Maslow Mini.

| # | Area | Status |
|---|---|---|
| 21 | Firmware: the board rebooted (task watchdog) when a spindle fault followed Stop | open, cause not known |
| 22 | Spindle: over-current on spin-up again, twice in one job (issue 17) | open |
| 23 | Firmware: jobs run while the spindle board refuses every Z move ("Needs Homing") | open |

### 21. The board rebooted (task watchdog) when a spindle fault followed Stop

- **What happened:** a job (`50 mm circle 14 depth 12 passes_oct21.gcode`) was continued from line 223
  after a spindle fault, then stopped from the new UI at 12:14:03 (0x18, then `$STOP`). The firmware
  logged `Job stopped at line 1163`, the restart banner, and `Raising Z from work Z -4.670mm to 2.000mm`.
  At 12:14:04 the spindle tripped again (`driver over-current (nFAULT retries)`, fault 2), with `Z move to
  23.0 deg refused - Z not homed since the over-current stop` and `job paused because the spindle stopped`.
  `$STOP` got no reply for 6.5 s. At about 12:14:09 every connection dropped (`Connection reset by peer`
  on telnet, close 1006 on the WebSocket).
- **Evidence:** `$SS` afterwards showed `Showing startup log from previous panic` and
  `Reset reason: task watchdog (6)`. The machine came back as `EXTENDEDOUT` (state 4), as any boot does,
  with the work Z offset reset to 0 (it was −9), in `Hold:0` at first. At 12:14:44:
  `spindle fault recovery timed out (state 5) - press Stop, then re-home the Z before cutting`. A Stop at
  12:15:41 logged `Failed to raise Z: System Reset` and `Z not homed since the over-current stop`.
- **Cause, not known:** the spindle fault recovery (feed hold, then `$STOP`, then Z re-home) started while
  Stop's own `$STOP` and Z raise were running, and some task stopped feeding the watchdog. The recovery
  also restarted after the reboot, because the spindle board still reported the fault.
- **Fix:** firmware (Tristan). Don't start the spindle fault recovery while a Stop is in progress, or let
  it take over cleanly; find which task starved the watchdog.
- **New UI must:** say the machine restarted and why it matters (tension released, work Z offset lost,
  setup again from Apply tension), and let the user acknowledge it before setup resumes. See
  "Faults and errors" in `REWRITE.md`.

### 22. Spindle over-current on spin-up, twice in one job

- **What happened:** 1 s after the spindle started (`Idle - Tool Loaded -> Spindle On`, 12:12:36),
  `driver over-current (nFAULT retries)`, fault 2, before the bit reached the work. The recovery worked
  (job stopped at line 223, Z re-homed, `work Z zero restored (-9.000 mm) - ready to cut`), and Continue
  from line 223 cut for about 50 s. The second trip came 1 s after Stop (issue 21). Trip recordings were
  saved to `/spindle_trip.csv` on the machine.
- **Also seen:** `Skipping unsupported GCode: G37; get tool offset with ETS` and `20 (Unsupported GCode
  command) … at line 220`, the tool change at the start of the file, as in issue 20's notes.
- **To do:** compare `/spindle_trip.csv` with the Nov 6 trip; same file family, same spin-up timing.

### 23. Jobs run while the spindle board refuses every Z move

- **What happened** (legacy UI, afternoon of 2026-11-11): after a spindle over-current, the spindle board
  sat in `Needs Homing`, and every Z move was refused with `Z move to … deg refused - Z not homed since
  the over-current stop`. Jobs still started and resumed: `$SD/Run=/rect_80mm_40passes_spinup.gcode` at
  15:38:07 (`Needs Homing -> Spindle On`), stopped at line 228, resumed at 15:38:45, stopped at line 230,
  run again at 15:40:51 and stopped at line 232. The spindle turned on each time, but Z never moved, so the
  file's depths weren't cut. Stop's `Raising Z … to 2.000mm` was refused too.
- **Then:** Remove tool at 15:42:50 (`Needs Homing -> Unloading Tool`) gave up with `Tool removal: beam
  still blocked after 150mm - stopping`, so the board didn't wait for a new bit and automatic loading
  didn't happen. At 15:47 a job started with `Idle - Tool Loaded` and the spindle tripped again 10 s in
  (`driver over-current`, issue 22).
- **Fix:** firmware. Refuse to start or resume a job (and say why) while the spindle board needs homing or
  is in Fault; ideally re-home Z as part of clearing the fault.
- **New UI must:** know the spindle board's state (the field mo is adding) and block Run and Continue
  with "Re-home Z first" while it needs homing; until the field exists, this can't be detected without
  reading log text.

## Session 2026-11-25, firmware firmwareRewrite daeb9761-dirty (with the `TS` tool-state field)

Tested from the new UI (`webui/`, `?device=machine`) on a Maslow Mini. The spindle board ran the repo's
`spindle/` code with the tool-state field and `Z_MOVE_VOLTAGE_BOOST = 0`.

| # | Area | Status |
|---|---|---|
| 24 | Spindle: Z loses its position after lowering under load; the firmware doesn't know | open, to discuss with BarbourSmith / Tristan |
| 25 | New UI: the Set Z helper's seated-height distance was a guess (20 mm) | fixed: set to 31 mm (2026-11-27) |

### 24. Z loses its position after lowering under load, and nothing notices

- **What happened:** after loading a bit (Z set to 0 at the seated position, 12:42:29), the tension was
  released (12:43:30, belts extended) and Z was jogged down. The XY board reported `MPos` Z −50.000, but
  the spindle was visibly only about 8 mm below where it started. The spindle board logged no warning, and
  the report still said `TS:3` (tool loaded, Z fine).
- **Cause (from the code):** the Mini's Z is the phase offset between the two spindle motors, driven open
  loop, with no position feedback; the only reference is the beam at the top of travel. Two ways to lose it:
  - **After the move:** once the machine is idle with the spindle off, the XY board sends `D` and the
    spindle board powers both Z drivers down (`checkPhaseHoldPowerdown`, `spindle/src/main.cpp`), to keep
    the drivers and fan cool. Nothing then holds the phase, so a load on the bit (the machine's weight
    once the bit is pushed into something, especially with slack belts) back-drives Z upward.
  - **During the move:** an open-loop motor that can't push harder skips without knowing.

  Either way the XY board keeps its own Z, and the spindle board only flags "needs homing" after an
  over-current, not after a slip like this. The next job would cut at the wrong depth.
- **Recover:** Home Z (`$Spindle/Home`) raises to the beam whatever the boards think, then sets Z 0 on
  both. Don't jog Z first.
- **Fix, to decide (spindle firmware):**
  1. Keep the Z drivers on while Z carries load: below the seated height, or while the belts are
     tensioned (costs driver heat and fan noise when idle).
  2. Hold at a low current after a move instead of fully off.
  3. Treat any release under load as a lost position (`TS:1`, needs homing), so a job asks for Home Z first.
  4. A floor on how far Z may go below the seated height, so it can't be driven hard into the work.

  Real slip detection would need position feedback the board doesn't have. Probably 1 or 2, plus 4.
- **New UI must:** nothing it can do without a signal from the firmware. Once the firmware marks the
  position lost (`TS:1`), the UI already blocks the flow with Re-home Z (the "Recovery failed" screen;
  its wording assumes a spindle fault and should be made general).

### 25. The Set Z helper's distance from the seated bit to the work is a guess

- **What it does:** the Set Z helper (`webui/`, Setup › Set Z) asks for the bit's stick-out and sets work
  Z 0 at machine Z = stick-out − 20 mm, then lowers the bit there. That assumes a seated bit's socket face is 20 mm above the work
  surface (`SEAT_TO_WORK` in `webui/src/flow/screens.js`). Nobody measured the 20 mm, and it changes with
  the spoil board, the stock and how the sled sits, so cuts can be too deep or too shallow, and the bit can be
  lowered into the work or stop above it.
- **Fix, to decide:** measure the real distance on the Mini (seat a bit, jog it to the work, read `MPos` Z),
  then work it out from a measured constant plus the spoil board and stock thickness settings. Or have the
  firmware set Z from the stick-out (the planned `setZFromStickout` command), so the UI doesn't guess.
- **Until then:** use plain Set Z (jog the bit to the work first) when the depth matters.
- **Fixed (2026-11-25):** set to 31 mm on the Mini (measured 33.5 mm, set to 30 on 2026-11-25, then 31 after a test cut on 2026-11-27: the tip landed just short of the work), now `SEAT_TO_WORK`. The sled rides on the work, so
  the spoil board and stock thickness don't change it (the note above was wrong); a tilted sled or a bit that
  doesn't seat at the same height still would.

## Session 2026-11-27, firmware firmwareRewrite (firmware update over WiFi, #1174)

Maslow Mini. The spindle board ran a test build with `Z_MOVE_VOLTAGE_BOOST = 0` and stayed powered while the
XY board was updated and rebooted.

| # | Area | Status |
|---|---|---|
| 26 | Firmware: an XY reboot while the spindle board held a fault left the machine in Hold, Z drivers and fan on | fixed in the spindle-fault-boot-hold branch, to test on the Mini |

### 26. A spindle fault already latched at boot held the machine, with the Z drivers and fan left on

- **What happened:** after the XY board rebooted, the spindle board's status line already carried a fault
  (`F:` nonzero). The XY board paused the machine as for a fault mid-cut, tried to end the job and re-home,
  and after 30 s logged `spindle fault recovery timed out (state 5) - press Stop, then re-home the Z
  before cutting`. It stayed in `Hold:0` (`MS:4`, `TS:3`), and the spindle board's Z drivers and fan stayed on.
- **Cause (from the code, `SpindleBoard.cpp`):**
  1. `_last_fault` starts at 0, so the first status line's fault looked new: a feed hold from Idle (Hold
     with the hold complete), then the mid-cut recovery.
  2. The recovery asks the hold to end the job with `rtStopFromHold`, which only the main loop's suspend
     loop (`protocol_exec_rt_suspend`) acts on. Here nothing took it up: the main loop wasn't in that loop
     (why isn't proven; most likely it was inside something during start-up that only runs
     `protocol_exec_rt_system`). When the recovery timed out it gave up and left the machine in Hold.
  3. `updateHoldState()` counted any Hold as moving, so the `D` release (power the Z drivers down) never
     went out while the machine sat in that hold.
- **Fix (firmware):**
  1. A fault already present in the first status line this board reads (and no job running) is only
     reported: `SpindleBoard reported fault N` and `SpindleBoard: the spindle board already had this fault
     when this board started - re-home the Z before cutting`. No hold and no automatic recovery; the speed is
     latched off until a deliberate M3/M4, as after any fault. The spindle board clears it as before, on a
     new speed or the first Z move after Reset Z. Chosen over running the recovery from Idle because that would re-home the Z
     by itself right after a reboot, with nobody having asked for motion, and a driver fault (`F:1`)
     blocks homing anyway.
  2. If `rtStopFromHold` is still pending 1 s after the recovery set it, the recovery ends the job itself
     (`protocol_stop_from_hold()`, the same steps the suspend loop runs, logged as `the hold did not take
     the stop request - stopping the job directly`), so it carries on to Idle and the re-home.
  3. A Hold counts as at rest once it is complete and the belts have stopped, so the `D` release goes out
     (only with the spindle off, as before).
- **New UI must:** nothing new for this case once the firmware is fixed: no hold happens, so the "holding"
  incident doesn't show. But the status report has no field for "spindle fault latched": `TS` only shows 7
  while recovering and 1 when Z needs homing. A fault present at connect therefore shows only in the log,
  and `TS` reads the spindle board's own tool state (3 here). Follow-up to decide: a `TS` code or report
  field for a latched fault, so the spindle-fault screens (`flow/incidents.js`, `toolFields` in
  `device/machine.js`) can show it at connect. That changes the report, so it needs review from
  tristan-huber or BarbourSmith.

## Still to test

Held back on 2026-11-06 so we didn't lose a good calibration before trying a cut:

- **Stop in the middle of a step,** for example during Apply tension: which state Stop leaves the board
  in, and whether the belt lengths stay known.
- ~~**A reboot while tensioned**~~ — done at 14:32 (power cycle): came back as Belts extended, lengths
  within 0.02 mm, and the page reconnected and showed Belts extended by itself.
- **Find anchors again,** to see whether the reset in issue 12 happens at the same point.
- **An OTA upload,** to see whether issue 6 repeats.

## From earlier testing (older firmware, recheck on #1132 firmware)

| Issue | Notes |
|---|---|
| Stale state after a reconnect: the page doesn't ask for the state again | Fixed in #1131; with #1132 the state is in every status report |
| PING page ID sent as a raw byte | `sendPing` was rewritten since; #1132 drops the page ID for line commands |
| The UI treats an HTTP "Error" reply as success | #1132 sends commands over the WebSocket and matches each `ok` / `error:N` |
| Retract under tension reports success with the belts still out | Finished in under 2 s and zeroed the lengths with the belts about 680 mm out. See `REWRITE.md`, Known machine behaviour |
| Partial belt restore at startup (only TL restored) | #1132 restores each belt on its own and reports unknown ones as `?` in `BL` |
| `ovf` printed for a waypoint coordinate | The waypoint coordinate log line prints `ovf` for a number |
| Stop in Alarm started a Z raise and stalled the update loop | The loop stalled for 2.7 s; Stop shouldn't command Z motion in Alarm |
