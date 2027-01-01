# 36 V spindle (STM32G474) — what is untested, and a safe bring-up

Written 2026-11-17 with no board in hand: everything here compiles and the pin map matches the
netlist, but **no line of it has run on hardware**. Work through the steps in order; each one checks
an assumption the next one relies on. Stop at the first surprise.

## Board 1 results (2026-11-20, USB power only, steps 1-2.3)

- **Step 1 passed.** The ESP32-S3 arrived blank; factory image + `uploadfs` over USB worked.
  `$MBOARD` = Unified Control Board 36V, 590 mV. The config was copied from `maslow-mini-36v.yaml`.
  The USB port carries **no FluidNC console** (every Maslow build keeps USB in JTAG/serial mode, see
  `esp32s3/Console.cpp`): it shows only ROM, `printf` and panic output, and opening it resets the
  chip. Commands need WiFi: a fresh board is AP `maslow` / `12345678` at 192.168.0.1, then set the
  STA network in the web UI. Rename it (`$Hostname`): the default `maslow` clashes with other machines.
- **Step 2.1 done over the link, not SWD:** `$Spindle/G474=FLASH /file.bin` erased, wrote and
  verified 90 KB in 23 s on the first try (step 9's path; no ST-LINK needed for a blank G474). Put
  the .bin on the XY filesystem with the web UI's file upload (`POST /files`).
  - Found and fixed (82b7507da): after a flash the XY link stayed in 8E1, so every G474 line was
    garbage. `uart_mode()` passed an unzeroed config and IDF 5.5 then silently ignored the change back
    to 8N1 (the USB console shows `fnc_uart_param_config(1010): not able to power down in light
    sleep`). Maslow-Main has the same bug.
- **Step 2.2 passed:** `ready: G474 FOC, PWM 20000 Hz, update on the valley`. The `g474-bench` boot
  trace (`MSG:boot: ...` per init step) shows the link at 115200 (clock right), the ADC interrupt at
  20 kHz from TIM1 TRGO2 (40 in 2 ms, 4-5 us each with the drive off), and offset calibration within
  range on all six channels.
- **Step 2.3:** vbus 0.5 V and NTCs 29 / 26 C after fixing the slow-channel bug (1821880c2: the
  HAL's `ADC_CHANNEL_n` is a bitfield, so ADC2 had been converting PA1 = motor 1's phase A shunt
  input for "VBUS" and channel 0 for both NTCs). Current offsets are fine (means within ~10 counts of
  the zero) but **the noise is high**: `#NOISE 2000` gives sd 14-35 counts (0.15-0.36 A) on five
  channels and ~130 counts (1.35 A, range -1.7..+2.6 A) on motor 1 phase B (PA7, ADC2). All six RC
  networks are identical (1k / 100 pF, only ~1.6 MHz filtering). See step 2.4 for the cause.
- **Step 2.4 (36 V, one motor connected, drive off):** vbus 36.5 V (2.323 V at the pin); compare
  with a meter. The noise **doubled**: sd 54-60 counts on M1 a / M2 a, 26-41 on M1 c / M2 b / M2 c,
  ~280 counts (2.9 A, bursts to -970 counts = +10 A for ~4 samples) on M1 b. **Cause: U9, the
  TPS54360B 3V3 buck** (RT 200k, measured 480.7 kHz; 12V_GD is a linear BCX56 and quiet):
  - `#DUMP` shows the six channels moving together (M1 a / M1 c / M2 a / M2 c correlate +0.87..+0.98;
    M1 b anti-phase, 5x larger), so it is one disturbance on the shared ground/reference, with
    bursts every ~30-36 samples and a spectral cluster at 510-600 Hz;
  - moving the PWM to 20.2 kHz (`-D PWM_FREQUENCY_OVERRIDE_HZ=20200`) moved the line to 4222 Hz (+2nd
    harmonic at 8.44 kHz), exactly 24 x 20204 Hz - 480.7 kHz: U9's edges drifting through the ADC
    sampling instant. It grew at 36 V because SW_NODE now swings 36 V, not 4.6 V.
  - Not the slow ADC2 conversions: `#SLOW 0/1/2` give the same sd (verified after the scanf fix below).
  - Fix options (hardware): synchronize U9 to the PWM (its RT/CLK pin accepts 160 kHz-2.3 MHz; a G474
    timer at 24 x 20 kHz, phased so no edge lands in the sampling window), more RC filtering at the
    MCU pins (1k / 100 pF passes 480 kHz untouched), check ISB1's route and U9's hot-loop ground
    return against the shunt grounds, a snubber on SW_NODE.
  - Consequences now: closed-loop quality will suffer, and BRINGUP step 4's `#TRIP 6 10` would
    nuisance-trip on M1 b (bursts reach ~10 A, the comparator's 10 A threshold is 48.5 mV at the pin).
    Keep the defaults (15 A x 3 periods, 20 A comparator) for the first `#ALIGN`; its readout is now a
    100 ms average, which reads through the noise.
- **Found and fixed (G474): every numeric `#` argument was ignored.** newlib-nano was linked with float
  printf but not float scanf, so `sscanf("%f")` parsed nothing: `#TRIP`, `#IHOLD`, `#POS`, `#OBS`, `#LOG`
  silently did nothing (`#ALIGN` only worked because 0.5 V is its default). Now built with
  `PIO_FRAMEWORK_ARDUINO_NANOLIB_FLOAT_SCANF`; check any tuning command's echo after a reflash.
- **Found and fixed (G474): no drive enable ever succeeded.** `hw::enableOutputs()` read MOE back right
  after setting it, but MOE reads set only ~1 us later (break filter fDTS/8 x 8); every `#ALIGN` was
  refused with "TIM1 MOE would not set". It now polls up to 5 us and fails only on a break or timeout.
  Found with `#BRK` (break flags, MOE, SR/BDTR/AF1, comparator activity) and `#MOE` (MOE read-back timing).
- **Step 4 (`#ALIGN 0.5`, default trips, 36 V at 0.3 A limit) passed:** averaged over 100 ms,
  M1 ia +1.43 ib -0.92 ic -0.82 A, M2 ia +1.70 ib -0.70 ic -0.74 A. `SENSE_SIGN = -1` is right and each
  sense input reads its own phase (ib ~ ic ~ -ia/2; sums -0.31 / +0.26 A, within the offset/noise
  error). Both bridges carried current. The currents are above the 0.5-1.2 A estimate (R nearer
  0.3 ohm than 0.39?). Sense noise while switching = idle (all U9). ISR 14 us with both bridges
  modulating.
- **Step 5 (open loop, 1000 RPM, both motors loose, supply limit ~1 A) passed after one fix:**
  - First tries lost most link commands mid-spin (an `S0` too), then the G474 reset with "watchdog (main
    loop stalled)". Not the link: the ADC interrupt overran its 50 us period (55 us; the board record
    said it died INSIDE the interrupt), so interrupts ran back to back and the main loop never ran.
    ~20 newlib sinf/cosf/atan2f calls per interrupt were most of it. Now fast sin/cos/atan2 (error
    < 4e-7 / 1e-5 rad; sim passes, sweep unchanged: 0 slips, the same lightest-rotor / R-20 % soft
    fails), flash prefetch on, and 8 overruns in a row now turn the motors off (fault "control
    interrupt overran") instead of starving the main loop into a watchdog reset.
  - 6 s at 1000 RPM: interrupt 34 us (35 us worst since boot), 0 overruns, link fully responsive,
    `#SPIN` ramp-down and power-off clean. M1 obs negative / M2 positive (opposite senses as expected).
    M2 id ~2-3.7 A, iq ~0; M1 noisy (its phase B noise lands in dq). Flux ~1.0 (0.93-1.28). Observer
    speeds wander +-50 % around 1000 RPM (0.8 V back-EMF, noisy M1): watch the 2000 RPM hand-over
    (needs both within 10 %) in step 6.
  - Before closed loop: the U9 noise (above) and more interrupt headroom (closed loop adds work; CCM
    SRAM for the interrupt code would help).
- **Step 6 (`#SPIN 3000 8000`) did not reach closed loop: "observer did not lock at the closed-loop
  hand-over speed"** after 1.4 s at 2000 RPM; stopped cleanly, interrupt 34-36 us, 0 overruns.
  - Trip recording (XY `/spindle_trip.csv`, 2 ms samples - really 2.1 ms under load): both observers
    average the command exactly (2000 / 2002 RPM: the rotors track the I/f drive) but ripple sd ~240 RPM
    (12 %) at 33.4 and 66.9 Hz = 1x and 2x electrical (1 pole pair) on both motors, so they are inside the
    10 % band only 51-56 % of the time, never the 100 ms in a row the hand-over needs (longest 12-24 ms).
  - 1x / 2x electrical ripple is what current-measurement offset / gain errors do to the observer, and
    the ALIGN currents do not add up: ia+ib+ic = -0.31 A (M1) / +0.26 A (M2) of ~1.5 A, ib/ic up to 28 %
    off -ia/2. A fraction of a milliohm of shared copper/ground in the 5 mOhm shunt sense paths would do
    it (the same paths that let U9's noise in): check the shunt sense taps (Kelvin?), and/or calibrate
    per-phase gains in firmware (ALIGN along each phase axis, Kirchhoff sum = 0).
  - ALIGN slopes (0.05 -> 0.5 V) give R ~0.34 ohm (M1) / 0.29 ohm (M2), not the ESC1 bench's 0.39 ohm:
    `#OBS 0.31 75e-6 7.84e-3` (SI units) before the next try.
  - A fault during a `#SPIN` bench test is no longer latched into the status line's fault code: the
    XY board would otherwise run its job recovery ($STOP, then a Z re-home 'G') - motion on a bench.
- **Per-phase current gains (`#GCAL`, 2026-11-20):** 0.8 V DC vectors at 0-300 deg in 60 deg steps (rotors
  snap, nothing spins), +/- pairs remove the offsets, Kirchhoff (ia+ib+ic = 0) gives the gains.
  Board 1: M1 a 1.111 b 0.906 c 0.983, M2 a 0.889 b 1.076 c 1.035 (channels up to 11 % off: copper in
  the 5 mOhm sense paths). The pure-gain model fits to 0.001 A; an independent ALIGN now sums to
  -0.03 / -0.06 A (was -0.31 / +0.26) and both motors draw the same current. Apparent R per axis
  0.28-0.35 ohm, mean 0.32 (`#OBS 0.32 75e-6 7.84e-3`). The gains are not stored yet: re-run `#GCAL`
  or `#GAIN1` / `#GAIN2 <a> <b> <c>` after every reboot or reflash.
  - Observer at the 3 A open-loop 2000 RPM hold: speed ripple M1 12.1 -> 7.6 %, M2 11.6 -> 4.7 % (M2 now
    100 % inside 10 %); what is left on M1 is 2x electrical plus its phase B (U9) noise.
  - The hand-over lock test now averages the observer speed over 30 ms (`OBS_LOCK_TAU_S`; the rest still
    uses the 5 ms filter). With it: **"closed loop: observers locked at 2000 RPM"** - the first hardware
    hand-over (interrupt 43 us in closed loop, 0 overruns).
  - **Closed loop then oscillated and tripped:** 109 ms after the hand-over (speed ramping 2005 -> 2520)
    the M1 comparator tripped (20 A). Both motors oscillated at ~52 Hz, growing: M2 observer speed
    1100-3550 RPM, iq +-8 A at its limit, Z error to 25 deg; M1 iq -6.7..+11 A, 14.6 A peak. 52 Hz is far
    above the angle loop's designed natural frequency (~9-17 Hz with 10/0.12/100 and J 1e-5), so suspect
    the derivative term on a still-rippling observer speed (5-8 % = 10-16 rad/s -> 1-2 A of iq at
    kd 0.12; the 5 ms speed filter lags ~57 deg at 50 Hz) and M1's phase B noise, before the inertia.
    Next: lower kd / the low-speed bandwidth (`#POS`, `#POSBW`), filter the derivative, or fix the U9
    noise first.
- **Step 6.1 passed (closed loop, 3000 RPM, loose motors):** the oscillation's iq/speed swing put the
  rotor inertia at ~2-5e-6 kg m^2, not the simulation's 1e-5 (the D term alone then made a speed loop
  near 400 rad/s, above the 5 ms speed filter's 200 rad/s corner). Angle gains scaled by that ratio:
  `#POS 2.4 0.029 24` (now the defaults, with R 0.32). Simulation: stable for J 2e-6..1e-5 with R/flux
  errors (0 slips, no hunting); only the 15/36 mNm load-step Z checks fail (too soft - retune for
  stiffness once J is measured and the U9 noise is fixed). On board 1, with the `#GCAL` gains set:
  hand-over at 2000 RPM, ramp to 3000, **6.5 s in closed loop**: observers 3000 RPM +-6 % (single
  samples), id ~0, small iq (M2 -0.5..+1.9 A; M1 noisier), q voltage 2.2-3.0 V (back-EMF 2.46 V
  expected), Z error within +-4 deg, interrupt 37 us, 0 overruns; then the timed ramp-down, "open loop
  below 1500 RPM", stop. Next: step 6.2 (6000 / 9000 / 12000 RPM, measure J from a speed step),
  6.3-6.5; store the `#GCAL` gains (they are lost at every reboot).
- **Step 6.2 passed (closed loop to 12000 RPM, loose motors, ~1 A supply limit):**
  - A first try slipped 60 ms after the hand-over (M1 fell 90 deg behind): the hand-over seeded the
    angle loop's integrator and the fading d current from that instant's measured current, which on M1
    carries phase B's noise bursts (first closed-loop sample id -3.2 / iq -4.2 A while the drive held
    +3 / 0). It now seeds them from the open loop's own current vector turned by the tracked load angle:
    three hand-overs in a row clean, sim unchanged, sweep worst rotor 28 -> 21 deg.
  - `#JMEAS <rpm>` (iq averaged every interrupt: 0.5 s steady, the 500 rad/s^2 ramp, 0.5 s steady; drag
    = the mean of the two steady values) measured **J 2.9e-6 (M1) / 3.4e-6 (M2) kg m^2** over 3000->6000->
    9000->12000 RPM, repeatable to ~10 % (the simulation check reads 3.09e-6 for a 3.00e-6 model rotor).
    M2's steady drag ~0.5 A (6 mNm), roughly flat with speed.
  - 3000 / 6000 / 9000 / 12000 RPM: observers within 1 % above 6000 RPM, flux 0.93-1.07, q voltage
    2.9 / 4.7 / 7.4 / 10 V (back-EMF 0.82 V per 1000 RPM; the ~20 V limit is far off), Z error within
    +-4.4 deg, interrupt 37 us, 0 overruns; ramp-down, hand-back at 1500 RPM and stop clean.
  - Gains re-scaled to the measured J: `#POS 3.0 0.036 30` (now the defaults) ran the same sequence on
    board 1. The simulation now defaults to J 3e-6 (sweep grid 2e-6 / 3e-6 / 5e-6): 0 slips in 75 cases;
    every failure is the 15 mNm load step moving the Z ~12 deg (limit 10) - the stiffness left to win
    back once the U9 noise is fixed.
  - `#SPIN` now goes to 12000 RPM (bench).
- **Board calibration stored (2026-11-20):** `#GSAVE` writes both motors' `#GCAL` gains and the `#OBS`
  constants to a 48-byte CRC-checked record at 0x0801F800 (the board file reserves the last 4 KB);
  it loads at every boot ("calibration loaded: ..."); `#GCLEAR` erases it; both refused with the drive
  on. The XY flasher reads it before its mass erase and writes it back after the image ("stored
  calibration found; it is kept across the erase" ... "calibration restored"). Tested on board 1:
  save, reset, clear, reset, save, full reflash - image CRC (`#FLASHCRC`) intact after every erase.
  Board 1's record holds M1 1.111 / 0.906 / 0.983, M2 0.889 / 1.076 / 1.035, R 0.32.
  - **Flash banks - check before production.** The G474RB arrived with DBANK = 1 (dual bank, OPTR
    0xFFEFF8AA). In that mode bank 2 starts at 0x08040000, not at 0x08010000 as the HAL's
    FLASH_BANK_SIZE (size / 2) implies: erasing "bank 2 page 31" left the record alone, erasing bank
    1 page 63 cleared it. So on a 128 KB part the firmware above 64 KB (it is ~103 KB) and the
    record sit in bank 1's upper half, which RM0440 most likely does not guarantee on this size in
    dual-bank mode. Single-bank mode (DBANK = 0: 128 KB contiguous, 4 KB pages - the layout the
    Arduino variant assumes) is the clean setting; changing it is an option-byte write plus a full
    reflash and a re-saved calibration. cal.cpp handles both modes. `#CALDBG` shows OPTR and the
    page the record's erase uses.
  - **Board 1 is now single bank** (`#DBANK 0`, then reflash: OPTR 0xFFAFF8AA, the record's page is
    bank 1 page 31). Re-saved and checked: `#GSAVE` ("single bank, 4 KB pages"), reset ("calibration
    loaded"), full reflash keeps it, image CRC intact, closed loop at 3000 RPM.
- **Step 7 passed: both motors to 24000 RPM in closed loop** (loose motors, 36.3 V, supply limit 6 A;
  2026-11-20). ~80 s at 24000 RPM in eight runs of 6-15 s, each a full 0 -> 24000 -> 0 cycle through
  the hand-over and the hand-back; at speed no trip after the changes below, Z error within -4.5..+7.9
  deg, board NTCs 33 C at most. Final build: two 24000 RPM runs and five 6000 RPM cycles, all clean.
  What it took:
  - **Voltage headroom.** The back-EMF meets the current loops' old limit (0.95 x Vbus / sqrt(3) = 20.0 V)
    below 24000 RPM. `modulate()` now fits the three duties into the whole 0..DUTY_MAX range: centred
    while they fit, shifted down together above that (the line voltages do not change; the bottom phase may
    sit at 0, low side on all period, nothing to dead-time-compensate). The limit becomes (DUTY_MAX - dead
    time) / sqrt(3) x Vbus = 20.4-20.5 V (`voltageLimit()`, `MAX_MODULATION` 1.0 of that). Voltage demand
    against the limit on motor 2 (the clean one) - motor 1 averages the same but its sense noise adds
    peaks:

    | RPM | 12000 | 15000 | 18000 | 20000 | 22000 | 24000 |
    |---|---|---|---|---|---|---|
    | motor 2 demand | 0.49 | 0.61 | 0.73 | 0.80 | 0.87 | 0.94 |
    | motor 1 peak | 0.65 | 0.78 | 0.90 | 0.99 | 1.06 (1-2 % of periods clipped) | 1.12 (6-7 % clipped) |

    The old limit would have stopped near 22500 RPM.
  - **Field weakening** (`#FW <A> [share]`, default 3 A from 0.95 of the limit): negative d current lowers
    the q voltage by we x L x |id| - only ~0.19 V per A at 24000 RPM. At 24000 motor 2 needs none; motor
    1's noise-inflated demand winds it up to 1.4-3 A. The simulation reaches 24000 with the model's heavier
    drag (16 mNm) at 0.97 of the limit with it, 0.997 without.
  - **PWM update moved to the peak.** The duties loaded at the valley, but every write of the closed loop's
    ~35 us interrupt came after it (`STAT volts ... after-valley` counts them: all of them), so voltages
    landed 2 periods after their sample where 1.5 were compensated, and the observer and the two-shunt
    rebuild used the wrong period's voltage and duties (7 deg of frame offset at 24000 RPM in the
    simulation). Now the update is on the peak right after the sample (`update on the peak` in the boot
    line): every write lands in time whatever the interrupt's length, the delay is exactly 1.5 periods,
    and the observer and the rebuild use the voltage and duties in force (two interrupts back). The
    simulation models all three (`UPDATE=peak|valley|late`); the sweep is no worse (70/75 with only the
    known stiffness checks failing, 0 slips, worst rotor 34 deg at spin-down against 41).
  - **Over-current trips raised (U9 noise; back down once U9 is fixed).** Motor 1's comparators broke three
    times in a few minutes at 15000-18000 RPM with 20 A / 0.38 us (and 0.75 us), once ~70 ms after the
    hand-over with ~2.5 V applied, where no real 20 A can build up: the 50 us post-mortem (`#BRKDUMP`)
    showed motor 1's three phase samples summing to +5..+8 A for 250 us before it - common mode, the U9
    signature. Idle, `#CMPTEST` found no latch even at 5 A (the idle spikes are all shorter than the
    filter), comparator highs at 20 A, none from 25 A. Now 30 A and 0.75 us (`HW_TRIP_A`, `BreakFilter`
    0xC): none since. The software trip then fired once at 24000 RPM (motor 1 phase A -15.4 A for 3
    periods, on ~2.5 A of real current: motor 1's largest sample per 2 ms runs median 9 A, p99 15 A there),
    so it is 18 A x 5 periods now. The AON7264E FETs take far more for microseconds.
  - **Hand-back seeded from the closed loop's state.** One run stopped 70 ms after the 1500 RPM hand-back
    with "a rotor fell 151 deg off its reference angle in open loop": motor 2 got ~1 A of the 3 A spin
    current and its observer then read 650 RPM. `handbackToOpen()` had seeded the open-loop trims from
    that instant's measured current and last commanded voltage, both carrying sense noise (Kp passes it
    into the voltage). It now uses the closed loop's current references and integrators plus feed-forward,
    turned into the reference frame by eps - as the hand-over already did. Z error just after the
    hand-back since: -17.8..+6.9 deg over seven cycles (slip limit 150).
  - Hardware quirk: a read-modify-write of TIMx_BDTR.BKF is ignored while BKE is set (LOCK off);
    `hw::setBreakFilter()` clears BKE for the write.
  - For G-code use (step 8): the 36 V config template still has `max_rpm: 14000` and the matching
    `speed_map`; the ramp to 24000 takes ~11 s (500 rad/s^2 to 14000, 150 above), so `spinup_ms` must cover
    it. Under cutting load the q voltage rises by R x Iq (0.32 V per A): above ~22000 RPM a real load will
    lean on field weakening, which costs ~5 A of d current per volt.
- New maintenance commands: `#NOISE [samples]`, `#SLOW <0|1|2>`, `#DUMP [samples] [channel]` (consecutive
  raw samples, 16 per line; `D <channel> <first sample> <values>`), `#BRK`, `#MOE`, `#LOAD <us>` (pad the
  interrupt, drive off), `#SPIN <rpm> <ms>` (bench spin that stops itself), `#RXLOG` (last 256 link
  bytes), `#PREV` (the previous boot's record: last main-loop step, longest interrupt, CPU fault).
  `#STAT` adds uptime, reset reason, overruns, longest interrupt since boot, main-loop rate, link
  counters. `#ALIGN <V> [ms]` takes a duration (max 5 s). `#GCAL [V]` per-phase gain calibration, `#GAIN` / `#GAIN1` / `#GAIN2`, `#JMEAS <rpm>` rotor inertia
  from a closed-loop speed step, `#GSAVE` / `#GCLEAR` stored calibration, `#FLASHCRC <len>` image
  CRC-32 (zlib's, compare with the .bin), `#CALDBG` flash option bytes / record words. A CPU fault now turns both bridges
  off and sends `ERR:spindle CPU fault ... pc=...` over the link (`addr2line -e firmware.elf <pc>`).
  For high speed: `#VLOG <ms>` (one line per interval: speeds, dq currents and voltages, voltage demand /
  peak against the limit, clipped periods, field weakening, comparator highs seen by the main loop),
  `STAT volts` (the same per `#STAT`), `#FW <A> [share]`, `#TRIP <sw A> [comparator A] [motor 2
  comparator A]` (comparators up to 40 A; echoes the settings), `#BKF <0-15>` break filter (drive off),
  `#CMPTEST <A> [ms]` (drive off: would the idle noise latch a break at this threshold?), `#BRKDUMP
  [first]` (the 16 interrupts before the last fault: raw phase currents, comparator outputs, duties).
  `#SPIN` now goes to `MAX_COMMAND_RPM` (24000).

## Board 2 results (2026-11-23, USB power, 36 V, then both motors to 24000 RPM): U9 sync clock

Board 2 is a second v1.0 board (ESP32-S3 USB serial / MAC 14:63:93:28:62:6C; hostname `36vMaslow`, so
`36vmaslow.local`, 192.168.1.245 on the office WiFi; it was `maslow` for the tests below, and board 1 is the
similar-looking `maslow36v.local`) with the sync bodge from the board's REVISIONS.md: a 22 pF capacitor stood on R30 pad 1
(U9 RT/CLK) and a wire to U20 pin 57 (PB4).

- **Bring-up from blank.** Its ESP32-S3 was blank (ROM loop: `invalid header: 0xffffffff`, TG0WDT resets).
  Flashed over USB with esptool: `firmware.factory.bin` at 0x0 and `littlefs.bin` at 0x5F0000. Stage the
  filesystem first: with `PLATFORMIO_DATA_DIR=.pio/fsdata` (as `scripts/flash-maslow.sh` sets it) `buildfs`
  packs that folder, and an empty one gives an empty filesystem. Copy `FluidNC/data/*` into it. WiFi was set
  by the user through the board's `maslow` access point. Board id read 600 mV (unified36v); the config was
  created from `maslow-mini-36v.yaml`. The blank G474 took `$Spindle/G474=FLASH` first time (113 KB, ~25 s).
  Its flash is still dual bank (OPTR 0xFFEFF8AA, as shipped); board 1 was moved to single bank (above).
  No `#GCAL` record yet.
- **U9 runs on USB power.** VSUP is diode-ORed from VCC (D1) and USB 5 V (D2), so U9 switches from ~4.6 V
  with only USB connected (duty ~70 %, on-time ~1.35 us). Its alias shows on every sense channel at
  4.9-5.1 kHz (U9 at ~485 or ~495 kHz on 4.6 V; board 1 at 36 V: 480.7 kHz).
- **`#PINCAP`: the bodge is connected.** Rise time on the internal pull-up: PB4 571-576 ns, the unconnected
  PB3 / PB5 / PD2 171-235 ns, so PB4 carries ~3x their load. That fits the wire plus the capacitor into
  U9's RT/CLK pin, which is held at ~0.5 V while U9 runs. An open wire would add little; a short to ground
  would time out.
- **`#SYNC`: U9 locks.** 500 kHz on PB4 (TIM3_CH1), exactly 25 clocks per PWM period, started from TIM1's
  update at the peak. `#NOISE 4000`, drive off, no motors, sd in counts (0.0104 A/count):

  | | M1a | M1b | M1c | M2a | M2b | M2c |
  |---|---|---|---|---|---|---|
  | USB power, clock off | 34.4 | 125.2 | 22.7 | 36.0 | 21.6 | 14.9 |
  | USB power, clock on (rising edge 170 ticks after the peak) | 3.8 | 3.8 | 1.8 | 1.8 | 1.9 | 1.5 |
  | 36.4 V, clock off | 58-61 | 272-276 | 39-41 | 62-65 | 42-44 | 30-31 |
  | 36.4 V, clock on, 30 ticks (the default) | 8.9-9.3 | 21-24 | 8.5-8.6 | 7.8-7.9 | 4.9-5.5 | 6.8 |

  Locking turns U9's ripple into a fixed offset per channel (up to ~240 counts on M1b at the worst phase),
  so the clock starts at boot before the zero is measured, `#SYNC` changes are refused while the drive runs,
  and every change re-measures the zero. The offset also follows U9's input voltage: booted on USB, then 36 V
  moved M1b's zero by ~55 counts. So with the clock running the zero is measured again when the bus has moved
  by more than 4 V (`SYNC_REZERO_V`) and is steady, with the drive off. Switching the 36 V off and on with USB
  connected gave `current-sense zero re-measured: bus 4.9 -> 36.4 V` on the way up. On the way down the first
  version fired twice (36.3 -> 26.3 V, 18.0 -> 5.1 V) because the bus capacitors drain over seconds; it now
  waits until the bus moves less than 0.5 V per 100 ms for half a second. A second cycle with that version
  gave one line each way (36.4 -> 5.0 V, 5.0 -> 36.4 V), no reset of the G474, and afterwards the same zeros
  and noise as before it (means within 2.2 counts). The bus rests at ~5 V with the 36 V off and USB on.
- **The clock can never block the drive.** The zero check (2010 +-310 counts, a sense fault beyond) fails at a
  bad phase: at 36 V, phases 280-320 push M1b more than 310 counts out. `measureSenseZero` then stops the clock
  and measures without it, at boot, after `#SYNC` and after a bus change (`#SYNC` reports STOPPED). A bus
  change tries the clock again, since the offset depends on U9's input. Tested by `#SYNC 1 300`: warned,
  stopped, zero measured; `#SYNC 1` brought it back. `#NOISE` now prints the zeros: at the default phase and
  36.4 V they are 1971 / 2024 / 1972 / 1974 / 1971 / 1977.
- **Spectra** (`#DUMP 1024 <channel>`, 36 V): clock off, 55-60 % of the power on M1b and M2a sits at 4-6 kHz
  (U9's alias); clock on, that peak is gone. M2a is left with low, flat noise (sd 7.6). M1b's remainder is
  mostly bursts: runs of ~8 samples (0.4 ms) up to +267 counts with quiet samples between, likely the XY
  ESP32's WiFi bursts changing U9's load. SB1 runs over U9 on v1.0; v1.1 moves both.
- **Phase sweeps** (`#SYNC 1 <rise>`, `tools/syncsweep.py`; each step re-measures the zero, so look at sd):
  - 36 V: rms of the six sds 10-11 for a rising edge 10-40 ticks after the peak (14 at 5 and 45), a plateau of
    30-40 at 110-240, and worse than unsynchronised at 280-320 (M1b up to 361). U9 runs in discontinuous mode
    there: a short on-time, then the inductor current reaches zero and the switch node rings, so more than its
    two edges matter. The first default, 170, was a prediction from the edges alone and sat on the plateau.
  - Zero shift from the clock-off zero at 36 V (the ripple at the sample instant): M1b +50..+58 and flat across
    10-50, the other channels within +-12 (so a little timing drift does not move the zero); M1b +135..+216
    across 110-230, -211 at 270, beyond the fault limit at 280-320.
  - USB power (U9 on-time ~1.35 us): every sd <= 5.8 at 150-190 (<= 7.1 at 140 and 240-260), and rms 5.2 at 30;
    U9's edges land on the samples at 60-110 and 290-20.
  - The default is 30: in the 36 V window and quiet on USB. Check it again under motor load: the 36 V rail
    moves then, the logic load on U9 does not.
- **Phase setting.** A first build put the clock edge on the peak: the trigger starts TIM3 from 0 whatever CNT
  was preset to. `syncStart` now measures the phase against TIM1 and moves the counter (error 0, spread 0).
- **Comparators (`#CMPTEST`, 36 V, drive off, break filter 0.75 us): no difference.** No break latched at 20,
  15, 10 or 7 A with the clock on or off, and the comparator outputs read high about as often either way (at
  15 A: 70-96 of ~135 000 reads on motor 1). The clock moves the sampled noise, not the analog spikes the
  filter already rejects. Board 1's comparator trips came while switching at 24000 RPM; keep the raised trips
  (30 A comparators, 18 A x 5 software) until a spin with the clock shows the margin. The software trip works
  on samples, so it is the one the clock should let come back down (15 A x 3).
- **Spinning, both motors loose, 36.2 V** (2026-11-23, `tools/spinab.py`: 3 s of `#VLOG 200` and 3 x 20000-sample
  `#NOISE` at speed per run). Steps 4-7 on board 2 first:
  - `#ALIGN 0.5`: M1 +1.42 / -0.86 / -0.81 A, M2 +1.70 / -0.69 / -0.73 A (board 1: +1.43 / -0.92 / -0.82, +1.70 /
    -0.70 / -0.74). `#GCAL`: M1 1.111 / 0.905 / 0.984, M2 0.886 / 1.078 / 1.037, apparent R 0.28-0.35 ohm,
    stored with `#GSAVE` (dual bank). Board 1's gains are 1.111 / 0.906 / 0.983 and 0.889 / 1.076 / 1.035: the
    same to the third decimal, so the per-phase gain errors come from the v1.0 layout (sense routing), not from
    part tolerances. They could be the firmware's defaults for v1.0; v1.1 moves SB1, so measure it again there.
  - Open loop 1000 RPM, closed loop 3000 (locked at 2000, handed back at 1500), then 6000, 12000, 18000, 24000:
    no fault in 15 spins. One interrupt of 51 us at each hand-over to closed loop counts as an overrun (one per
    spin, never in a row); otherwise 44-45 us longest, as on board 1 (30-31 us and no overrun since the
    change in "Rough running" below).
  - `#NOISE` now also gives each motor's **phase sum** (gain-corrected amps). A star motor's currents sum to
    zero, so it is the measurement's own error, also while the motors run (the channels then show real current).

  | RPM | clock | Z error deg | iq sd A, M1 / M2 | M1 demand mean / peak | M1 clipped | phase-sum sd A, M1 / M2 | M1 phase-sum extremes A | largest sample A, M1 / M2 |
  |---|---|---|---|---|---|---|---|---|
  | 0 (off) | on | | | | | 0.26-0.28 / 0.15 | -2.5..+2.3 | |
  | 0 (off) | off | | | | | 2.15 / 0.91 | -8.4..+2.7 | |
  | 3000 | on | -10.5..+6.3 | 0.47 / 0.13 | 0.121 / 0.155 | 0 | 0.30 / 0.18 | -1.9..+2.3 | 2.9 / 1.6 |
  | 3000 | off | -5.0..+1.3 | 1.09 / 1.07 | 0.117 / 0.290 | 0 | 2.15 / 0.94 | -9.9..+3.2 | 10.5 / 3.6 |
  | 6000 | on | -4.2..+1.9 | 0.39 / 0.15 | 0.252 / 0.277 | 0 | 0.30 / 0.24 | -2.2..+2.4 | 3.4 / 1.5 |
  | 12000 | on | -1.4..+0.9 | 0.23 / 0.11 | 0.496 / 0.524 | 0 | 0.48 / 0.40 | -2.4..+2.6 | 4.3 / 2.1 |
  | 12000 | off | -1.9..+2.0 | 1.24 / 0.99 | 0.491 / 0.642 | 0 | 2.19 / 1.00 | -9.9..+3.4 | 12.2 / 4.0 |
  | 18000 | on | -3.2..+1.4 | 0.20 / 0.20 | 0.742 / 0.772 | 0 | 0.60 / 0.56 | -2.2..+2.0 | 4.3 / 3.1 |
  | 24000 | on (3 runs) | -5.0..+4.1 | 0.36-0.53 / 0.21-0.40 | 0.91-0.97 / 1.004-1.007 | 0.00-0.01 % | 1.0-1.1 / 0.62-0.65 | -4.9..+2.6 | 8.6-9.6 / 4.4-4.5 |
  | 24000 | off (2 runs) | -6.0..+3.2 | 1.67-2.41 / 0.55-1.02 | 0.96 / 1.135-1.152 | 5.5-5.8 % | 2.4 / 1.15-1.17 | -10.8..+3.4 | 13.2-14.4 / 6.2-6.5 |

  - With the clock the measurement error while spinning is 2-7 times smaller (phase-sum sd), the torque-current
    ripple 2-10 times smaller, and at 24000 RPM motor 1 no longer clips: 0.00-0.01 % of the periods against
    5.5-5.8 % without it (board 1, never synchronised: 6-8 % and a peak demand of 1.12-1.13, the same as board 2
    with the clock off). Motor 1 still sits at the voltage limit there with 1.9-3.0 A of field weakening.
  - The Z error is no better with the clock at 3000 RPM (three other runs with it on: +3..+8 deg): down there it
    follows the observers, not the sense noise.
  - The phase-sum error grows with speed with the clock on too (motor 1: 0.30 A at 3000, 1.1 A at 24000), and at
    24000 motor 1's phase b reads 1.8 A rms against 2.8-3.5 on a and c. Likely the bridge's own switching near the
    sample as the duty nears the limit (the low side of one phase is on only briefly there). Not looked into.
  - **Trips.** The largest single phase sample at 24000 RPM is 8.6-9.6 A with the clock and 13.2-14.4 A without
    (motor 1, on ~3-5 A of real current). With `#TRIP 15 20` (the original thresholds: software 15 A, here x 5
    periods, comparators 20 A, break filter 0.75 us) a 24000 RPM run passed with the clock, the comparators
    reading high 9 times in 33000 main-loop reads; it also passed once without the clock (largest sample 13.2 A:
    1.8 A of margin). The defaults stay at 18 A x 5 and 30 A: the same firmware runs boards without the capacitor.
    With the clock there is room for 15 A x 3 again; under cutting load the real current comes on top.
- New commands: `#SYNC` (status), `#SYNC 1 [rise ticks]`, `#SYNC 0` (PB4 driven low); `#PINCAP [reps]`
  (drive off), `#SCOPE <motor> [n]`, `#DTC <ns> [knee A]`. `#NOISE` adds the zeros, the phase sums and the
  control signals' ripple. PB4 is now driven low from `hw::init` (UCPD1
  dead-battery pull-down disabled first). `tools/syncsweep.py` (phase sweep) and `tools/spinab.py` (one bench
  spin with the clock on or off, with a summary).

## Rough running: dead-time compensation and interrupt time (board 2, 2026-11-23)

After the sync clock the motors still ran rough. Both motors loose, 36.3 V, clock on, about 3000-6000 RPM (one
check at 12100). `docs/rough-running-torque-command.html` shows the torque command before and after.

**How it was found.** `#VLOG`'s 200 ms lines are a whole number of turns apart at any multiple of 300 RPM, so they
show the same rotor angle every time and hide whatever repeats per turn (the "iq sd" column in the spin table
above has that flaw). Use an odd speed (3070, 6130), `#NOISE` (now with the angle error's, the observer speed's
and the torque command's ripple, and the per-phase DC currents via `tools/ripple.py`) and `#SCOPE <motor>`
(1024 rows of one motor's flux, angle error, speed estimate, iq_ref, iq, id; `tools/scope.py` splits them into
1x, 2x, 3x, 4x and 6x per turn).

**What it was: once per turn.** At 3070 RPM in closed loop, as shipped (250 ns, knee 0.2 A, R 0.32):

| once per turn | motor 1 | motor 2 |
|---|---|---|
| angle error (reference - observer) | +-8.5 deg | +-12.2 deg |
| observer speed | +-242 RPM | +-346 RPM |
| torque command iq_ref (its mean: -0.27 / +0.17 A) | +-1.00 A | +-1.43 A |
| observer flux circle off centre | 8 % | 18 % |
| DC current in the windings | 0.51 A | 0.60 A |

2x per turn was a fifth of that, 3x and 6x nothing: not dead-time harmonics, not the two-shunt sectors.

**Cause: the dead-time compensation.** Sweeping `#DTC` at 3070 RPM (knee 0.2 A):

| compensation | DC current A, M1 / M2 | angle error sd deg | iq_ref sd A |
|---|---|---|---|
| 0 | 0.03 / 0.02 | 1.2 / 0.8 | 0.15 / 0.10 |
| 125 ns | 0.15 / 0.26 | 2.2 / 4.1 | 0.26 / 0.49 |
| 250 ns (was the default) | 0.51 / 0.60 | 6.5 / 8.9 | 0.77 / 1.05 |
| 375 ns | 0.80 / 0.92 | 10.4 / 13.6 | 1.23 / 1.60 |
| 500 ns | 0.99 / 1.23 | 13.3 / 18.1 | 1.58 / 2.14 |

The compensation adds a voltage along each phase's own current: below its knee it is a negative resistance of
(its size in volts) / knee. 250 ns is 0.18 V at 36.4 V, so 0.9 ohm against ~0.28 ohm of winding: any DC current
grows until the compensation saturates, at 0.18 V / R = ~0.57 A - the DC current measured. That current drags the
observer's flux off centre (nothing but the clamp re-centres it), the angle estimate wobbles once per turn, and
the angle loop's P and D terms turn the wobble into torque.

**Its real size: 90 ns.** Standstill sweep, `#ALIGN` 0.2-1.2 V (no compensation in that mode), six points per motor:
V = 0.257 ohm x I + 0.086 V (motor 1), 0.269 ohm x I + 0.088 V (motor 2), on the phase A axis. The offset is 4/3
of the per-phase loss: 0.065 V = 90 ns at 36.4 V, not 250. And R is ~0.26 on that axis, ~0.28 as the mean of the
three phases (phase A is the lowest in `#GCAL`): the 0.32 in use was `#GCAL`'s V / I at 0.8 V, dead-time loss
included.

**New defaults: 90 ns, knee 1.0 A (`#DTC <ns> [knee A]`), R 0.28.** Size and knee together at 3070 RPM:

| compensation, knee | DC current A, M1 / M2 | angle error sd deg | iq_ref sd A |
|---|---|---|---|
| 250 ns, 0.2 A | 0.51 / 0.59 | 6.5 / 8.7 | 0.77 / 1.04 |
| 250 ns, 1.0 A | 0.07 / 0.17 | 1.5 / 3.0 | 0.18 / 0.36 |
| 130 ns, 0.2 A | 0.14 / 0.27 | 2.1 / 4.3 | 0.25 / 0.52 |
| 130 ns, 1.0 A | 0.03 / 0.04 | 1.3 / 1.2 | 0.16 / 0.15 |
| off | 0.02 / 0.02 | 1.2 / 0.8 | 0.15 / 0.10 |

From a fresh boot with the new defaults: 3070 RPM angle error sd 1.3 / 0.9 deg and iq_ref sd 0.17 / 0.11 A (were
6.5 / 8.8 and 0.77 / 1.04); 6130 RPM 1.4 / 1.6 deg and 0.24 / 0.28 A (were 3.1 / 4.5 and 0.51 / 0.77); open loop
at 1300 RPM 4.9 / 3.3 deg (7.2 / 4.4 with the old values). The flux constant stays 7.84 mWb: 8.0 helps motor 1
and hurts motor 2. **A board's stored calibration overrides R:** on board 2 `#OBS 0.28 75e-6 7.84e-3` and `#GSAVE`
are done; board 1 still has 0.32 stored.

**What is left** at 3070 RPM: 2x per turn, +-1.4 / +-0.9 deg and +-0.18 / +-0.12 A of torque command, and on motor 1
4x (+-0.6 deg: its flux is ~3 % above the constant, so the clamp clips it). Unequal phase resistances would give
2x of this size (`#GCAL`: phase A 0.28-0.30 ohm, B and C 0.33-0.35); not tested. Open loop below 2000 RPM still
swings +-8 deg peak to peak: the rotor on its current vector, as before.

**The control interrupt was at its limit.** It took 44-45 us of the 50 us period in closed loop (the next sample
is ready ~48.7 us after the interrupt starts). Two things showed it: a first version of the ripple statistics
(all ten signals in every interrupt) overran eight times in a row and the overrun protection stopped the drive;
then a build with one more line in the modulator starved the main loop during a `#NOISE` capture and the
watchdog reset the chip (the motors coast in both cases). About 30 calls per interrupt went to the library's
`fminf` / `fmaxf` / `sqrtf`. `#pragma GCC optimize("O3", "fast-math")` in foc.cpp makes them inline: closed loop
30-31 us, open loop 28 us, the hand-over interrupt 35 us (was 51, one overrun per spin), no overruns since.
The capture tools now cost one signal (`#NOISE`) or half a row (`#SCOPE`) per interrupt. The program is at 95 %
of the flash (121 KB of 127 KB) in the bench build.

**Up to speed with the new values** (`tools/spinab.py`, clock on, same day): no fault, no overrun, interrupt 31 us.

| RPM | largest phase sample A, M1 / M2 | phase rms A, M1 / M2 (was) | M1 demand mean / peak | M1 clipped | M1 field weakening |
|---|---|---|---|---|---|
| 12100 | 3.1 / 1.5 (was 4.3 / 2.1) | 0.59-0.77 / 0.44-0.64 (0.89-1.06 / 0.75-0.93) | 0.498 / 0.534 | 0 | 0 |
| 18070 | 3.5 / 2.5 (was 4.3 / 3.1) | 1.09-1.24 / 0.83-1.03 (1.42-1.62 / 1.15-1.22) | 0.738 / 0.771 | 0 | 0 |
| 24000 | 8.4 / 4.1 (was 8.6-9.6 / 4.4-4.5) | 1.55-3.27 / 1.20-1.47 (1.79-3.53 / 1.36-1.75) | 0.965 / 0.987 | 0 % | 2.95 A |

Motor 1 at 24000 still runs at the field-weakening limit (3 A); unchanged by this. **Not tested yet:** load and
board 1.

## What is left at 20000 RPM (board 2, 2026-11-23, new dead-time values, clock on, loose motors)

Two spins at 20030 RPM (not a multiple of 300), `tools/ripple.py` + `#SCOPE`; both agree within ~10 %.

| repeating per turn | motor 1: 1x | 2x | motor 2: 1x | 2x |
|---|---|---|---|---|
| angle error (reference - observer), deg | 1.5-1.8 | 1.5-1.6 | 3.4-3.8 | 1.3 |
| observer speed, RPM | 51-60 | 51-52 | 115-127 | 44-45 |
| torque command iq_ref, A | 0.27-0.32 | 0.27-0.28 | 0.61-0.68 | 0.24 |
| measured iq, A | 0.04-0.08 | 0.85-0.88 | 0.49-0.53 | 0.36 |
| measured id, A | 0.82-0.95 | 2.2 | 1.6-1.8 | 1.6 |

- **The motors carry ~1.2-1.5 A rms per phase to deliver 0.1-0.3 A of torque current.** id swings +-1.6-2.2 A (sd
  1.7 A on both motors) and iq +-0.4-0.9 A, at 333 and 667 Hz. Phase rms against speed, unloaded: 0.2 A at 3070,
  0.25-0.36 at 6130, 0.6-0.8 at 12100, 1.1-1.2 at 18070, 1.2-1.5 at 20030: it grows with the back-EMF.
- **Once per turn = the observer's angle wobble times the back-EMF.** The current loop builds its voltage in the
  observer's frame; a frame that wobbles by d radians turns the 16.4 V vector by d, a d-axis error of d x 16.4 V
  against 0.58 ohm (winding + current loop at 333 Hz). Predicted id from the measured wobble: 0.76 A (motor 1),
  1.72 A (motor 2); measured 0.82 and 1.60. The rotor itself cannot follow at 333 Hz: the wobble is estimate error.
  It comes from the flux circle sitting off centre: 1.8-2.7 % (motor 1), 4.8-6.1 % (motor 2). Motor 2's flux reads
  0.972-0.976 of the constant at this speed, so the clamp lets its circle float; its offset and DC current
  (0.61 -> 0.76 A) crept up over the ~70 s of the two spins. Motor 1 reads 1.005-1.008 and sits on the clamp.
- **Twice per turn is more than the wobble explains** (predicted 0.9 / 0.8 A of id, measured 2.2 / 1.6 A), and the
  angle's 2x term is the same 1.3-1.6 deg at 3070 and at 20030 RPM. That points at an asymmetry of fixed relative
  size, about 5 % - the three phases' back-EMF, or the inverter side - which the current loop (~420 Hz) cannot
  hold down at 667 Hz. Not separated yet.
- 3x, 4x and 6x are small (id 3x 0.5-0.6 A is the largest). The phase-sum error is 0.68-0.70 A sd on both motors.
- Next, in order: a tracking filter between the observer and the control frame (angle and speed), so neither the
  transforms nor the angle loop's D term see the ripple; re-centre the flux (drift correction, a flux constant
  per motor); then the 2x term (a resonant term in the current loop, or more current-loop bandwidth: `#CUR`).
  The first two are done: next section.

## A smoother angle estimate: tracking filter, re-centring, pattern learner (board 2, 2026-11-23, loose motors)

Three pieces between the flux observer and the control, each with a bench switch (`config.h` has the reasoning):

| piece | default | command | what it does |
|---|---|---|---|
| tracking filter | 80 Hz | `#PLL <Hz>`, 0 = off | a second-order loop follows the observer's angle; its angle is the control frame, its integrator the speed |
| re-centring | 0.5 per radian | `#OBSK <gain>`, 0 = off | pulls the flux estimate's length to the flux constant, so the circle cannot sit off centre |
| pattern learner | 0.05 per radian | `#HARM <gain>`, 0 = off; `#HARM` prints | learns what repeats once and twice per turn in the observer's angle and takes it out |

Same spin at each speed, `tools/ripple.py`, motor 1 / motor 2. "old" = `#PLL 0;#OBSK 0` (the estimator as it was).

| RPM | setting | angle error sd, deg | torque command sd, A | measured iq sd, A | measured id sd, A | phase current rms, A | DC current, A |
|---|---|---|---|---|---|---|---|
| 3070 | old | 1.24 / 0.87 | 0.16 / 0.11 | 0.23 / 0.13 | 0.17 / 0.08 | 0.22 / 0.14 | 0.03 / 0.02 |
| | filter + re-centring | 1.34 / 1.02 | 0.19 / 0.15 | 0.25 / 0.16 | 0.17 / 0.09 | 0.24 / 0.16 | 0.04 / 0.03 |
| | all three (default) | 0.32 / 0.22 | 0.03 / 0.02 | 0.20 / 0.10 | 0.16 / 0.08 | 0.20 / 0.12 | 0.02 / 0.04 |
| 6130 | old | 1.21 / 1.68 | 0.21 / 0.29 | 0.24 / 0.26 | 0.30 / 0.20 | 0.28 / 0.24 | 0.04 / 0.05 |
| | filter + re-centring | 0.83 / 0.73 | 0.17 / 0.14 | 0.22 / 0.14 | 0.26 / 0.15 | 0.24 / 0.15 | 0.05 / 0.08 |
| | all three (default) | 0.25 / 0.18 | 0.03 / 0.02 | 0.23 / 0.13 | 0.22 / 0.12 | 0.23 / 0.13 | 0.05 / 0.07 |
| 12100 | old | 1.43 / 2.01 | 0.25 / 0.36 | 0.41 / 0.34 | 0.91 / 0.68 | 0.71 / 0.54 | 0.06 / 0.16 |
| | filter + re-centring | 0.54 / 0.49 | 0.11 / 0.10 | 0.44 / 0.26 | 0.60 / 0.36 | 0.53 / 0.32 | 0.07 / 0.12 |
| | all three (default) | 0.24 / 0.15 | 0.03 / 0.02 | 0.48 / 0.29 | 0.53 / 0.30 | 0.51 / 0.30 | 0.08 / 0.13 |
| 20030 | old | 2.22 / 2.79 | 0.39 / 0.49 | 0.61 / 0.52 | 1.82 / 1.59 | 1.36 / 1.18 | 0.54 / 0.71 |
| | filter + re-centring | 0.46 / 0.52 | 0.08 / 0.08 | 0.73 / 0.50 | 0.98 / 0.66 | 0.86 / 0.59 | 0.07 / 0.09 |
| | all three (default) | 0.26 / 0.38 | 0.03 / 0.05 | 0.74 / 0.51 | 0.92 / 0.60 | 0.83 / 0.56 | 0.03 / 0.14 |

- **The torque command is flat now**: 0.03 / 0.02-0.05 A sd at every speed (was 0.16-0.39 / 0.11-0.49). In the angle
  the control uses, what repeats once or twice per turn is under 0.04 deg at 20030 RPM and under 0.2 deg at 3070.
- **At 20030 RPM the motors carry 0.83 / 0.56 A rms per phase unloaded, was 1.36 / 1.18** (copper loss -63 % /
  -77 %), and the DC current is gone (0.54 / 0.71 -> 0.03 / 0.14 A).
- **The measured torque current still ripples as before** (iq sd 0.74 / 0.51 A at 20030). It is twice per turn:
  iq +-0.99 / +-0.65 A and id +-1.14 / +-0.66 A at 667 Hz, plus id +-0.55 / +-0.45 A three times per turn. That is
  the phases' own asymmetry driving current the ~420 Hz current loop cannot hold down, not the estimate. The
  twice-per-turn term in the current loop is the next section.
- **What the learner finds is the same at every speed and from run to run**: twice per turn 1.37-1.56 deg at
  -162..-167 deg (motor 1) and 0.92-1.01 deg at -60..-67 (motor 2); once per turn 0.2-0.7 deg (motor 1, wanders at
  3070 RPM) and 0.6-0.9 deg (motor 2). The twice-per-turn figures match the captures taken before it existed.
  Learning rates 0.02, 0.05 and 0.1 gave the same result at 3070 and 20030 RPM.
- **The filter alone does little at low speed**: at 3070 RPM once per turn is 51 Hz, inside an 80 Hz filter, and
  the old 5 ms speed filter was a little quieter (table). The learner is what works there.
- **A 30 Hz tracking filter is unstable.** A 1000 RPM step at 3070 RPM (500 rad/s^2): fine at 50 and 80 Hz and
  with the old estimator (angle error +-1.7-2.4 deg, settled in ~100 ms; the same with the learner on); at 30 Hz
  the angle loop oscillated, a rotor slipped 90 deg and the slip protection stopped the drive. The filter's lag
  takes the D term's damping away (59 deg at the angle loop's 17 Hz with 30 Hz, 24 deg with 80).
- **The first learner ran away.** It learned from the tracking filter's own error; at 3070 RPM it built a false
  12.6-13.5 deg once-per-turn pattern within ~10 s (angle error sd 13-16 deg, torque command sd 1.7-2.2 A; the
  spin ended normally). Below the filter's bandwidth that error is turned by more than 90 deg against the
  pattern. Now it learns against the reference angle, only above 2500 RPM, 0.05 rad per coefficient at most.
- **Interrupt time**: 32 us without the learner, 36 us with it (longest seen since boot 39-40 us; the next sample
  is ready at ~48.7 us). Both motors' learners in one interrupt took 39 us, so they take turns.
- Starts through the hand-over at 2000 RPM and stops through the hand-back at 1500 RPM: 8 spins with the filter
  and re-centring on, 3 of the starts and 3 of the stops with the learner on too. No fault, no interrupt overrun.
  Flash: 123892 of 126976 bytes in the bench build.

**Not tested:** load (a cut), a Z move while spinning, above 20030 RPM with these on, and board 1.

## Twice-per-turn current compensation (board 2, 2026-11-24, loose motors)

The motors' three phases are not equal, so the back-EMF has a small part that turns backward (negative
sequence): 3.2 % of the main one on board 2's motor 1, 1.8 % on motor 2. In the rotor's frame that is a voltage
turning backward at twice the rotor's speed - 0.52 / 0.29 V at 667 Hz at 20000 RPM - and the ~400 Hz current
loops cannot hold against it. The drive now adds the opposite voltage, `we x flux x e^(-j 2 theta)`, and learns
that flux from the current error (`config.h` `CUR2_GAIN`, `foc.cpp` `cur2Gain`). `#CUR2 <gain>` sets the
learning rate (default 0.05 per radian turned, 0 = off and forgotten); `#CUR2` prints what each motor has
learned. It learns in closed loop above 2500 RPM, holds below, and every start learns afresh (~3 turns).

`tools/ripple.py`, off and on in the same spin, motor 1 / motor 2. The backward current is the part of
`id + j iq` that turns backward twice per turn in a `#SCOPE` capture (`tools/scope.py` prints it now).

| RPM | compensation | backward current, A | measured iq sd, A | measured id sd, A | phase current rms, A | learned flux: % of the flux constant at deg |
|---|---|---|---|---|---|---|
| 3070 | off | 0.047 / 0.028 | 0.19 / 0.10 | 0.16 / 0.08 | 0.24 / 0.20 | |
| | on | 0.002-0.006 / 0.000-0.004 | 0.19 / 0.10 | 0.15 / 0.08 | 0.24 / 0.19 | 2.7-3.0 at -118..-125 / 1.8-2.0 at +156..+163 |
| 6130 | off | 0.196 / 0.113 | 0.23 / 0.13 | 0.22 / 0.13 | 0.25 / 0.16 | |
| | on | 0.006 / 0.003 | 0.19 / 0.10 | 0.16 / 0.10 | 0.22 / 0.13 | 3.0-3.2 at -112..-115 / 1.7-1.9 at +159..+163 |
| 12100 | off | 0.662 / 0.379 | 0.48 / 0.30 | 0.53 / 0.30 | 0.51 / 0.32 | |
| | on | 0.004 / 0.002 | 0.18 / 0.12 | 0.20 / 0.16 | 0.22 / 0.17-0.22 | 3.2 at -109..-111 / 1.7-1.8 at +159..+161 |
| 20030 | off | 1.09 / 0.68 | 0.74 / 0.52 | 0.93 / 0.60 | 0.84 / 0.56 | |
| | on | 0.001-0.004 / 0.001-0.006 | 0.19 / 0.22 | 0.44 / 0.38 | 0.35 / 0.32 | 3.1-3.2 at -103..-106 / 1.7-1.8 at +153..+155 |

- **The backward current is gone at every speed.** At 20030 RPM the motors carry 0.35 / 0.32 A rms per phase
  unloaded, was 0.84 / 0.56 (copper loss -83 % / -67 %; with the estimator of two days ago it was 1.36 / 1.18 A),
  and the measured torque current ripples 0.19 / 0.22 A sd, was 0.74 / 0.52.
- **What it learns is a property of each motor**: the same size at every speed and from run to run, its angle
  moving ~17 deg (motor 1) and ~6 deg (motor 2) between 3070 and 20030 RPM. It agrees with the twice-per-turn
  wobble the observer's pattern learner finds (1.4-1.6 deg = 2.4-2.8 %, 0.9-1.0 deg = 1.6-1.8 %).
- **The loop model it learns through is right within 8 % and 10 deg** at all four speeds, both motors (they turn
  opposite ways): the flux the model works out from an "off" capture's backward current against the flux then
  learned. That is the margin: the learning converges while the model's phase is within 90 deg of the truth.
  Learning rates 0.02, 0.05 and 0.1 learned the same flux.
- **Speed changes**: ramping between 6130 and 12100 RPM (500 rad/s^2) the backward current stays under 0.03 A.
  A 1000 RPM step at 3070 RPM moves the angle error +-1.6-2.3 deg with it on and off alike.
- **Starts, stops, hand-overs** on boot defaults (learning from 2500 RPM in the ramp): runs to 3070, 6130,
  12100 and 20030 RPM, three start / stop cycles at 6130, and one spin that dropped to open loop at 1000 RPM
  and came back up twice (the flux is kept through open loop). No fault, no interrupt overrun.
- **Two minutes at 20030 RPM** (30 measurements, the build in this commit): the learned flux stayed at
  3.1-3.2 % at -103..-106 deg / 1.7-1.9 % at +152..+155, phase current 0.33-0.37 / 0.33-0.34 A rms, no fault.
- **22000 and 24000 RPM** (one staged spin 20030 -> 22000 -> 24000, 49 s at 24000 with 11 measurements and a
  capture of each motor): no fault, no interrupt overrun, 38 us. At 24000 the backward current is 0.002 /
  0.028 A and the learned flux is what it is below (3.1-3.3 % at -108..-113 deg / 1.8-1.9 % at +143..+147;
  at 22000 3.1 % at -104 / 1.9 % at +151), although motor 1 is at the voltage limit there: demand 0.93-1.01
  of it, field weakening at its 3 A limit for the first half minute (2.2 A by the end), 0-78 of each 10000
  periods clipped (0.13 % of the run), 2.25 A rms per phase. Motor 2: demand 0.90-0.97, field weakening 0.4 A
  falling to none, no clipping, 0.49 A rms. Measured iq sd 0.22-0.59 / 0.22-0.33 A (0.25 / 0.25 at 22000,
  0.20 / 0.23 at 20030 in the same spin), id sd 0.46-0.82 / 0.46-0.79 A, of which three times per turn
  +-0.78 / +-0.80 A; angle error sd 0.3 / 0.4-0.5 deg; the two rotors within 0.7 deg of each other; board
  32 / 27 -> 38 / 33 C. Two things to look into:
  1. From cold, motor 1 needs more than the 36 V bus gives at 24000 RPM, unloaded (its flux reads 1.3 % over
     the constant, motor 2's 2.4 % under; the compensation's own voltage is another +-3 % twice per turn).
     Its torque current is at its roughest then, and changes from second to second. In a second spin 12
     minutes later (29 s at 14000 RPM, 14 s each at 20030 and 22000, 15 s at 24000) it needed 1.0-1.4 A of
     field weakening at 24000, clipped 15 periods of 300000, and its iq sd was 0.24-0.25 A (motor 2
     0.27-0.28). Why it needed at least 0.4 V less is not established (a warmer motor: weaker magnets, less
     drag?). That spin, iq sd then id sd (A): 14000 0.17-0.20 / 0.14-0.15, 0.23-0.24 / 0.19-0.20; 20030
     0.18-0.20 / 0.22-0.23, 0.43-0.44 / 0.38-0.39; 22000 0.20-0.22 / 0.24-0.25, 0.51-0.52 / 0.47-0.48; 24000
     0.24-0.25 / 0.27-0.28, 0.49-0.50 / 0.52-0.53. At 14000 RPM the phases carry 0.24 / 0.19 A rms and id
     three times per turn is +-0.25 / +-0.16 A.
  2. Motor 1's torque command grows with its field-weakening current, ~0.15 A per A (-0.36 A at 22000 RPM
     with none, -0.94 A at 24000 with 3.1 A, -0.60 A with 2.35 A; second spin -0.18 A, and -0.40 A with
     1.3 A), and both motors' d voltage reads +1.0 / +0.7 V at 14000 RPM and +1.8-2.0 / +1.2-1.6 V at 20030
     where the model expects next to none. Both fit a control frame ahead of the rotor by 40-60 us of turning
     (4-5 deg at 14000 RPM, 8-9 deg at 24000): about one PWM period. Not confirmed: no look at the code or a
     test for it yet. (`#VLOG 500` lines are single samples: at 24000 RPM they land on the same rotor angle
     every time, at 14000 and 22000 on three angles, so their d and q values are not means there. Use
     `#NOISE` or a capture.)
- **What is left at 20030 RPM** (captures): id three times per turn +-0.56 / +-0.47 A, as before; motor 2's iq
  once per turn +-0.25 A; ~0.20 / 0.14 A rms of the rest. The three-times part sits on the d axis only and
  grows faster than the speed (0.02 / 0.01 A at 3070 RPM, 0.05 / 0.03 at 6130, 0.19 / 0.11 at 12100), and
  motor 2's average torque current reads 0.13 A of braking at 12100 and 20030 RPM, which a motor turning
  steadily cannot have. Both look like the current measurement at high duty (short low-side time), not
  current: find that out before compensating it the same way - a term here would put the opposite into the
  real current.
- **Kicks, with the compensation on and off alike**: about once or twice a minute a rotor falls 2-4 deg behind
  for a few tens of ms (motor 1 mostly: that second's angle error spans 3-4 deg against 1.5-2.5, the torque
  command swings 0.3-0.4 A). Not caught in a capture yet.
- **Interrupt time**: 36-37 us with it off, 38 us on, longest seen since boot 42 us (the next sample is ready at
  ~48.7 us). Its gain follows the speed slowly and is worked out in the main loop every 2 ms
  (`foc::background`); in the interrupt it made that 38 / 39 us, longest 43.
- **Simulation** (`test/sim`, README.md; the model's phases are unequal as board 2's now): the same backward
  current without it (0.16 / 0.09 A at 6000 RPM, 0.95 / 0.54 A at 18000) and 0.01 A or less with it - also
  under the 15 and 36 mNm load steps, during the Z move while spinning, at 24000 RPM with the field weakening at
  its limit, over the sweep's 75 cases of motor-constant errors, and with R at half or twice the firmware's.
- Flash: 125068 of 126976 bytes in the bench build (98.5 %), 124116 in `g474`.

**Not tested on hardware:** load (a cut) and a Z move while spinning (simulation only), the XY board's Spindle
On path (bench `#SPIN` only), and board 1.

## The noise the user hears: what it is not (board 2, 2026-11-24, loose motors, phone recordings)

The user: the motors sound "a bit like a bad bearing vibrating", much rougher than on the ESC1 bench, and the same
motor is quiet on other ESCs. Four phone recordings of bench spins, analysed off-line (band levels, tones at
multiples of the turning rate, slow pulsing; levels are dB re the recording's full scale with the phone lying on
the bench, so only differences inside one recording count):

- **Mostly noise, not tones.** Tones on whole multiples of the turning rate carry 5 % of the 0.06-12 kHz power
  at 14000 RPM, 7 % at 20030, 16 % at 22000 and 22 % at 24000 (three and six times per turn are the strong
  ones from 20000 up). The rest is broadband, in bands that do not move with speed (about 0.7-1.3, 2.3-2.9,
  3.3-4.2 and 5.5-6 kHz), and it is real noise, not a comb of PWM x rotation lines. Level: at the room's floor
  at 3070 RPM, 20 dB above it at 14000, another 5 dB at 24000.
- **The 0.7-1.3 kHz band comes in bursts**: +4 dB once per 2.1 s at 14000 RPM and once per 1.34 s at 22000,
  i.e. once per ~490 turns (weak and irregular at 20030 and 24000). Not the test script (3.3 s cycle).
- **It needs the drive.** `E` (outputs off, the motors coast) at 14000 RPM: everything above 500 Hz falls by
  more than 30 dB within half a second, to the room's floor, tones included, while the rotors (3e-6 kg m^2,
  ~1.4 mNm of drag) should still be above 80 % of their speed. No falling tone of the coasting rotors could be
  found in the recording, so the "still turning" part rests on that estimate.
