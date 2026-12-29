# Cooling safety audit

Scope: every way AlienTools Unified can change cooling on an Alienware m16 R1 AMD. Based on review of the AlienFan SDK, the Linux [kernel documentation](https://docs.kernel.org/wmi/devices/alienware-wmi.html) and driver, and tests with fake firmware.

**Status: tested with simulated firmware and on the laptop (see the log below).** Normal builds include it since the user approved that on 2026-12-29. `-p:LiveCooling=0` leaves out the code that can change the mode.

## Result

- The application can switch between Cool, Balanced and Performance, if the firmware lists them. Quiet and Balanced Performance also worked, but were removed at the user's request. It cannot set fan speeds, Manual mode or G-Mode.
- In every mode it offers, the firmware keeps controlling the fans. If the application crashes, the chosen mode stays, and cooling keeps working.
- CPU boost and Windows power plans are not touched.

## Firmware operations

| Method | Operation | Purpose | Handling |
|---|---|---|---|
| Those in the [hardware safety audit](hardware-safety-audit.md) | | Monitoring | Allowed |
| `Thermal_Control` | 0x01 with Cool (A2), Balanced (A0) or Performance (A4), if the firmware lists it; on older models 97 and 99 | Set the thermal mode | Allowed |
| `Thermal_Control` | 0x01 with any other mode, such as 00 (Manual), AB (G-Mode), A1 (Balanced Performance) or A3 (Quiet) | | Refused |
| `Thermal_Control` | 0x02 | Fan speed boost | Refused |
| `GameShiftStatus` | all | G-Mode status and toggle | Refused |
| Anything else | | | Refused |

`ThermalFilter` checks every call between the SDK and WMI, including the arguments.

## SDK hazards

| Hazard | Handling |
|---|---|
| `SetGMode(true)` and `SetGMode(false)` both send the same toggle, so "off" could turn it on | Not called, and stopped by the filter |
| `GetGMode` treats a failed read as "on" | Not used |
| `MonHelper` acts on these values and sets modes when it is created | Not used |

## Rules for changing a mode

1. Read the current mode. If that fails, nothing is sent.
2. Send the command once. It is never repeated automatically.
3. Read the mode for up to one second and show what the firmware reports.

| Event | Behavior |
|---|---|
| Application starts, or a page opens | No command that changes cooling |
| Application starts, and cooling control was on when it closed | Control turns on again. Reads only; the mode is not changed, except to Cool on battery |
| Cooling control enabled | Reads only, then every 2 seconds, so that changes by other programs are noticed |
| Control stopped, application closed, Windows sign-out or shutdown | Returns to the mode from before, unless "Keep this mode after closing" is on. At shutdown, this is limited to 3 seconds |
| Laptop unplugged, or control starts on battery | Changes to Cool, once |
| Plugged in again | Returns to the mode from before unplugging, unless another one was chosen on battery |
| The mode was changed by another program in the meantime | That mode is kept |
| The laptop was in Manual or another mode that is not offered before | Goes to Balanced |
| Crash | The mode stays; see above |
| `alienfan-gui.exe`, `alienrgb-gui.exe` or `AWCC.exe` is running | Cooling control does not start |

## Performance key and G-Mode

- Fn+F1 sends the key F17 and does nothing by itself. While cooling control is on, the application takes this key: it turns Performance (A4) on, or returns to the mode from before. It uses the same rules as the Apply button. If another program has the key, the page says so.
- Performance is the strongest mode the firmware lists. The application does not raise CPU boost, power plans or fan speeds beyond it.
- G-Mode was removed at the user's request. According to the [Linux driver's developers](https://patchew.org/linux/20250611-m16-rev-v1-1-72d13bad03c9@gmail.com), it has a lower power limit than Performance on this model.

## Mode lights

Off until the user turns them on; the choice is remembered. They need lighting control and use the lighting filter. A color is sent only when it changes.

- **Power button:** the color of the current mode. It goes through the chassis slot that is not saved. The SDK's own way, `SetPowerAction`, rewrites six stored blocks for every change, so it stays refused.
- **The keyboard** is not used to show the mode. F1 was meant to turn white in Performance, but coloring one key froze the running Rainbow effect, so this was removed at the user's request.
- The power button's original color is unknown, so the application cannot restore it. After closing, it keeps the last color until the controller shows its own again.

## Not known

- Whether the laptop keeps a mode after a restart. The application returns to the earlier mode before Windows ends, so its own restart test does not show this.
- The CPU's power limit in each mode. Windows cannot read it without a kernel driver.
- What each mode does to fan speeds.

## Measured power

Recorded by the application on this laptop up to 2026-12-29. The highest values depend on what was running, so they are not limits.

| Mode | GPU limit from the NVIDIA driver | GPU, highest | CPU, highest |
|---|---|---|---|
| Cool | 45 W | 45 W | 77 W |
| Balanced | 150 to 175 W | 31 W | 80 W |
| Performance | 175 W | 147 W | 95 W |

## Live test log

| Stage | Result |
|---|---|
| 2, 2026-12-29: modes | Quiet, Balanced, Cool and Performance were accepted and read back. Then every change was refused by the application, because it took the game shift status of 1 in Performance as G-Mode. Stopping therefore left the laptop in Performance. Fixed; to be repeated |
| Power button | Takes a color through the slot that is not saved, seen by the user |
| Fn+F1 | Sends the key F17 and changes nothing by itself. Software has to act on it |
| 1, 2026-12-29: reads only | Passed. Mode Balanced, G-Mode off. No command sent. Power settings and registry unchanged |
| 3, 2026-12-29: all modes and Fn+F1 | Passed after the fix. All five modes were accepted and read back in about 0.2 seconds, also directly after Performance. Fn+F1 switched Performance on and off twice each. The power button followed every change within about half a second, and took the current mode's color by itself at startup. All lighting commands were accepted. Power settings and registry unchanged |
| 4, 2026-12-29: F1 | Did not turn white. The application skipped F1 without saying so, because no keyboard color had been applied. Changed: F1 now always turns white |
| 5, 2026-12-29: F1 with Rainbow | Did not turn white. The application left F1 alone while an effect was running. Changed: only F1's color was sent, without ending the effect |
| 6, 2026-12-29: F1 over Rainbow | The keyboard animation froze. F1 was removed. The power button works as wanted |
| 7, 2026-12-29: last lighting at startup | Brightness, Rainbow on the keyboard and the chassis, and the power button's color were applied. All commands were accepted |
| 8, 2026-12-29: final build | Fn+F1 switched Performance on for 25 seconds and back. The keyboard received nothing and Rainbow kept running. The user felt that the fans do not reach their maximum in Performance: the firmware sets their speed by temperature |
| 9, 2026-12-29: Performance under load | At 89 °C (CPU) and 70 °C (GPU), all four fans ran, at 4688 to 6993 RPM, above the maximum that the firmware states. Cooling control turned on again by itself at startup as administrator, and as a standard user the application said why it did not |
| 10, 2026-12-29: unplugging | From Balanced: Cool, then Balanced again after plugging in, one command each. The rear lights went off and Rainbow returned. All 59 chassis and 8 keyboard reports in the log were byte for byte as expected; the keyboard got none when the power source changed. Power settings and registry unchanged |
| 11, 2026-12-29: restart of Windows, installed version 0.3.0 | In Balanced. The application received the end of the session and reported Balanced in 8 ms. After sign-in the scheduled task started it as administrator without a prompt, and cooling control turned on again without changing the mode. The user confirmed normal operation |

Since version 0.3.0 the application always runs as administrator, so the standard user case in stage 9 no longer occurs.

Closing the application in Quiet, before that mode was removed, returned to Balanced on the laptop.

Not yet tested on the laptop: restarting or shutting down Windows while in Performance.
