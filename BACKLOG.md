# Bug backlog

Shared list of known bugs and loose ends, worked on later. Newest priority at the top of each
section. When something is fixed, delete it here and mention it in the commit.

Format: **title** — what goes wrong, where, and how we found it.

## High: UI can silently lose sync with the machine

- [ ] **A full input queue drops lines with no reply.** `Channel::queue_push` discards whole
  lines once a channel has `4 * maxLine` (1020) bytes unread, logging only at debug level.
  The sender never gets `ok`/`error` for them, which breaks reply matching. A client must pace
  its sends (`wscommands.js` sends one at a time); answering dropped lines with an `error:`
  would make it visible.
- [ ] **An HTTP request from the dev computer drops the browser's WebSocket.** With the UI
  open through `npm run dev` (localhost:8485 → m4), one `curl "http://m4.local/command?plain=$I"`
  from the same computer closed the tab's socket (it reconnected 3 s later). Seen 2026-11-02.
  Cause not found: `/command` doesn't call `closeSessionChannels`. Could be the dev server's
  proxy or a connection limit on the ESP32.
- [ ] **Session IDs are weak and can collide across browsers.** `get_random_string`
  (`WebUIServer.cpp`) uses `rand() % ('A' - 'Z')` (modulo −25, wrong charset) and reseeds
  with `srand(time(NULL))` on every call, where `time()` is seconds since boot. Two browsers
  that first load in the same second get the same session, so connecting in one closes the other
  (each then shows the "another tab" notice, code 4001).
- [ ] **WebSocket frames are dropped silently while moving.** In a motion state a full send
  queue drops frames (`WSChannel.cpp` `send_frame`); outside motion a stalled client is
  closed after 250 ms. Only a debug line on USB serial records it. This can lose state lines,
  warnings and errors.

## Medium: belt motion

- [ ] **Motor driver faults when one belt holds the sled near its anchor.** On m4 (vertical
  frame) a job's part close to the TR anchor gave 424 "Servo fault!" warnings (DRV8876 nFAULT),
  one every ~40 ms for 38 s, with TR current ~3370 counts: TR holds the sled up against the other
  three belts. Today only a warning. Halting the job is a stopgap; something gentler is wanted
  (lower feed or a reduced-load mode near the anchors, or a work-area limit). Seen 2026-12-02,
  `test-4.gcode`, part 3 around machine (658, 275); notes `pid-tuning-2026-12-02.md`.
- [ ] **Belts pay out when position control stops at the end of a job.** At job end
  `beltsHeld()` goes false and the motors switch off. On m4 with the sled at machine (846, −170)
  TR then read 7.8 mm and BR 4.5 mm longer than their last targets. Seen 2026-12-02.
- [ ] **G1 moves run at ~0.6–0.8 × the programmed feed.** The planner applies F to the norm of the
  four belt-length deltas (`Planner.cpp:352`), and `MaslowKinematics::cartesian_to_motors` no
  longer rescales the feed, so the tool moves at F / ‖c‖ (c_i = cosine between the move and belt i).
  Measured on m4 2026-12-02: F960 cut at 590–610 mm/min XY while the belt-space norm was 968.
  Found on paper by the job-time-estimate work (`job-time-estimate-findings.md`).
- [ ] **`BE` is stale while the belts aren't held.** `MotorUnit::setpoint` only follows the
  step counters while held, so after Apply Tension (which resyncs the counters) an Idle report
  showed BE +5.6 mm on TL with nothing wrong. Seen 2026-12-02.

- [ ] **`Slow … took 4294967295 ms` warnings.** `report_slow_step` (`Protocol.cpp`) reads
  `millis()` first and `Maslow.lastUpdateMs()` second; when `update()` runs in between on the
  other core, `now - lastFed` goes negative and wraps. Seen on maslow.local 2026-12-04 at a job
  start (`Slow inline command took 4294967295 ms: ` with an empty detail). Log only, no motion
  effect; clamp the difference at 0 or read `lastFed` first.

## Medium: stopping