- **None of this changes it** (each within about 1 dB in every band, same recording, same phone position):
  `#CUR2 0`, `#HARM 0`, `#OBSK 0`; the current loops at half and a quarter of their gain (`#CUR 0.1 500`,
  `#CUR 0.05 250`); `#NOISE` sampling and link printing; and a 40 kHz carrier (the `g474-bench40` build below).
  With `#CUR2 0` the measured ripple tripled (iq sd 0.18 -> 0.57 A, id 0.24 -> 0.65 A on motor 1) and the sound
  stayed the same: currents of that size at 467 Hz are inaudible next to it. The measured currents show no hump
  at the sound's bands either (flat ~2-3 mA/rtHz, the measurement's own noise).

So it is not the control reacting to measurement noise, not the low-frequency current ripple and not the PWM
ripple current. Not varied yet: the bus voltage (switching edges, common-mode voltage), the motor frames'
grounding, and where the sound leaves (motors, board or supply). One motor against two: see the next section.

`g474-bench40` (`-D PWM_CARRIER_MULT=2`): the bridges switch at 40 kHz while the sampling and the control stay
at 20 kHz. Both timers load their duties once per 50 us, on the peak the samples are taken on (RCR = 3; TIM8's
update is moved onto TIM1's), the ADCs are triggered by TIM1's update event instead of OC4REF (118 ns later; the
U9 sync clock's edge moves with it, 30 -> 50 ticks), and the dead-time compensation is worked out against the
carrier period. On board 2: boots, 40 control interrupts per 2 ms, sync phase error 0, sense noise at rest as
the normal build, and one spin 3070 -> 14000 RPM with the same ripple figures as 20 kHz (iq sd 0.19 / 0.17 A,
id sd 0.22 / 0.20 A, 38 us). Not run above 14000 RPM or under load; the low-side time at high duty is half as
long.

**Open, found on the way:** ~13 s after that `E` from 14000 RPM (after 50 s of `#NOISE 4000` every 0.4 s) the
G474 stopped sending anything on the link - no status lines, no replies, no watchdog reset - until
`$Spindle/G474=RESET` three minutes later ("previous boot: main loop last at 'trip recorder'", the loop's last
breadcrumb). Cause not found. `E` is also what the bench scripts send to abort. It happened again the same
afternoon with no `E` at all (next section).

## One motor at a time (board 2, 2026-11-24, loose motors)

`g474-bench1` (`-D ONE_MOTOR_TEST`) adds two bench commands; the normal builds are unchanged by it (same sizes,
`driven()` is a constant there):

- `#ONLY <0|1|2>`: 0 = both motors, 1 / 2 = that output alone. The other bridge stays off (MOE clear) and its
  control does not run, so its rotor is free and its angle error reads 0. Refused while the drive is on. The
  mode lasts until the G474 resets.
- `#CLK`: the G474's `micros()`, for comparing its clock with the sender's.

Simulation (`test/sim` with `-DONE_MOTOR_TEST` and a scratch `ONLY=` option): either motor alone hands over,
runs to 24000 RPM and back down with no fault; only the checks that need both rotors fail. On the board: six
spins, 3 s at 3070 RPM then 17 s at 14000 RPM each, all clean, interrupt 26-27 us with one motor against 38-39
with two.

| 14000 RPM | output 1: iq sd / id sd A, 2x share | output 2: iq sd / id sd A, 2x share |
|---|---|---|
| output 1 alone | 0.20 / 0.25, 3.2 % at -110 deg | off |
| output 2 alone | off | 0.13 / 0.17, 1.9 % at +158 deg |
| both | 0.18 / 0.24, 3.2 % | 0.15 / 0.20, 1.8 % |
| motors swapped: output 1 alone | 0.20 / 0.20, 1.9 % at -178 deg | off |
| motors swapped: output 2 alone | off | 0.13 / 0.18, 3.0 % at -123 deg |
| motors swapped: both | 0.18 / 0.18, 1.9 % | 0.16 / 0.20, 3.0 % |

- **The user, listening: before the swap the rough sound was there only with output 2's motor running** (alone
  or with the other); output 1's motor alone was clean. They then swapped the two motors' wires and the same
  three spins were repeated: **the rough sound moved with the motor.** So it is that one motor ("B" below), on
  either output, and not the board's output 2.
- **The swap shows in the data**: the twice-per-turn share (unequal phases, a property of the motor) moved with
  the motors - 3.0-3.2 % is the motor first on output 1, 1.9 % the one first on output 2, the one that sounded
  rough.
- **The measured current ripple belongs to the output, not the motor**: iq sd 0.20 A on output 1 and 0.13 A on
  output 2 with either motor. So the rough motor is, by every figure the drive has, the smoother one: smaller
  twice-per-turn share, and no more ripple than the other on the same output.
- With one bridge off, its three sense channels still show 0.26-0.28 A sd of common-mode noise (phase sum)
  while the other motor runs at 14000 RPM, against 0.16 A at 3070. Output 2's own phase-sum noise is 0.30 A
  alone and 0.44-0.46 A with both running.
- The mean iq at 14000 RPM is not a usable measure of drag: it reads -0.07 A (braking) on output 2 for a motor
  that only has friction to overcome, and differs by 0.1-0.17 A between the outputs for the same motor. During
  the sampled zero vector the current moves along the back-EMF at we x flux / L = 0.15 A per microsecond at
  14000 RPM, so a sample a fraction of a microsecond off the vector's centre reads that much off. Not looked into.
- **The G474's clock, measured** (`#CLK` against the computer's clock over 12 minutes): +0.190 %. So "14000 RPM"
  is 14027 RPM (233.78 Hz, the tone in the recordings), and the companion tone found 0.2 % below it sits at the
  commanded frequency within +-0.02 % at all four speeds. Nothing else in the system is known to run at that
  frequency; coincidence with a mechanical 0.2 % slip (a ring creeping on its seat) is not ruled out. Changing the
  oscillator's trim by one step (0.3 %) would tell the two apart: a slip keeps its ratio, a second clock does not.

