# Pen and pencil drawings on a Maslow

Design note, 2026-12-02. Nothing here is built. It's for the team to react to.

**The idea:** let a Maslow draw with a pen or pencil instead of cutting with a bit. People could draw artwork,
or draw layout lines on a sheet before cutting it. Many of them can't make G-code themselves, so the question
is who turns a drawing into motion, and what the machine has to do differently.

**Recommendation in short (revised 2026-12-02):** **Abundance makes the drawing's G-code**, and there is no separate
page. Abundance gets a Draw mode on its G-code output. It follows the outlines it already draws for SVG export, with no
tool offset, pen down and pen up as Z heights, and no spindle. It sends the files with the Send to Maslow it already
has. The pen is held in the spindle or router and lifted with Z. The Maslow firmware and web UI need no change for a
first version. Later, a "Pen" tool type lets the setup flow take its shortcuts. Details and the reasons follow.

---

## 1. Where the drawing comes from, and who turns it into motion

### What Abundance does today

From `BarbourSmith/Abundance` (read 2026-12-02):

- The G-code atom (`src/molecules/gcode.js`) exports the input geometry as an **STL** and hands it to
  **Kiri:Moto** (`KirimotoUpdate.js`), which runs a rough pass and an outline pass on the **solid**. The depth comes
  from the part's thickness plus Cut Through. Inputs: Tool Size, Passes, Speed, Cut Through. Every op has
  `spindle: 12000`, and the file starts the spindle with `M3`.
- Cut Layout makes one file per sheet. `src/js/maslowSender.js` opens the Maslow's own page in a tab and posts the
  files to it (`postMessage`, protocol.md section 7). The UI uploads them, and since the job queue (#1186) lists them in
  order. Nothing starts on its own.
- Import (`src/molecules/import.js`) reads SVG, STL and STEP as geometry. So an SVG can get into Abundance, but
  as a filled 2D shape, not as lines to follow.
- Export (`src/molecules/export.js`) already writes **SVG** (with STEP, STL, GLB and TXT) through the CAD worker's
  `visExport`. So Abundance can already turn geometry into 2D outline paths: the lines a pen would follow.
- The G-code atom already has **Download** next to Send to Maslow, one file per sheet or all of them.
- Kiri:Moto itself has a **trace** op (`src/kiri/mode/cam/work/op-trace.js` in GridSpace/grid-apps) that can
  follow edges with no tool offset, and a **laser** mode that outputs 2D outlines with an on/off command.
  The trace op works on edges picked in Kiri's own UI. Whether Abundance can pass those through the engine
  API is not checked.

So Abundance thinks in solids and pockets. A drawing (lines, centre-line strokes, no depth) isn't what it
makes today.

### The options

**(a) Abundance makes the drawing's G-code.** A "Draw" mode on the G-code atom, or a separate Pen atom: follow
the parts' outlines (or an imported SVG's lines) with **no tool offset**, pen down at a set Z, pen up between
strokes, no `M3`. Three ways in: Kiri:Moto's trace op, Kiri:Moto's laser mode with the on/off command replaced by
Z moves, or a small writer of Abundance's own that walks the outlines (it already has them before the STL
export).

**(b) The Maslow web UI takes an SVG (or DXF) directly** and converts it in the browser.

**(c) A separate converter page.** It takes an SVG and makes G-code. It runs on the docs site, on the board's
flash, or both.

### Comparison