- [ ] **0x18 during a Maslow belt operation alarms.** Retract, extend, take slack and
  calibrate run in Home state, where a reset goes through `Homing::fail` (ALARM "Homing fail
  reset"). The motors stop at once, and the `$STOP` that follows clears the alarm, but the
  ALARM line makes the UI save the serial log and show an error. Untested on the machine;
  check whether the calibration state machine resumes or stays stopped.
- [ ] **Feed hold decelerates over the rest of the move.** STOP used to send `!`. On
  2026-10-30, `!` during a long move to the first cut slowed the machine at once, but the
  hold only completed at the end of the move ("Stopping the paused job" logged then). At
  50 mm/s² and 2000 mm/min it should stop in about 11 mm. Pause (`!`) has the same problem.
  Parked 2026-11-04: the plan is STOP + resume from the stopped line, and no Pause button. If
  that falls short, a fast hold (fix this, and park Z with the spindle off) is the fallback.

## Stop audit (2026-12-04)

Every place Stop shows, what it sends, where the machine ends up, and what the page shows next. Stop
everywhere sends 0x18, then `$STOP` once the restart banner arrives (`wscommands.js` `stop()`; 0x18
drops everything queued on this page, and `$STOP` goes ahead of anything sent after it). In Home
state (every belt step) the 0x18 alarms with `Homing Fail Reset` for a moment, and the `$STOP` that
follows sets Idle (see "0x18 during a Maslow belt operation alarms" above). Status: **OK**, **fixed**
(in this audit's change), **broken** (still), **unclear** (not provable from the code).

The rule (decided 2026-12-04): **Stop shows only when pressing it does something.** No moment on the
page has a Stop that a click leaves unanswered. `webui/src/flow/stop.js` `stopActs` decides it for
every place Stop appears: the desktop top bar (`ui/desktop.jsx`), the phone bottom bar
(`ui/phone.jsx`), each step's own Stop button (`flow/asks.jsx`), Settings › State
(`ui/modals.jsx`), and the legacy look (`ui/legacy.jsx`, whose Play/Stop row stays in place with
Stop disabled and titled "Nothing to stop"). Stop acts when there is a job (running or held), a jog
or move, a belt step (MS 1, 3, 5, 6, 8), Grbl Run/Jog/Home/Hold/Check, the spindle on, a fault
recovery, a macro sending lines, or an action this page has sent that the report doesn't show
yet. It also shows when reports go quiet but the socket is open, since the machine may be moving.

| Situation | Firmware after Stop (Maslow / Grbl) | Page shows next | Status |
|---|---|---|---|
| Retract (1) | `stopRetracting`: UNKNOWN (0), Idle | Belt lengths unknown, Retract | OK (`2f6520690`, tried on the Mini) |
| Extend (3) | was stuck in 3; with PR #1192 `stopExtending`: EXTENDEDOUT (4), Idle | Extending stopped (`extstopped`): Extend again, Retract | fixed by PR #1192; this change uses the same `result` so the two merge |
| Apply Tension (5), normal | `stopTakingSlack`: EXTENDEDOUT (4) | Belts extended: Apply tension | OK |
| Apply Tension (5), recovering belts | `stopTakingSlack`: UNKNOWN (0) | Some belt lengths known / unknown | OK |
| Find Anchors (6) | was stuck in 6 (Find Anchors, Apply Tension, Release refused there; the page kept "Measuring the frame" with only Stop). Now `stopFindingAnchors`: EXTENDEDOUT (4), anchors unchanged, `Find Anchors stopped: belt lengths kept, anchors not changed` | Find anchors stopped (`anchstopped`, new): Find anchors again, Retract | fixed |
| Release Tension (8) | was stuck in 8 (Apply Tension refused there, but the page offered it). Now `stopReleasingTension`: EXTENDEDOUT (4) from 7/4/10, else UNKNOWN (0), `Release Tension stopped` | Belts extended / Tension released | fixed |
| Idle states 0, 2, 4, 7, 10 | nothing would change | Stop was shown; now hidden | fixed |
| Job running | 0x18 stops stepping and syncs belts (Idle, no alarm); `$STOP` records `STOPPED` | Job stopped: Continue from line, Discard | OK |
| Job held (Hold) | 0x18 ends the hold (Idle); `haltMotion` clears the suspend bits | Job stopped | OK |
| Resumed job reading ahead (`$SD/RunFrom`, Check) | `skipTo` services realtime every `SKIP_SERVICE_MS`, sees the abort and returns `Reset`; the reset sets Idle | Job stopped | OK by code; not tried on the Mini |
| Jog | 0x18 stops it (Idle); queued jogs dropped on the page | same screen | OK |
| Park / Trace boundary | 0x18 stops the move; `tracePath`/`park` stop sending lines once their operation is ended; Trace reading the file sends nothing once Stop replaced it | Ready | OK |
| Move Z to work 0 | 0x18 stops the move | same screen | OK |
| Set Z's lower-to-work | Stop rejects the offset or the move, whichever is in flight; the move is never sent after a Stop | Set Z | OK |
| Tool check / Remove tool / loading a bit / Re-home Z (Mini, TS 2, 6, 5) | the spindle board runs these Z moves by itself; the XY board can only start them ('G', 'R'), so they finish at the beam or the end of travel whatever Stop does | Stop was shown and did nothing; now hidden (step buttons, top bar and Settings › State) | fixed (hidden) |
| Spindle fault recovery (TS 7) | Stop ends the held job at once (the recovery would too); the recovery still re-homes Z | Spindle fault: recovering, with Stop | OK |
| Spindle on (M3 outside a job) | `$STOP` turns it off (`stopSpindle`) | spindle off | OK |
| Macro running | `abortMacro` first: no further line is sent; 0x18 drops the one in flight | same screen | OK |
| Belt motor test (`$TEST`) | runs inside the command (under 1 s); the 0x18 acts when it returns | same screen | OK |
| Alarm | motors already off | Error screen with Clear error; Stop was shown, now hidden | fixed |
| Reports quiet, socket open ("Not responding") | 0x18 reaches the board when it next reads input; the machine may be moving | Stop was hidden (`connected` false); now shows while the socket is open (`linkOpen`) | fixed |
| Socket closed / reconnecting | nothing can carry it | Stop hidden; the lost screen says nothing reaches the machine until it reconnects | OK |
| WiFi setup screen (board on its fallback hotspot) | Stop works as anywhere | Stop was always hidden, even if another connection was moving the machine; now shows when it acts | fixed |
| Another tab took the connection / too many connections | this tab's socket is closed | Stop hidden; the screen says to use the connected tab or reconnect | OK |
| Read-only | `readOnly` is never set (every connection is equal) | n/a | OK |
| Page busy: upload, file read, queued command | the page's upload and reads are HTTP, so they don't hold the socket; 0x18 is realtime and drops queued lines | Stop acts | OK on the page; unclear on the board (whether a large HTTP upload delays reading the socket is untested) |
| Adapter | `send("stop")` is matched before any module action (none is named `stop`); it needs `m`, which exists once any socket opened | | OK |

Follow-up: try the Find Anchors and Release Tension exits on the Mini (test script in PR #1201).

## Medium: connection protocol (plan: all commands over the WebSocket)

- [ ] **A line sent while a job runs waits, then runs after the job.** While `Job::active()`,
  `Protocol.cpp` stops reading input channels, so a line that arrives then sits in the
  channel and executes when the job ends. A second `$SD/Run` (from another tab clicking Start
  in the moment before the first job shows in a status report, or a script) therefore starts
  the file again as soon as the first run finishes. The Start button now locks from the click
  until the job is reported, which covers one tab; the firmware could reject a `$SD/Run` that
  was queued behind a job. Found 2026-11-15 while fixing the slow Start button.

- [ ] **About 60 UI calls still send commands directly instead of through `machine.js`.**
  `sendCommand` / `SendPrinterCommand` calls remain in `tablet.js` (36), `grbl.js` (7),
  `controls.js` (6), `grblpanel.js` (4), `maslow.js` (4), `files.js` (2) and `restartdlg.js` (1),
  counted 2026-11-04. The agent rules (`.github/copilot-instructions.md`) say to move a feature
  over when it is changed. The rest could be done as a planned migration.
- [ ] **Rest of the connection plan.** Every line command now goes over the WebSocket
  (`wscommands.js`). Left: multi-line reads still over HTTP `plain=` (`loadConfigValues`,
  `$CO` and setting writes in `settings.js`); reconnect backoff; at most one `?` outstanding;
  later, the same layer over Web Serial (USB).
- [ ] **Jog-cancel flush can cut a line in half.** If 0x85 arrives while the polling task
  is partway through assembling a line, `flushQueuedLines` drops the rest and the fragment
  joins the next line (rejected with `error:`, no unintended motion). Fixing it means
  clearing the reader's line buffer from another task.

## Low: state machine and storage

- [x] **STOP during other belt operations leaves the in-progress state.** STOP during
  Extend, Find Anchors or Release Tension left state 3, 6 or 8 with no motion, and Extend,
  Find Anchors and Apply Tension are each refused from there, so only a retract got out of it.
  **Fixed in code (2026-12-04, Stop audit below): `Calibration::stopFindingAnchors` (6 → 4) and
  `stopReleasingTension` (8 → 4 or 0, as a finished release), called by `$STOP`; Extend (3 → 4) is
  PR #1192's `stopExtending`. Not yet tried on the Mini.**
- [x] **STOP during Retract leaves state 1 (Retracting) for good.** On the Mini (2026-12-02): Retract
  pressed by mistake with the belts on their anchors; the first STOP gave `ALARM: Homing Fail Reset`
  and the motors stopped (MC 0), but every later STOP only reset Grbl and the report stayed `MS:1`
  with Grbl Idle and the fan on, until a power cycle. STOP during Apply Tension went back to Unknown
  as it should. Retract should end in Unknown too, like `stopTakingSlack`. **Fixed in code
  (2026-12-02, `Calibration::stopRetracting`, called by `$STOP`, `2f6520690`); tried on the Mini the same day:
  Stop partway through a retract went to Unknown in about half a second, and the next Retract finished.**
- [ ] **After a stop partway through a job, Apply Tension can't recover the belts.** Belt positions
  are saved only when the machine is idle (not during a job, where a flash write would stall it), so
  after a reset or power loss mid-job the encoders are far from the saved angles (BL 1,410 counts,
  about 24 mm, on the Mini 2026-12-02) and recovery asks for a full retract. Expected with the current
  design; the UI now says so and offers Retract. Saving at a job's pauses, or a wider recovery window
  using the kinematics, would be the fix to consider.
- [ ] **`$CALRESET` from READY_TO_CUT is silently rejected.**
- [ ] **NVS state isn't tied to the config file.** Belt positions, Z and G54 are shared
  across `.yaml` setups, so switching setups keeps the old belts/Z.
- [ ] **Boot restore bypasses state-change guards** by setting `calibration.currentState`
  directly.

## Low: web UI

- [ ] **A config alarm doesn't say what's wrong or how to fix it.** Any unknown key in
  `maslow.yaml` logs "Ignored key …" and sets ConfigAlarm (`log_config_error`, `Logging.h`).
  The status report just says `Alarm`, and the UI's `$X` then fails with error 152, whose text
  says the file "may be corrupt" and suggests a power cycle, which doesn't help. Seen 2026-11-07
  after moving a machine from the Belt-stretch-compensation firmware (keys
  `beltAxialStiffness`, `sledWeight`, `calibrationPullForce`); fixed by hand-editing the file.
  Keeping the alarm for unknown keys is fine. Wanted: the UI says which keys or errors caused it
  (from a status-report or `$` field, not by parsing boot log lines) and offers a fix, e.g.
  remove the unknown keys and restart, with the original kept as a backup.
- [ ] **File sizes always show in bytes.** `formatFileSize` (`files.js`) loops with
  `for...in` over the unit array, so it gets indices, not units, and never matches a unit.
  Found reading the code (2026-11-04).
- [ ] **`buildHttpCmd` encodes every parameter.** It checks `[noEncKeys].includes(key)` (an
  array inside an array), which is never true, so the "don't encode" list does nothing
  (`httpCmdBuilders.js`). Harmless for the keys used now. Found reading the code (2026-11-04).

## Tooling

- [ ] **`web-assets/latest/` gets pre-releases too.** `release.yml` mirrors every tag into
  `web-assets/latest/`, `-exp.N` ones included, so the browser installer
  (`docs/firmware-installer/`, which reads `latest/`) and the update dialog's fallback
  (`mirrorCandidates` in `checkupdatesdlg.js`) can hand an Experimental build to someone who
  wants the stable one. Found while adding nightlies, 2026-12-01. `latest/` should only follow
  bare `vX.Y.Z` tags.
- [ ] **New `$Hostname` didn't apply after the FluidNC tab's Restart button** (2026-10-29,
  Maslow 4.1 renamed to `m4`); a power cycle applied it. The button sends `[ESP444]RESTART`
  (`restartdlg.js`), which raises `fullResetEvent` (`WebCommands.cpp`, `Protocol.cpp`) and
  should reboot the chip, so either that restart didn't run or the old name was cached on
  the computer. Not diagnosed yet.
- [ ] **Every machine is `maslow.local`, so two on one network collide.** The default
  `$Hostname` is `maslow`, and mDNS answers go to whichever board replies first. Then
  `flash-maslow.sh wifi maslow.local`, `npm run dev` and the browser can each reach a different
  machine with no warning, and a WiFi flash can land on the wrong one. Seen 2026-10-29 with a
  Maslow 4.1 (192.168.1.253) and a Unified Control Board (192.168.1.243). Work around with the
  IP, or give each its own `$Hostname`. A default like `maslow-<last 4 of MAC>`, or a board
  check in the flash script, would prevent it.
- [ ] **A failed WiFi firmware update doesn't say why, and space is getting tight.** On
  2026-11-07 a machine on v1.23.0 (Belt-stretch-compensation, 192.168.0.103) refused `/updatefw`
  with "Upload rejected, not enough space" from a failed `Update.begin()`, although its spare slot
  (2.94 MB) was bigger than our image (2.77 MB). It answered with the status line `HTTP/1.1 1`,
  which curl can't parse, so `flash-maslow.sh` only printed "Firmware upload failed (curl)", and
  the web UI's update page would hit the same refusal. USB worked. To do: show the machine's
  reason (script and UI), find why `Update.begin()` failed, and check the assumption behind WiFi
  updates that two copies of the firmware fit at once: each app slot in `max_littlefs.csv` is
  3,080,192 bytes and the firmware already uses 94.4% of it, so about 170 KB of growth is left
  before WiFi updates stop working. A size check at build time would catch it early.
- [ ] **A WiFi file upload can be stored truncated while the machine answers success.** On
  2026-12-11, `flash-maslow.sh wifi maslow.local --fs` uploaded `index.html.gz` (141,703 bytes)
  right after the firmware reboot: `POST /files` succeeded, but the machine kept 95,662 bytes, and
  only the script's read-back caught it (exit 6). The same upload a minute later stored the whole
  file. The handler does compare the `<name>S` size field, but only in `uploadEnd()`, which runs on
  the final chunk (`WebUIServer.cpp:1056-1061`, `:1416`). So the likely story is a transfer that
  stopped before its last chunk, with the partial file left in place and a success reply anyway.
  Not confirmed. It happened again on 2026-12-14, the same way (right after the firmware reboot), and
  the stored file was again exactly 95,662 bytes, so the cutoff looks repeatable, not a random
  dropout; a re-upload a minute later was whole again. A short upload leaves a broken UI on the machine (the web UI's file page would
  too). To do: find why the reply said success; delete a partial file when an upload doesn't
  finish; in the script, retry an upload once when its read-back doesn't match.
- [ ] **`flash-maslow.sh usb` is broken with esptool 5.** `pio pkg exec` runs PlatformIO's
  `tool-esptoolpy` 5.3.0 with a Python that lacks `rich_click`, and esptool 5 removed
  `--verify` (it always verifies) and renamed the options (`write-flash`, `--flash-mode`, …).
  Running `~/.platformio/penv/bin/python …/esptool.py` with the new names worked (2026-11-07).
- [ ] **Native unit tests don't build on Linux** (missing `Queue.h` in X86TestSupport).
- [ ] **One UI test fails: `maslowInfoMsgHandling is not defined`** (`maslow.test.ts:167`).
  The test calls it as a global, but `maslow.js:327` declares it as a module `const` and
  never puts it on `globalThis`. Predates the 2026-10-26 work (107/108 pass on 2026-11-04).
- [ ] **`bun test` reports an unhandled error `$STOP: disconnected`.** `wscommands.test.ts:25`
  calls `reset()`, which rejects the `$STOP` that `machine.stop()` (`machine.js:566`) queued,
  and nothing catches it. Tests still pass; seen 2026-11-17.
- [ ] **`/flash-maslow` doesn't load as a skill.** It is in `.claude/skills/flash-maslow`, but
  it was missing from the skill list in the session that created it and again on 2026-11-04.
  Flashing has been done by running `scripts/flash-maslow.sh` directly.