- **The power cut again, in 50 ms steps** (recording 19): the 0.7-1.3 kHz band falls 13 dB and the 5-7 kHz band
  11 dB inside the first 50 ms after the `E`, when the speed cannot have changed by more than 3 %; the rest
  fades to the room's floor over the next 0.7 s. In a driven ramp-down (recording 22, 14000 -> 0 at 500 rad/s^2)
  the 0.7-1.3 kHz band holds its level down to about 5000 RPM and then drops 13 dB in 0.2 s, while on the way up
  it grows gradually from about 5500 to 12000 RPM. So the larger part of the sound stops with the drive itself,
  not with the speed: that no longer rests on the inertia estimate.

- **A third run with a new motor fitted** (the user replaced the rough one; 16:03, after a power cycle). Besides
  the twice-per-turn share, the voltage a motor needs at 14000 RPM tells the motors apart (its flux; mean of 11
  `#STAT` samples, the same on either output within 0.1 V):

  | motor | 2x share at 14000 RPM | q voltage at 14000 RPM |
  |---|---|---|
  | A (first on output 1, clean) | 3.0-3.2 % | 11.65-11.79 V |
  | B (first on output 2, rough) | 1.8-1.9 % | 11.20-11.34 V |
  | now on output 1 | 1.8-1.9 % at +46 deg | 11.62-11.74 V |
  | now on output 2 | 0.6-0.7 % at +108 deg | 11.46-11.56 V |

  Neither motor now connected matches A or B on both figures, so both look like motors not seen before (B would
  read 0.4 V lower than the one on output 1 does). Ripple as before: iq sd 0.18 / 0.12 A, id sd 0.21 / 0.16 A,
  interrupt 26-27 us alone and 38-39 us together, no fault. What the user heard: not recorded here yet.