| | (a) Abundance | (b) In the web UI | (c) Separate page |
|---|---|---|---|
| **Effort for the user** | Low if the drawing is already an Abundance project (layout lines especially). High for "I have an SVG of a fox": they'd learn Abundance to import it | Lowest: Upload, pick the SVG, set pen depth, Run | Low: open the page, drop the SVG, Send to Maslow. One extra tab |
| **145 KB page** | No cost | An SVG path parser, curve flattening, transforms and stroke ordering come to about **8 to 15 KB gzipped** (estimate). The page is at about 138 KB, so it can't go in the page. It would have to load on demand from the board's flash or a CDN | No cost. The UI gains at most a link (about 0.1 KB) |
| **Offline (on the machine's hotspot)** | Abundance is a web app on the internet: make the file at home first. The Send to Maslow tab needs both reachable at once, which is the same limit as for cutting today | Works if loaded from the board's flash. A CDN doesn't work on the hotspot | Works if the board serves it from flash (`GET /<path>`: the filesystem is 2 MB on `wifi_s3`, with about 0.15 MB used). The docs-site copy needs internet |
| **Maintenance** | In Abundance's repo, by its team. Kiri:Moto behaviour is outside our control | In `webui/`, plus a loader for a second bundle. Adds to the UI's surface | One small module with its own tests, in this repo. The UI doesn't change |
| **Layout lines before a cut** | Best fit: it has the parts and their sheet positions, and could queue a "draw" file before each "cut" file | Only if the user exports the layout as SVG first | Same as (b) |

### Recommendation

**(a): Abundance makes it** (decided 2026-12-02: no separate page). The user stays in one app, the Maslow's page stays
as it is, and layout lines before a cut, the most useful case, only make sense where the parts and sheets are.

- **A Draw mode on the G-code atom** (or a Pen atom beside it; the Abundance side decides). Inputs: Pen down (depth
  below work Z 0), Pen up (height), Speed. No Tool Size, Passes or Cut Through.
- **Its own small writer, not Kiri:Moto.** Take the outlines the SVG export already makes, flatten curves to short
  lines, order the strokes (nearest next, reversed where shorter), join strokes that meet, and write G-code: `G21`
  or `G20`, `G90`, `M5`, `G0 Z<up>`, then per stroke `G0 X Y`, `G1 Z<down>`, `G1 … F<speed>`, `G0 Z<up>`. Kiri:Moto's
  trace op works on edges picked in its own UI and its laser mode would need its on/off command bent into Z moves, so
  a writer of Abundance's own is simpler to get right and to test.
- **Same origin as the cut files:** a sheet's drawing uses the sheet's centre as 0, 0, like its cut file, so drawing
  and cutting line up with the same home.
- **Sending is unchanged:** Send to Maslow and the job queue already take several files in order, so Cut Layout can
  send "draw sheet 1", "cut sheet 1", and so on. Download covers a machine on its own hotspot: make the files at home,
  then Upload them in the Maslow's page.
- **Artwork:** import the SVG into Abundance and send it to the Draw mode. This needs Abundance to treat the SVG's
  lines as lines, not only as filled shapes (an Abundance question: see the questions below).

What this costs: work in the Abundance repo, by its team. Someone with an SVG and no Abundance project has to open
Abundance to draw it. If that turns out to be common, the writer can be shared later (option b) without changing this
plan.

---

## 2. What the machine does with a pen

### Pen up and pen down

**Use Z.** Both machines already move Z under G-code: the 4.1 with its Z steppers, the Mini through the spindle
board (Z is the phase between its two motors, set from the planned Z). So a pen in the spindle or router is
lifted like a bit. That needs no firmware change and no new output.

- **Work Z 0 = the pen tip just touching the surface**, set by the normal Set Z step.
- **Pen down = a little below 0**, for example −0.5 to −1 mm, taken up by a spring in the holder. A rigid holder at
  exactly 0 skips wherever the surface is low. The Maslow's sled rides on the work surface, so the surface stays
  close to Z 0 across the sheet. That's a real advantage over a gantry plotter, but paper on the sheet and a warped
  sheet still need the spring.
- **Pen up = small**, for example +1 to +2 mm. Z is slow on both machines (`max_rate` 400 mm/min, acceleration
  10 mm/s² in `maslow-mini.yaml` and `maslow-m4.yaml`). A 2 mm lift and drop takes about 1.8 s, a 1 mm one about
  1.3 s. A drawing with 1,000 strokes spends 20 to 30 minutes just lifting the pen, about as long as drawing 50 m of
  line at 2,000 mm/min. So the writer should **order strokes to cut down travel, join strokes that meet, and keep
  the lift small**.
- **A servo or solenoid lift** would be faster. It needs a firmware output driven from the G-code (FluidNC has `M62`
  to `M65` digital outputs and an RC-servo spindle type). On the Mini, the spindle is already the spindle board,
  so this would be a new output and mount. Leave it for later, and only if the lift time turns out to matter.

### Pressure and speed

- Pressure comes from the holder's spring and the pen-down depth. Abundance's Draw mode asks for depth, with a default
  that suits a spring holder (to set once the hardware exists).
- Speed: XY `max_rate` is 2,000 mm/min on both machines. A pencil or felt pen is fine there. Ball-point and fountain
  pens may need slower. It asks for a speed, defaulting to something like 1,500 mm/min.
- **Smearing:** the sled slides over the work. Pencil and dry markers are fine. Wet ink may get dragged by the sled
  over lines it just drew. Worth trying before promising pens.

### The spindle must stay off

- The Draw mode's files have **no `M3` or `M4`**, and start with `M5`.
- On the **Mini**, a file with `M3` would spin the pen. Later, with a Pen tool type picked, the UI should refuse Run
  (or warn) when the file turns the spindle on.
- On the **4.1** (`NoSpindle` in `maslow-m4.yaml`), the router is switched by hand, so `M3` does nothing. The risk is
  the user switching the router on with a pen in the collet. That's a hardware and instructions question (below).

### Does the setup flow get in the way?

Steps from `ESP3D-WEBUI/REWRITE.md` (Setup steps, the tool and Z steps, Ready to cut).

| Step | With a pen today | Later, with a Pen tool type |
|---|---|---|
| Retract, Extend, Apply tension, Find anchors | Unchanged | Unchanged |
| **Check the tool** (Mini) | The board raises the spindle through its light beam. Whether a pen holder breaks the beam and seats like a bit is a **hardware question**. If it doesn't, **Continue with no tool** works, and Z still moves (`TS:4` doesn't refuse Z moves, only `TS:1` does) | The same. The answer belongs to the hardware |
| **Set Z** | **Set Z manually** works: jog the tip down to the surface. Set Z (auto) assumes a socket seated 31 mm above the work and a stick-out from the tool library, so it only works if the holder seats like a bit | Save the holder in the tool library with its stick-out, so Set Z (auto) works. `tools.js` needs a `pen` type (today: end mill, V-bit, ball nose, drill, other); "other" works meanwhile |
| **Secure the work piece** | Still matters: paper or a sheet must not move. The tip about stock thickness still matters for accuracy | Wording for a pen: "tape the paper down" |
| Choose a job file | The drawing file Abundance sent (the queue picks it as the next sheet) | — |
| **Ready to cut, Run, Stop, Continue** | Fine. Continue raises Z to at least 2 mm above work Z 0 and plunges at 300 mm/min, which is gentle on a pen | — |
| Spindle fault screens | Never shown, since the spindle doesn't run | — |

