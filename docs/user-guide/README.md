# User Guide

This guide covers the essential features of your Maslow 4 CNC machine's web interface, including connecting to WiFi, uploading files, and running your first cuts.

![Maslow Web Interface](images/guide-01.png)

## Connecting to Your Maslow

### Step 1: Power On

When powered on, your Maslow 4 creates a WiFi network named `maslow`. The default password is `12345678`.

### Step 2: Connect to WiFi

Connect your computer, smartphone, or tablet to the `maslow` WiFi network.

![WiFi Connection](images/guide-02.jpg)

### Step 3: Access the Web Interface

The interface may auto-open when you connect. If not, enter `192.168.0.1` in your browser's address bar.

![Browser Access](images/guide-03.png)

## Web Interface Overview

The Maslow 4 web interface provides all the controls you need to operate your CNC machine without installing any additional software.

### Main Dashboard

The main dashboard displays:

- Machine status
- Current position (X, Y, Z coordinates)
- Connection status
- Quick access to common actions

![Main Dashboard](images/guide-04.png)

![Dashboard Overview](images/guide-05.png)

### The Main Control Screen

The main screen has the controls you use most, from top to bottom:

- **Connection dot** (top bar): **green** means the machine is answering. **Amber** means the
  connection claims to be open but nothing has arrived for a few seconds; WiFi has probably
  dropped. **Red** means it isn't connected. Hover over the dot to see when the machine was last
  heard from. If it's amber or red, click it to reconnect.
- **Machine buttons:**
  - **Setup:** opens the belt and calibration controls (Retract, Extend, Apply Tension, Find
    Anchors).
  - **Options:** work area, park position, scale factors and material thickness.
  - **Suggested next step:** shows the next action for the machine's current state, and runs it
    when you click it:

    | Machine state | Button shows |
    |---|---|
    | Belt lengths unknown | **Retract**, or **Apply Tension** if some belt lengths were remembered from before the machine was switched off (see below) |
    | Retracted | **Extend** |
    | Belts extended | **Apply Tension** |
    | Tensioned, but the belt lengths don't match the saved anchor positions (e.g. a new or moved frame) | **Find Anchors** |
    | Tensioned, and one belt's length doesn't fit with the other three (its length count is wrong, for example after an emergency stop) | **Retract**, then Extend and Apply Tension. Find Anchors would fit the anchors to the wrong length |
    | Ready to cut, and idle | **Park** |

  - **Release Tension:** lets the belts go slack, for example before you take the machine down.
- **Belt lengths and motor currents:** each belt (TL, TR, BL, BR) shows its length in mm and a
  small dial for its motor current. The dial turns from green through blue and orange to red as
  the current rises. Hover over a dial to see the value in mA. A length shows **unknown** when the
  machine doesn't know it, for example when the belt moved while the power was off, it hasn't
  been retracted since power-on, or Apply Tension found its length count wrong.