**Link problems seen on the way (both open):**

- **Silent link, second time, and no `E` involved.** The G474 booted at 11:53 (flash), ran one spin, then sat
  idle; from 13:01:25 (about 4106 s after boot) the XY board heard nothing from it for 2 h 9 min ("no data from
  spindle board for 7752965 ms") and it answered no command, until `$Spindle/G474=RESET`. Its main loop was
  still running ("previous boot: main loop last at 'slow analog'", the first time 'trip recorder'; no watchdog
  reset). The first time was at about 12387 s after boot, 13 s after an `E`; in between the same boot had
  passed 9793 s with the link fine, so it is not a timer wrapping at a fixed time. Next step: keep the UART's
  state and the transmit queue's fill in the reset-surviving registers, so the next time shows which side is stuck.
- **A stray byte at boot was read as a command.** After a `$Spindle/G474=FLASH` the first line the G474 received
  was `RC100`: one stray `R` in front of the XY board's `C100` (fan). `R` is "remove tool", so the tool state
  machine went to "Unloading Tool" with a 150 mm Z move as its target (`phi 0.0/6750.0 deg`); the drive did not
  turn on. A reset cleared it. On a machine this is an unrequested Z move after a spindle update. `processLine`
  takes the first character alone: `R`, `G`, `D`, `E` should require a line of exactly that one character, and
  `S` / `Z` a number that uses the whole rest of the line. **After every flash, check `#STAT` shows `phi 0.0/0.0`
  before any spin**, and `$Spindle/G474=RESET` if it does not.

## Sense coupling between the bridges (v1.1 board 3, 2026-12-11, motors in the spindle, no tool)

- **Symptom:** on the first v1.1 board a job start tripped "a rotor fell 151 deg off its reference angle in open
  loop" at 1252 RPM, and the restart stopped with "observer did not lock". Bench spins (`#SPIN 3000 3000`) locked at
  the 2000 RPM hand-over 1 time in 5; motor 2's observer wobbled +-13..25 % once per turn during the hold (motor 1
  +-5..10 %).
