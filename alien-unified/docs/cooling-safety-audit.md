# Cooling safety audit

Scope: every way AlienTools Unified can change cooling on an Alienware m16 R1 AMD. Based on review of the AlienFan SDK, the Linux [kernel documentation](https://docs.kernel.org/wmi/devices/alienware-wmi.html) and driver, and tests with fake firmware.

**Status: tested with simulated firmware only. No cooling command has been sent to the laptop.** Default builds do not contain the code that can send one. `-p:LiveCooling=1` includes it.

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

## F1 color

Off until the user turns it on, and off again at each start. It sends only the color of the F1 key, through the lighting filter, while lighting control is on and no keyboard effect from this application is running. A color is sent only when it changes. Turning the option off returns F1 to its earlier color from the same session, if there was one.

## Not known

- Whether the G-Mode status can be read on this laptop. The Linux driver has G-Mode switched off for the AMD model, and the firmware does not list the G-Mode profile (AB). Windows lists the method, which does not prove that it works.
- What the mode reads while G-Mode is on, and what the performance key does.
- Whether the laptop keeps a mode after a restart.
- What each mode does to fan speeds and power limits.