So **a first version needs no "drawing tool mode"**: Continue with no tool (if the holder doesn't seat) plus Set Z
manually is enough. A Pen tool type later can make it smoother: Set Z (auto) for a known holder, no spindle in the
file, pen wording.

### Checks a drawing could trip

- **The fit check** (`webui/src/flow/fit.js`) looks at X and Y only, against the work area and the frame. A drawing is
  checked like any job. Nothing about Z.
- **The G-code reader's extent** counts every non-rapid move (`reader.js`: `if (!move.rapid) add(cut)`), so pen-up
  moves written as `G1` widen the extent a little. Abundance's writer should write pen-up travel as `G0`.
- **A depth warning** (an idea, not built: nothing in `webui/src` or the plans checks depth today). If one is added,
  it must not call "this file never goes below Z 0" a mistake, or must know the tool is a pen. A Pen tool type picked
  at Set Z is the cleanest signal. A file comment marker would add a new contract, so avoid it unless needed.
- **The firmware** has no Z or depth checks to trip: `soft_limits: false`, and Z travel is 100 mm. The Mini's
  spindle board only refuses Z moves while Z needs homing (`TS:1`).
- **The 3D viewer** shows pen up and down fine. Its Z ×5 toggle helps with the small lift.

---

## 3. Hardware questions (unknown, for the user and the hardware team)

1. **Maslow Mini:** can a pen or pencil holder go in the spindle the way a bit does? Does it break the light beam and
   get seated by Load the tool? What is its stick-out?
2. **Mini:** does the Z mechanism turn the tool while it changes the phase between the two motors? If the shaft
   rotates when Z moves, a pen in it turns slightly on every lift. That's fine for a round pencil, maybe not for a chisel
   marker.
3. **Maslow 4.1:** a spring-loaded pen holder in the router's 1/4" collet, or a mount that replaces the router? If it's
   in the collet, how is the router kept from being switched on?
4. **A spring in the holder,** and how much travel: that sets the default pen-down depth.
5. **Off-centre mounts** (a holder beside the bit, so you can draw and then cut without changing tools) need an XY
   offset in the G-code. Is that wanted? It's more work and harder for users to get right.
6. **Which pens:** pencil, felt tip, paint marker, ball-point? This decides speed defaults and whether smearing under
   the sled is a problem.
7. **Is a fast lift (servo, solenoid) wanted at all,** given that it needs a firmware output and a new mount?

---

## 4. A first step for this month, and what comes later

### This month: draw the outlines of an Abundance project

No firmware change, no Maslow UI change, no hardware design beyond a holder that fits the spindle or collet.

1. **In Abundance:** the Draw mode on the G-code atom, with the writer above, its own tests (stroke order, joins, no
   `M3`, pen-up travel as `G0`), and a preview of the strokes. Strokes only: fills are ignored.
2. **Send it** with the existing Send to Maslow, or Download it and Upload it in the Maslow's page.
3. **Try it** on a Mini and a 4.1 with a pencil clamped in a holder: Continue with no tool, Set Z manually, run the
   outlines of a small Cut Layout sheet, then cut the same sheet and check the lines and cuts agree.

### Later

- **Cut Layout sends "draw" before "cut"** for each sheet, as one batch, so the queue offers them in order.
- **SVG artwork:** Abundance keeps an imported SVG's lines as lines for the Draw mode. Hatching for filled shapes,
  single-line fonts for the Text atom.
- **A Pen tool type** in the Maslow's tool library: Set Z (auto) for a known holder, pen wording in Secure the work
  piece, and the UI refuses Run when a file turns the spindle on with a pen loaded. A depth warning, if built, knows
  about it.
- **A fast lift** (servo or solenoid) if lift time turns out to matter, with a firmware output and its own mount.
- **Draw, then cut, without changing tools,** if an off-centre holder is wanted (question 5 above).
- **Drawing without Abundance,** only if people ask: the writer could be shared and loaded by the Maslow's page from
  the board's flash when someone uploads an `.svg` (option b). Not planned.

---

## Questions for the user

1. Draw mode on the existing G-code atom, or a separate Pen atom? (For the Abundance side.)
2. Which holder do we design for first: in the Mini's spindle, in the 4.1's router collet, or its own mount?
3. Is "Continue with no tool + Set Z manually" acceptable for a first version, with the Pen tool type later?
4. Pencil only at first, or pens too (smearing under the sled)?
5. Layout lines first, or SVG artwork first? Artwork needs Abundance to keep an imported SVG's lines as lines.