- **Cause, measured with one motor driven (`g474-bench1`, `#ONLY`):** motor 1's current appears on all three of motor
  2's sense channels together, about 15 % of it (`#GCAL` with motor 1 alone, +a test, 2.71 A on M1a: motor 2's idle
  channels read +0.475 / +0.342 / +0.300 A); motor 2's appears on motor 1's, mostly on M1a (+0.225 / +0.072 / +0.055
  A at 2.80 A). The two-shunt rebuild then made it worse: a shift c common to all three channels became -2c on the
  rebuilt (highest-duty) phase, an error vector along that phase's axis, which turns with the motor; c follows motor
  1's current, so their product has a stationary part, a DC offset to motor 2's flux observer. `#GCAL` with both
  motors driven had measured the coupling too: board 3's stored gains were 25 % off until it was re-run one motor at a
  time (now M1 0.892 / 0.992 / 1.115, M2 1.002 / 1.027 / 0.971).
- **Fix (`senseCurrents`, `SENSE_SETTLE_S`):** while every phase's low side has been on for at least 3.5 us at the
  sample (top duty below 0.86 at 20 kHz), all three samples are used with their common part taken out, which cancels
  such a shift exactly; above that the highest-duty phase is still rebuilt (replaced since, see the next section).
  +176 bytes of flash.