- **Job row:** Start and Stop for the selected G-code file, and the machine's status. See
  [Stopping and Resuming a Job](#stopping-and-resuming-a-job).
- **Trace Boundary:** appears once a G-code file is loaded. It moves the router around the
  outline of the job, without moving Z, so you can check that the job fits on the stock. Press
  Stop to end the trace where the router is.

### Actions Menu

The Actions menu provides access to:

- **Home Position:** Define and return to the home position
- **Move Machine:** Manual jog controls for X, Y, and Z axes
- **Calibration:** Run the calibration wizard
- **Run G-code:** Execute uploaded G-code files

![Actions Menu](images/guide-06.png)

## Configuring WiFi (Optional)

You can configure Maslow to join your home WiFi for networked access from any device on your network.

### Steps to Connect to Home WiFi

1. Access the web interface via the default `maslow` network
2. Navigate to the "FluidNC" tab or "Network" settings
3. Enter your home WiFi credentials
4. Save and restart the machine

![WiFi Configuration](images/guide-10.png)

## Uploading and Running G-code Files

### Uploading Files

1. Navigate to the "Files" or "Actions" menu
2. Click "Upload files"
3. Select your `.nc` G-code file
4. Wait for the upload to complete

![File Upload](images/guide-12.png)

### Running a G-code File

1. Select the uploaded file from the list
2. Press **Start** (the green button in the job row). The machine must be ready to cut. The
   button turns grey and shows a spinner until the machine starts moving, which can take a few
   seconds while the file is opened.
3. Monitor progress from the dashboard. While the job runs, the left button is grey: there is no
   Pause button. To interrupt a job, press **Stop** (see below).

### Stopping and Resuming a Job

**Stop** halts the machine at once, wherever it is in the job. It also stops the router and saves
the machine's position. Z stays where it is, so the bit may still be in the work.

After a stop, the job row changes to three buttons:

- **Resume from [line]:** runs the job again from the line where it stopped. You can change the
  line number first, using the box or its arrows, for example to repeat a few lines before a
  problem. After you confirm, the machine reads the file up to that line without moving, raises Z
  (to at least 2 mm above Z home, or higher if the job had been higher), starts the router if the
  job had it on, moves to where the line starts, lowers Z slowly and carries on.
- **Stop.**
- **Discard stopped job:** forgets the stopped job, and the row goes back to Start. Choosing a
  different file does the same.

You can re-tension the belts or change the bit before resuming. Raise Z first if the bit is
still in the work. The stopped job is also kept
after a job ends on an error in the file, or on a spindle fault, but not after an alarm.
Switching the machine off forgets it.

![Running G-code](images/guide-13.png)

![Job Progress](images/guide-14.png)

### Visualizing Tool Paths

The web interface can display a visual preview of the tool path, helping you verify the job before running.

![Tool Path Visualization](images/guide-15.png)

## Manual Machine Controls

### Jog Controls

Use the arrow buttons to manually move the machine:

- **X-axis:** Left and right movement
- **Y-axis:** Up and down movement (on vertical setup)
- **Z-axis:** Router depth control

![Jog Controls](images/guide-16.png)

![Movement Controls](images/guide-17.png)

### Zeroing Position

Set the current position as zero for any axis:

1. Move the machine to your desired zero point
2. Click the "Zero" button for the appropriate axis
3. Confirm the new zero position

![Zeroing Position](images/guide-18.png)

### Spindle Control

Control the router/spindle using built-in macros:

- **M3:** Spindle ON
- **M5:** Spindle OFF

![Spindle Control](images/guide-19.png)

## Extending and Retracting Belts

The belts can be extended or retracted from the **Setup** button, and the suggested-next-step
button offers each step in turn.

If the machine was switched off with the belts under tension, it tries to remember each belt's
length when it starts again. It keeps a belt's length only if that belt's spool hasn't turned
while the power was off. If some belts are remembered and others aren't, the suggested step is
**Apply Tension**. That holds the remembered belts, pulls the others tight and checks them. If it
recovers them all, the machine is ready to cut without a full retract. If it can't, it asks you to
retract.

![Belt Controls](images/guide-08.gif)

![Belt Extension](images/guide-26.gif)

## Updating Firmware

Keeping your firmware up to date ensures you have the latest features and bug fixes.

### Firmware Update Process

1. Download the latest firmware from [GitHub Releases](https://github.com/MaslowCNC/Maslow_4/releases):
   - `firmware.bin`
   - `index.html.gz`
   - `maslow.yaml`

2. Access the web interface and go to the "FluidNC" tab

3. Click "Update the Firmware" and select `firmware.bin`

4. Upload the other files using the file upload function

5. Restart the machine

![Firmware Update](images/guide-20.png)

![Update Progress](images/guide-21.png)

> **Note:** If updating from a version before 1.0 to after 1.0, a USB cable is required. See the official documentation for USB update instructions.

## Calibration

Access the calibration wizard from the Actions menu. The wizard will guide you through:

1. Belt extension and retraction
2. Home position definition
3. Anchor point measurement
4. Calibration grid setup
5. Automated calibration process

![Calibration Wizard](images/guide-22.png)

![Calibration Steps](images/guide-23.png)

![Calibration Grid](images/guide-24.png)

For detailed calibration instructions, see [Putting It All Together](../putting-it-all-together-4-1/README.md).

## Tips for Best Results

- **Work Surface:** Use a flat, rigid spoil board to protect your work surface
- **Material Hold-down:** Secure your material firmly to prevent movement during cutting
- **Start Slow:** Begin with conservative feed rates and speeds until you're familiar with the machine
- **Test Cuts:** Always do a test cut on scrap material before cutting your final piece
- **Dust Collection:** Connect a shop vacuum to the dust port for cleaner operation

![Cutting Tips](images/guide-25.png)

## LED Status Indicators

The Maslow 4 control board has two LEDs that communicate machine state at a glance.

| LED | Pattern | Meaning |
| --- | --- | --- |
| **Red** | Slow blink (300 ms) | Error or emergency stop — check the console for details, then power-cycle |
| **Red + WiFi** | Rapid double-blink | Motion-control watchdog fired — power-cycle the machine |
| **WiFi** | Short blinks on startup | Encoding the machine's IP address on the local network |

For a full explanation of each error condition see the [Troubleshooting Guide](../Troubleshooting.md#led-indicators).

## Troubleshooting

### Red LED is blinking

The Red LED blinks slowly (300 ms on/off) when the machine has detected an error. Open the web interface console to read the error message. Common causes are a disconnected encoder or motor cable, a belt that has gone slack, or an emergency stop triggered during a job. The spindle stops, and the state on the main screen shows **Alarm**. After fixing the underlying problem, click the red **Alarm** status button next to **Stop** to turn the LED off and re-enable motion. After an emergency stop during a job, press **Apply Tension** next, which checks the belts. After that, **Resume** continues the job from the line where it stopped.

If **both** the Red and WiFi LEDs flash together in a rapid double-blink, the motion-control watchdog fired. Click the red **Alarm** status button to clear it. If it keeps happening, power-cycle the machine and check for large uploads or heavy WiFi traffic while the machine is running.

### Cannot Connect to WiFi

- Verify you're connecting to the correct network (`maslow`)
- Check the default password (`12345678`)
- Try power cycling the machine

### Web Interface Not Loading

- Manually enter `192.168.0.1` in your browser
- Try a different browser
- Clear browser cache

### Machine Not Responding

- Check all cable connections
- Verify power is connected
- Check the serial connection in the web interface

![Troubleshooting](images/guide-27.png)

## Resources

- [Maslow CNC Forums](https://forums.maslowcnc.com/) - Community support and troubleshooting
- [Official Assembly Guide](https://www.maslowcnc.com/assembly-guide)
- [Firmware Repository](https://github.com/MaslowCNC/Firmware)
- [FluidNC Documentation](https://github.com/bdring/FluidNC)
