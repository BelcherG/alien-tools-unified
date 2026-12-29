# Cooling safety audit

Scope: every way AlienTools Unified can change cooling on an Alienware m16 R1 AMD. Based on review of the AlienFan SDK, the Linux [kernel documentation](https://docs.kernel.org/wmi/devices/alienware-wmi.html) and driver, and tests with fake firmware.

**Status: tested with simulated firmware. On the laptop, only stage 1 of the live test was done: reading the mode and the G-Mode status. No cooling command has been sent to it.** Default builds do not contain the code that can send one. `-p:LiveCooling=1` includes it.

## Result

- The application can switch between the automatic thermal modes that the firmware lists. It cannot set fan speeds, Manual mode or G-Mode.
- In every mode it offers, the firmware keeps controlling the fans. If the application crashes, the chosen mode stays, and cooling keeps working.
- CPU boost and Windows power plans are not touched.

## Firmware operations

| Method | Operation | Purpose | Handling |
|---|---|---|---|
| Those in the [hardware safety audit](hardware-safety-audit.md) | | Monitoring | Allowed |
| `GameShiftStatus` | 0x02 | Read the G-Mode status | Allowed |
| `Thermal_Control` | 0x01 with an automatic mode that the firmware lists (this laptop: A0 to A4) | Set the thermal mode | Allowed |
| `Thermal_Control` | 0x01 with 00 (Manual), AB (G-Mode) or an unlisted mode | | Refused |
| `Thermal_Control` | 0x02 | Fan speed boost | Refused |
| `GameShiftStatus` | 0x01 | Toggle G-Mode | Refused |
| Anything else | | | Refused |

`ThermalFilter` checks every call between the SDK and WMI, including the arguments.

## SDK hazards

| Hazard | Handling |
|---|---|
| `SetGMode(true)` and `SetGMode(false)` both send the same toggle, so "off" could turn it on | Not called, and stopped by the filter |
| `GetGMode` treats a failed read as "on" | Not used. A failed read means "unknown" |
| `MonHelper` acts on these values and sets modes when it is created | Not used |

## Rules for changing a mode

1. Read the current mode. If that fails, nothing is sent.
2. If G-Mode is on, nothing is sent. The user turns it off with its key.
3. Send the command once. It is never repeated automatically.
4. Read the mode for up to one second and show what the firmware reports.

| Event | Behavior |
|---|---|
| Application starts, or a page opens | No cooling command |
| Cooling control enabled | Reads only, then every 2 seconds, so that key presses are noticed |
| Control stopped, application closed, Windows sign-out or shutdown | Returns to the mode from before, unless "Keep this mode after closing" is on. At shutdown, this is limited to 3 seconds |
| The mode was changed with a key in the meantime | That mode is kept |
| The laptop was in Manual mode before | Goes to Balanced |
| Crash | The mode stays; see above |
| `alienfan-gui.exe`, `alienrgb-gui.exe` or `AWCC.exe` is running | Cooling control does not start |

## Mode lights

Off until the user turns them on; the choice is remembered. They need lighting control and use the lighting filter. A color is sent only when it changes.

- **Power button:** the color of the current mode. It goes through the chassis slot that is not saved. The SDK's own way, `SetPowerAction`, rewrites six stored blocks for every change, so it stays refused.
- **F1:** white while G-Mode is on, then its earlier color again. Colors cannot be read, so F1 is left alone until the user has applied a color to it once (the last lighting counts), and while a keyboard effect is running.
- The power button's original color is unknown, so the application cannot restore it. After closing, it keeps the last color until the controller shows its own again. If the application is closed while G-Mode is on, F1 stays white until the next start.

## Not known

- Whether the power button accepts a color through this slot. Its light may be reserved for the stored power animations.
- Whether the G-Mode status is correct. The live test read "off" without an error. The Linux driver has G-Mode switched off for the AMD model, and the firmware does not list the G-Mode profile (AB). Windows lists the method, which does not prove that it works.
- What the mode reads while G-Mode is on, and what the performance key does.
- Whether the laptop keeps a mode after a restart.
- What each mode does to fan speeds and power limits.

## Live test log

| Stage | Result |
|---|---|
| 1, 2026-12-29: reads only | Passed. Mode Balanced, G-Mode off. No command sent. Power settings and registry unchanged |