- **Simulation** (`COUPLE=0.155,0.03,0.045`, board 3's coupling): the old code reproduces the wobble (motor 2's observer
  13-20 % off in the hold at all 8 common offsets tried, `ZMOVE` 0-315; 3-5 failed checks per run: twice-per-turn
  compensation, Z holding); with the fix the coupling changes nothing (2-3 %, only the 15 mNm stiffness check fails, as
  without coupling). `sweep.sh` without coupling: the same pass/fail picture as before (4 marginal cases at R x 0.8 or
  flux x 1.07 flip, 2 each way).
- **Board 3, old image vs new, same day and gains** (`#NOISE 20000` during the hold; angle error, speed estimate, iq and
  id are sd, M1 / M2):

  | | hand-over locks | 12000 RPM angle err | speed est | iq | id | 18000 RPM angle err | speed est | iq | id |
  |---|---|---|---|---|---|---|---|---|---|
  | old | 1 of 3 (1.12 s) | 1.86 / 1.92 deg | 22 / 25 RPM | 2.9 / 3.6 A | 2.2 / 2.6 A | 0.82 / 0.99 deg | 13 / 16 RPM | 3.0 / 3.6 A | 2.5 / 3.0 A |
  | new | 5 of 5 (0.1 s, the minimum) | 0.81 / 0.33 deg | 5 / 8 RPM | 0.39 / 0.50 A | 0.40 / 0.48 A | 0.58 / 0.66 deg | 10 / 11 RPM | 1.4 / 1.4 A | 0.9 / 0.9 A |

  The mean torque current needed to hold 12000 RPM fell from -1.23 / +1.27 A to +0.15 / -0.21 A: the old loop spent it
  fighting currents that were not there. At 18000 RPM the top duty passes 0.86 for part of each turn, so the rebuild
  (and the coupling) is back there part of the time. Not yet run with the fix: 24000 RPM, a spin with a tool loaded,
  a job.
- **A vacuum ran in all of these tests:** board 3 has one on CN10, and `updateFan` runs it whenever the drive is on
  (`Maslow_Dust_Fan_Speed` 10: VAC_CONTROL chopped at 25 kHz, ~38 % duty, unsynchronised with the 20 kHz sampling).
  Earlier board 3 tests were without it. **It is the source of the spread in the raw phase sum at speed** (the same with
  either build). New build, 12000 RPM, `Maslow_Dust_Fan_Speed` 10 then 0:

  | vacuum | phase sum mean / sd, M1 | M2 | raw channel sd (counts) | angle err sd | speed est sd | iq sd | id sd |
  |---|---|---|---|---|---|---|---|
  | on (10) | +2.70 / 5.03 A | +2.86 / 6.09 A | 136-223 | 0.81 / 0.33 deg | 5 / 8 RPM | 0.39 / 0.50 A | 0.40 / 0.48 A |
  | off (0) | +2.63 / 0.22 A | +2.77 / 0.23 A | 8-26 | 0.32 / 0.10 deg | 4 / 3 RPM | 0.05 / 0.06 A | 0.09 / 0.11 A |

  The mean (+2.7 A) stays: it is the separate speed-dependent offset seen on 12-07 too. Part of the old build's current
  ripple above is the vacuum's signal doubled by the rebuild, and even with the fix the vacuum adds ~0.4 A of ripple (it
  is not purely common to the three channels).
- **It is the vacuum's own driver, not the VAC_CONTROL signal.** VAC_CONTROL is only a speed command to the
  vacuum's onboard driver. At `Maslow_Dust_Fan_Speed` 100 the line sits high (`CCR1 = ARR+1`, no edges) while the
  vacuum runs at full power, and the spread grows: phase sum sd 8.8 / 10.6 A, iq sd 0.61 / 0.67 A at 12000 RPM. A
  `#DUMP 128` at 10 % (3000 RPM; same sd 5.0 / 6.0 A as at 12000) shows the phase sum switching between about +4 A
  and spikes to -6..-11 A at the vacuum driver's own rate. It is not locked to our clock: TIM4's 25 kHz and the 20 kHz
  sampling share one clock, so a VAC_CONTROL edge pattern would repeat every 4 samples, but the autocorrelation is
  -0.41 at lag 4 and peaks at lags 5 and 13 (+0.77), strongest alias 7.8 kHz. So synchronising VAC_CONTROL to TIM1
  would not help. The likely paths are the vacuum's current returning through copper the shunts' reference shares,
  or its pulsed draw on the 36 V bus moving the sense zero (which follows the bus through U9). v1.1's route review
  had put the VAC_CONTROL trace on B.Cu west of the shunts and v1.2 moves it away (e441707cd on `36V-board-v1.2`),
  but this result points at the vacuum's power and return path instead. Check that on v1.2 (CN10's GND and 36 V
  feed against the shunts and U9). Below the threshold the fix keeps most of it out of the control.

## Current sensing above 17250 RPM (v1.1 board 3, 2026-12-11, spindle without a tool)

**What went wrong.** A job at 20000 RPM failed twice on its deepest pass, once on motor 2's comparators, once with motor 2
slipping. No-load sweep the same day (vacuum on at 10, 37.2 V, the previous section's firmware), largest phase current per 2 ms:

| RPM | M1 median / max | M2 median / max |
|---|---|---|
| 17250 (3 runs) | 1.6 / 2.2 A | 2.0 / 3.6 A |
| 17500 | 1.4 / 1.9 A | 2.0 / 7.6 A |
| 18000 | 1.5 / 6.2 A | 5.7 / 7.9 A |
| 20000 | 7.0 / 9.7 A | 7.9 / 10.7 A |

- **Cause: the rebuild above 0.86 top duty.** It worked the highest-duty phase out as minus the other two, which puts
  twice the samples' common error on it. In the 20000 RPM recordings all the extra noise is along that phase: the current's sd
  is 2.4 / 3.9 A along its axis and 0.5 / 0.7 A across it, against 0.4-0.65 A either way at 17250 RPM. The difference of the
  other two samples is good at any speed.
- **The common error** is the vacuum driver's bus current (two pulses per cycle, probably at 26 kHz; 4 A high on motor 1's
  channels, 5 A on motor 2's, 98.6 % correlated between them) and a steady part that grows with the voltage: -1 A per channel
  at 12000 RPM, -1.8 A at 24000, also without the vacuum. The steady part alone made the rebuild about 3 A wrong.
- **Load brings the onset down**, because the voltage rises with the current: the top duty passes 0.86 at 18500 RPM unloaded, at
  17250 with 4 A of torque current, at 15900 with 8 A, and the first spikes come about 6 % before that. A board without the fix
  should keep hard cuts at 15000 RPM or less: in the simulation it spikes at 16000 RPM in a 60 mNm cut on motor 2 and slips
  there at 80 mNm.

**The fix** (`config.h` `SENSE_WINDOW_S`, `SENSE_FULL_S`, `SENSE_NONE_S`):

1. `modulate()` holds the top duty at 0.86 for as long as the bottom one can go down with it. All three move together, so the
   line voltages do not change; it already did this at 0.98. The samples keep the 3.5 us after the low sides' turn-on that the
   sweep showed clean, up to 0.496 of the bus voltage instead of 0.414. Cost, by calculation: up to 8 % more PWM ripple current
   (0.59 against 0.55 A rms at 22000 RPM, 0.63 against 0.58 at 24000; the same peaks).
2. `senseCurrents()` takes the common part out at every speed. Once the top phase's window is under 2 us its sample counts less
   and less, down to nothing at 1 us, and last period's current, turned with the rotor, stands in for it.

Flash: 440 bytes less than before (`senseCurrents` is no longer compiled into the interrupt twice). The interrupt takes up to
1.5 us more at high speed, counted from the compiled code, and as much as before below 0.86 top duty.

**How far up.** The top phase's window in us, from board 3's 0.827 V per 1000 RPM on 37.2 V (the old code rebuilt below 3.5):

| RPM | old: no load | 4 A | 8 A | fix: no load | 4 A | 8 A |
|---|---|---|---|---|---|---|
| 18000 | 3.7 | 3.1 | 2.5 | 3.7 | 3.5 | 3.5 |
| 20000 | 2.8 | 2.2 | 1.5 | 3.5 | 3.5 | 3.0 |
| 22000 | 1.8 | 1.2 | 0.5 | 3.5 | 2.4 | 1.1 |
| 24000 | 0.9 | 0.5 | 0.5 | 1.7 | 0.5 | 0.5 (out of voltage) |

- At the failed job's 20000 RPM the window is the one the first sweep showed clean (3.0 us at the full 8 A).
- It gets shorter than that above 22100 RPM unloaded, 20900 at 4 A and 19500 at 8 A, and shorter than 2 us, where the stand-in
  starts, above 23700, 22400 and 21000.

**How close to the edge a sample is good** (`#ALIGN <V> 300 <top>`, drive at standstill, vacuum off, window stepped from 0.5 to 4 us in
50 ns steps at 2.7 A and at almost no current; readings repeat within 0.02 A):

- **It is not settling that limits it.** By the datasheets 10-30 % of the current would be missing at 0.5 us; none is. With the common
  part out, phase A (the one whose low side turns on last) reads within 8 % of its current at every window from 0.6 us up.
- **It is a ringing of all six channels after the low sides turn on**: 1.15 MHz, 0.45 A at 1 us, 0.22 at 2, 0.11 at 3 and 0.08 at 3.5
  (decay 1.4 us). It grows with the current: between 1.2 and 3 us it swings 0.11 A peak to peak at almost none and 0.52 at 2.7 A.
  Most of it is common to a motor's three channels and goes out with the common part. What stays, as an error of the current
  vector at 2.7 A:

  | window, us | 0.75-1 | 1-1.5 | 1.5-2 | 2-2.5 | 2.5-3 | 3-3.5 |
  |---|---|---|---|---|---|---|
  | motor 1, A | 0.20 | 0.15 | 0.15 | 0.14 | 0.09 | 0.06 |
  | motor 2, A | 0.41 | 0.28 | 0.26 | 0.16 | 0.08 | 0.14 |

- **Motor 2 is worse because its phase B is sampled 0.59 us after the other channels** (ADC5's second conversion), at another
  point of the ringing, and of the vacuum's pulses. Idea, not tried: let ADC4 convert phase C a second time at that moment and take
  the difference between C's two readings off B.
- So `SENSE_FULL_S` 2 us and `SENSE_NONE_S` 1 us stay as they were worked out.

**On the board**, `#NOISE 20000` at odd speeds (at 20000 RPM a trip recording's 2 ms samples land on three rotor angles only), old
firmware and fix within ten minutes of each other, motor 1 / motor 2 in A:

| RPM | vacuum on, old: iq sd | id sd | fix: iq sd | id sd | vacuum off, fix: iq sd | id sd |
|---|---|---|---|---|---|---|
| 12100 | 0.31 / 0.38 | 0.33 / 0.38 | 0.31 / 0.38 | 0.32 / 0.37 | 0.04 / 0.07 | 0.09 / 0.11 |
| 17270 | 0.33 / 0.37 | 0.40 / 0.46 | 0.33 / 0.37 | 0.39 / 0.46 | 0.08 / 0.09 | 0.23 / 0.26 |
| 18070 | 1.15 / 0.80 | 0.90 / 0.69 | 0.33 / 0.39 | 0.41 / 0.44 | 0.09 / 0.10 | 0.26 / 0.27 |
| 20030 | 2.44 / 2.78 | 1.98 / 1.97 | 0.34 / 0.40 | 0.46 / 0.53 | 0.11 / 0.10 | 0.32 / 0.36 |
| 22070 | | | 0.36 / 0.40 | 0.49 / 0.56 | 0.15 / 0.14 | 0.37 / 0.42 |
| 23930 | | | 0.38 / 0.42 | 0.56 / 0.63 | 0.21 / 0.21 | 0.47 / 0.51 |

Largest phase current per 2 ms with the vacuum on, median / max in A (2 s of trip recording per speed; from 22070 up 50 readings of
`#STAT`):

| RPM | old: motor 1 | motor 2 | fix: motor 1 | motor 2 |
|---|---|---|---|---|
| 17250 | 1.6 / 2.2 | 2.0 / 3.6 | 1.1 / 1.9 | 1.8 / 3.3 |
| 18000 | 1.5 / 6.2 | 5.7 / 7.9 | 1.2 / 1.7 | 1.8 / 3.0 |
| 20000 | 7.0 / 9.7 | 7.9 / 10.7 | 1.2 / 1.9 | 1.8 / 3.0 |
| 21000 | | | 1.3 / 2.0 | 1.9 / 3.4 |
| 22070 | | | 1.1 / 1.5 | 1.4 / 2.5 |
| 23930 | | | 1.1 / 1.8 | 1.4 / 2.8 |

- The raw samples carry the same disturbance with both (phase sum sd 4.5 / 5.4 A at 20030 RPM).
- **The old firmware's torque command was false**: between 17270 and 20030 RPM it moved by -1.2 A on motor 1 and +1.1 A on motor 2,
  with nothing to drive. With the fix it moves by less than 0.1 A on both.
- At 23930 RPM no field weakening, no clipping to speak of (1 of 200000 periods), vacuum on or off. On 12-07 the firmware of the
  time (rebuild at every speed) needed 2.9 / 1.6 A of it at 24000, clipped 3.1 / 1.5 % of the periods and had 0.91 / 0.63 A of iq
  sd, without the vacuum.
- The id sd that is left without the vacuum grows with speed. Most of it was seen before as three times per turn (board 2's captures).
- Interrupt 38-40 us at every speed (38-39 before), longest 43 (42), no overruns. Six spins to 20000-23930 RPM, no spindle fault.
- Saving trip recordings while the spindle runs can stop the XY board: after the fifth in a row its belt watchdog tripped
  ("Update loop stalled for 1040ms") as the file was closed. `#STAT` and `#NOISE` write nothing.

**Simulation** (`test/sim`, README.md), with board 3's vacuum, steady part and coupling from its own recordings. It has the old
code's first spikes at the same speed as the board (motor 2 at 17500 RPM, 7.4 A) and of the same size at 20000 (8.9 / 9.8 A against
9.7 / 10.7). Error of the current the control works with, A rms, motor 1 / motor 2:

| RPM | no load: old | fix | 25 / 40 mNm cut: old | fix |
|---|---|---|---|---|
| 17250 | 0.50 / 0.64 | 0.50 / 0.64 | | |
| 18000 | 1.9 / 1.4 | 0.50 / 0.64 | 2.9 / 3.7 | 0.52 / 0.64 |
| 20000 | 4.1 / 4.5 | 0.51 / 0.65 | 4.5 / 5.3 | 0.52 / 0.66 |
| 22000 | 4.9 / 5.5 | 0.51 / 0.66 | slips | 0.53 / 0.66 |
| 24000 | 5.0 / 5.7 | 0.50 / 0.66 | slips | 0.52 / 0.64 |

- That cut over 36 combinations of inertia, flux and R errors: the old code slips in 18 at 22000 RPM and in all by 24000. The fix
  slips in none up to 22000 and in 6 at 24000, the same 6 the old code loses with perfect samples: they run out of voltage.
- With an op-amp five times slower than typical (1 us) the error stays under 0.75 A to 22000 RPM and 0.82 A at 24000.
- With perfect samples the default run fails the same one check as before, and the 75-case sweep gives the same result in 72 cases,
  one better and two worse (borderline cases that also flip with the noise seed). That is with the model no longer charging dead
  time to a phase at duty 0, which does not switch; before that correction six were worse, five of them motors with 7 % too
  much flux, which slip near 23500 RPM with either code. Below 0.86 top duty old and new are the same arithmetic.

**Not tested yet:** a cut. For the same one motor 2's torque current should read lower than the 7-9 A it did, since part of that was
error; judge `IQ_LIMIT_A` (8 A, GUESS) only after that. Also not run: a board without the v1.1 coupling, and the 40 kHz build.

### A vacuum that ignores every command (board 3, v1.1, 2026-12-30 and -31)

The vacuum often did not run at all, although the G474 received `B1` and VAC_CONTROL was high at CN10. `#STAT` while `B1` is set shows
which it is, with the drive off: running, the bus drops by 0.3-0.4 V and the "max" phase currents read 3-7 A (its noise); locked up,
nothing changes.

| start of the vacuum | ran when asked later |
|---|---|
| about 1 s after the 36 V came up, for 0.3-3.8 s (the power-up Z homing) | 2 of 7 power-ups |
| the same short run with the 36 V already up (`$Spindle/G474=RESET`, `G`) | 7 of 7 |
| homing without the vacuum, first start 13 to 15 s after power-up | 3 of 3 power-ups |

- So its own controller locks up when it is started too soon after its supply comes up. Locked up it also ignored a steady high level and
  25 kHz, 1 kHz and 100 Hz PWM for as long as it was tried. Cutting the 36 V brought it back, with no cable touched.
- The line was the same in both states: something in the vacuum pulls VAC_CONTROL down with a few kOhm (the internal 40 k pull-up
  cannot raise it; it falls in 0.24 us when let go). So let go, the line is off.
- `updateFan` now waits `FAN_POWER_UP_MS` (15 s) after the 36 V comes up, past the longest homing. How early is too early was not
  measured. The ESP32 spindle firmware waits 3 s before it homes.

## Verified without hardware

- `pio run` and `pio run -e g474-bench` build (87 KB of 128 KB flash, 61 KB of 128 KB RAM).
- `python3 spindle-g474/tools/check_pins.py`: 0 mismatches. It checks all 33 MCU pins used, the
  DRV8300 input pins, the XY ↔ G474 wiring (link, NRST, BOOT0), which shunt each sense input reads
  and that the shunt sits under that phase's low-side FET, the 5 mΩ shunts, the 1k/31.6k bias
  networks, the VBUS divider, the NTC pull-ups and the 10k/2.2k BoardVersion divider.
- Alternate functions come from the Arduino core's `PeripheralPins.c`; OPAMP VINP indices,
  comparator inputs and DAC pairings from ST's HAL headers.
- The XY firmware (`firmware/`, env `wifi_s3`) builds with the 36 V changes. Static RAM is unchanged
  against the unmodified branch (132,392 bytes both); flash +7.7 KB (94.6 % used).
- `test/sim` runs the real `foc.cpp` against a two-motor model: sign conventions, hand-overs, Z
  holding and load steps behave (README.md, "Simulation"); `test/sim/sweep.sh` repeats it over 75
  combinations of rotor inertia and motor-constant errors. A model is not the motor: the inertia,
  friction, sense noise and the real dead-time shape are guesses.

## Untested — the assumptions most likely to be wrong

| Area | Assumption | How it shows up if wrong | Checked in step |
|---|---|---|---|
| Clocks | HSI16 → 170 MHz (generic G474RB clock config) | no link output at all, or a wrong baud rate | 2 |
| Sampling | All five ADCs start on TIM1 TRGO2 (OC4REF, 20 ticks before the peak); ADC5 finishes last and raises the interrupt | `init failed: no current samples`; `#STAT` isr 0 | 2 |
| Update event | TIM1/TIM8 load new duties at the peak right after the sample (`update on the peak` in the boot line; the valley was missed by every closed-loop write, see step 7) | `init failed: PWM update event not on the peak` | 2 |
| OPAMP → ADC | OPAMP1→ADC1, 2→ADC2, 3→ADC3, 4+5→ADC5, 6→ADC4, PGA ×16 | a zero offset far from 2010 counts (`current-sense zero out of range`), or a phase reading another phase's current | 2, 4 |
| Sense sign | Positive phase current (into the motor) makes the reading FALL (`SENSE_SIGN = -1`) | `#ALIGN` gives ia < 0; with the current loop on, a runaway to the trip | 4 |
| DRV8300 | MODE/DT open = 6-input mode, non-inverted INL, 200 ns dead time; idle = all inputs low = all FETs off | FETs on when they should be off: smoke. Scope before connecting a motor | 3 |
| Comparator trip | VINP above the DAC threshold (30 A conduction-direction since step 7: motor 1's U9 noise broke 20 A) trips the break; break filter 0.75 µs | nuisance `hardware over-current` at turn-on or at speed (`#BRKDUMP`), or no trip at all | 3, 5, 7 |
| ISR time | both motors' FOC + observer in well under the 50 µs period | `#STAT` isr > ~35 µs; jitter, then current spikes at speed | 2, 6 |
| Open loop (I/f) | 2.5 A holds the Z, 3 A spins up a loaded spindle, +1 A for Z moves | rotors slip at spin-up or Z moves stall | 5, 8 |
| Observer | R 0.39 Ω, L 75 µH, flux 7.84 mWb (ESC1 bench, one loose motor, 24 V); locks within 10 % at 2000 RPM | `observer did not lock at the closed-loop hand-over speed` | 6 |
| Closed loop | current PI from the ESC1 (0.2/1000); angle PID 10 / 0.12 / 100 at and above 4000 RPM, chosen in the simulation with a GUESSED inertia of 1e-5 kg m² — never run | speed hunting, `observer lost lock`, `rotor fell ... off its reference` | 6, 8 |
| Low-speed closed loop | below 4000 RPM the angle loop's bandwidth is scaled down, to half at the 1500 RPM hand-back (`#POSBW 0.5 4000`). At full gains the sim limit-cycled between ~1500 and ~3000 RPM (±5 A bursts at ~25 Hz) and a third of the sweep slipped a rotor at the hand-back; scaled, none did. The real observer may be noisier than the model's | iq bursts in `#STAT` between 1500 and 4000 RPM; a slip stop on spin-down | 6 |
| Hand-back | at 1500 RPM open loop takes over on the same reference, carrying the angle loop's integral (the steady load); the sim's Z swing there is 5° nominal, up to ~30° (0.7 mm) with the motor constants off | a Z twitch when the spindle stops | 6, 8 |
| Open loop | voltage drive + 5 Hz current trim (`#OLKI`), dead-time compensation 250 ns (`#DTC`) | hold current off its target in `#STAT`; rotors ringing after Z moves | 5 |
| Rotor inertia | assumed 1e-5 kg m²; above ~1e-4 the 250 rad/s² open-loop spin-up stalls | `rotor fell ... off its reference angle in open loop` at spin-up | 6 |
| 36 V headroom | measured: 24000 RPM needs ~0.94 of the 20.4 V limit unloaded (step 7); firmware cap 24000; field weakening up to 3 A | Iq can no longer hold speed under load near 24000 RPM | 7, 8 |
| Bus/NTC scaling | 100k/6.8k divider, NCP18XH103 (B 3380) | `#STAT` vbus/temperature off a multimeter/thermometer | 2 |
| Fan output | VAC_CONTROL (PB6) is driven as 25 kHz 3.3 V push-pull PWM like the ESP32's fan pin, straight to CN10 pin 1; **CN10 pin 2 is 36 V**. If the vacuum's control input pulls up to 36 V, PB6 is damaged. Check the device before connecting it | — | 3 |
| XY flasher | AN3155 on USART2 at 115200 8E1: mass erase, 256-byte writes padded to 8 bytes, read-back compare; GPIO2 → BOOT0, GPIO1 → NRST | `$Spindle/G474=FLASH` fails with the step it stopped at; recover with SWD | 9 |
| ROM bootloader side effects | while in the bootloader the G474 also listens on USART3 (PC10/PC11 = INLA2/INLB2: low sides of motor 2 may turn on) and I2C (PC8 = INHC2, held down by 4.7k). Harmless at standstill; never flash with the motors turning | motor 2 brakes briefly on phase A/B | 9 |
| Trip recorder | 2 s at 2 ms, new columns (dq currents, observer rpm, Z error) in the existing `[TRIP]`/`TRIPCSV` envelope | `trip_analysis.py` (tools/maslow-mcp) does not know the columns: it needs updating to read them | 8 |
| XY heap | +4 bytes per SpindleBoard and one web command entry (`$Spindle/G474`, ESP814) permanently; ~0.4 KB more only while flashing | compare `$HEAP` against a pre-change build as in the heap notes | 9 |

Things the ESP32 firmware had that this one does not: the voltage LUT and its `CAL` sweep, the
load-sense / adaptive-voltage / guard diagnostics (closed-loop current control replaces them),
nFAULT monitoring (the DRV8300 has no fault pin), USB console commands, WiFi OTA. The `L:` status
bits now mean "Iq above 90 % of its limit for 200 ms" per motor.

## What you need

- **A USB-C cable that carries data**, for the XY ESP32-S3: USB1 goes straight to its built-in USB
  (U8 IO19/IO20) and has the 5.1 kΩ CC pull-downs, so a C-to-C cable works as well as A-to-C. By the
  schematic, USB alone also powers the 3.3 V rail - both MCUs - through D2 into the TPS54360B buck
  while the 36 V side stays dead (on the 24 V board it does), so steps 1-2.3 need no other supply.
  VSUP is then ~4.6 V, just above the buck's 4.5 V minimum: use a good port and a short cable.
- **An ST-LINK and a Tag-Connect cable** for the G474's SWD pad J1: a TC2030 no-legs footprint on the
  top side, 12 mm from the G474 (U20), wired in Tag-Connect's standard SWD order: 1 = 3.3 V,
  2 = SWDIO, 3 = NRST, 4 = SWCLK, 5 = GND (6 = SWO, not connected).
  - STLINK-V3MINIE (or STLINK-V3SET) with a **TC2030-CTX-NL-STDC14** cable (formerly sold as
    TC2030-CTX-NL-ST14). The legged TC2030-CTX-STDC14 does not fit: J1 has no holes for its clips.
  - Optional: a TC2030-CLIP holds the plug from under the board (the underside by J1 is clear).
    Without it, press the plug onto the pads for the few seconds a flash takes.
  - Or an ST-LINK/V2 (clones work) or a Nucleo board's on-board ST-LINK, with a TC2030-IDC-NL cable
    and jumper wires to the five signals above.
  - The probe does not power the board: keep the USB-C cable (or the 36 V supply) connected.
  - `pio run -t upload` drives the ST-LINK through OpenOCD; the board file also sets up `pio debug`.
  - Once the XY board runs this branch, `$Spindle/G474=FLASH` can update the G474 without the cable
    (step 9). That path is untested, and if it fails or the G474 does not start, SWD is the only
    other way in: the G474 has no USB.
- A current-limited 36 V bench supply (from step 2.4), a multimeter and an oscilloscope (step 3).

Buttons, all on the underside: SW1 = ESP32 BOOT (IO0), by the USB-C connector; SW2 = G474 reset and
SW3 = G474 BOOT0, by J1 (hold SW3 while tapping SW2 to start the G474's ROM bootloader).

## Bring-up

Steps 1 to 2.3 run on USB power alone, with the motor side unpowered. From step 2.4 to step 7 use a
current-limited 36 V bench supply. Keep the hardware E-stop/power switch in reach. **Run the first
spins with both motors loose on the bench, not in the spindle**: in the spindle any difference
between the motors moves the Z.

### 1. XY side first

On USB power, flash the XY board with this branch's firmware. A new board's ESP32-S3 is blank and
`pio run -e wifi_s3 -t upload` writes only the app (seen on the 24 V board), so the first time write
the whole image - bootloader, partition table, boot_app0 and app - then the filesystem, from
`firmware/`:

```
pio run -e wifi_s3
pio pkg exec -p tool-esptoolpy -- esptool.py --chip esp32s3 --port <port> write-flash 0x0 .pio/build/wifi_s3/firmware.factory.bin
pio run -e wifi_s3 -t uploadfs
```

`<port>` is the board's USB serial port (`/dev/cu.usbmodem…` on a Mac). After that, `-t upload` and
WiFi updates work as usual. On the 24 V board the first boot or two panicked on the empty settings
store, then it booted.

On a 36 V board its config must not put `uart1` on gpio.1/gpio.2: those are now the G474's NRST and
BOOT0, and UART traffic there would reset it. The firmware raises a config alarm if it finds that,
and copies `maslow-mini-36v.yaml` (no `uart1`) when there is no config yet. Check `$MBOARD` reports
the 36 V board (~0.60 V).

### 2. First power-up on USB, then 36 V, no motors connected

1. USB-C only, no 36 V: the bridges and gate drivers are unpowered, so nothing on the motor side can
   switch. Put the Tag-Connect plug on J1 and flash `g474-bench` over SWD
   (`pio run -e g474-bench -t upload` in `spindle-g474/`): nothing moves at boot in this build.
2. XY log should show `spindle reset reason: ...` then
   `spindle g474-0.1 ready: G474 FOC, PWM 20000 Hz, update on the valley`, then the link handshake
   and `T:IDLE,...` status lines. An `init failed: <why>` line names the peripheral that did not start.
3. `$Spindle/G474=SEND #STAT`: currents within ±0.1 A of 0 on all six phases, temperatures near
   room, isr below ~35 µs, vbus ~0 V. Anything that would drive the motors is refused for now
   (`... refused: bus 0.0 V outside 20-44 V`).
4. Connect the 36 V bench supply, limit 0.3 A. `#STAT`: vbus within 0.5 V of a multimeter on VCC
   (else fix `VBUS_DIVIDER`). Note the supply's idle current.

### 3. Gate drive, no motors

1. Scope GHx/GLx (or the INHx/INLx pins) of both bridges. At rest all six must be low.
2. `$Spindle/G474=SEND #ALIGN 0.3`: for 300 ms the bridges switch at 20 kHz. Check complementary
   gates, dead time (~0.3 µs total), phase A at the highest duty, and that nothing switches on
   either bridge at the PWM peak (that is where the ADCs sample).
3. Check what the CN10 vacuum device expects before plugging it in (see the table).

### 4. Sense sign and phase order, motors loose

1. Connect both motors, loose. Lower the trips first: `$Spindle/G474=SEND #TRIP 6 10` (board 1: not
   until the U9 noise is fixed, see above - it would trip on noise).
2. `#ALIGN 0.5`: per motor expect ia **positive**, roughly +0.5 V / R minus the dead-time loss
   (0.5-1.2 A), and ib ≈ ic ≈ −ia/2. The rotors snap to the phase A axis.
   - ia negative on both: `SENSE_SIGN` is wrong — fix it before anything else.
   - ib/ic not ≈ −ia/2: a sense input reads another phase; recheck the OPAMP/ADC mapping.

### 5. Open loop (I/f), motors loose

1. `$Spindle/G474=SEND #IHOLD 1.5`, then `$Spindle/G474=SEND S1000`. Both motors run open loop at
   1000 RPM. `#STAT`: id ≈ 3 A, iq ≈ 0, `obs` ≈ −1000 RPM on M1 and +1000 on M2 (or the reverse:
   that decides `SPINDLE_DIRECTION` against the real spindle), flux ≈ 1.0.
2. `$Spindle/G474=SEND S0`: ramps down and powers off.

### 6. Closed loop, motors loose

1. `S3000`: at 2000 RPM the XY log shows `closed loop: observers locked at 2000 RPM`, then the
   speed ramps on. `#STAT`: id → 0, small iq, observer speed on the command.
   - `observer did not lock`: check flux ≈ 1.0 in `#STAT` during the open-loop hold; adjust with
     `#OBS` (the ESP32 VSWEEP gave 7.28 mWb, the ESC1 7.84 on another motor).
2. Step 6000, 9000, 12000. Watch iq, the voltage (`v`) against vbus/√3 × 0.95, isr time.
   Measure the rotor inertia while you are there: at a steady speed, `S` a step of a few thousand
   RPM and read iq during the 500 rad/s² ramp: J ≈ 0.0118 × iq / 500 (kg m², minus friction).
   Rerun `test/sim` with it (`./sim <J>`, then `J=<J> ./sweep.sh`) before changing `#POS`.
3. Watch 1500-4000 RPM closely (`#LOG 100` while ramping 4000 → 0): iq bursts there are the weak
   spot the simulation found (the angle loop feeding on the observer's low-speed error). If they
   show, lower the low-speed bandwidth further (`#POSBW 0.35 5000`; it also softens the 2000 RPM
   hand-over, so watch the spin-up angle error), then check R/flux (`#OBS`) and `#DTC`. A higher
   `CL_ENTER_RPM`/`CL_EXIT_RPM` band did not help in the simulation.
4. `S1000`: `open loop below 1500 RPM`. `S0`: stops.
5. Load a rotor by hand (gloves, ESC1-style) at 6000: iq rises, speed holds, no trip.

### 7. Up to speed

Raise the supply limit (6 A was plenty: ~1-1.5 A at 24000 RPM loose). `#VLOG 200`, then `#SPIN` 15000,
18000, 20000, 22000, 24000 for a few seconds each, loose: watch the demand `u` against 1.0, clipped
periods, `fw`, the Z error. Passed on board 1 (results above). The trips are raised for the U9 noise
(30 A comparators, 18 A x 5 software): put them back (`HW_TRIP_A`, `SW_TRIP_*`) once U9 is fixed.

### 8. In the spindle

1. Flash the normal `g474` build; the Z homes at power-up. Check homing, tool load and removal,
   Z jogs at standstill (they use the open-loop hold current).
2. Spin at 6000, jog Z up and down while spinning: `#STAT` zerr stays within a few degrees and the
   Z moves the commanded distance (45° of phase per mm).
3. Air cut, then a light cut. `$Spindle/Trip=TEST` records and sends a test trip recording.

### 9. Flashing from the XY board

Upload `firmware.bin` to the XY board, then `$Spindle/G474=FLASH /firmware.bin` with the machine at
rest. The log reports erase, written and verified percentages and the restart (~20 s for 90 KB).
If it fails, SWD always recovers the board. Check `$HEAP` against the pre-change XY build.
