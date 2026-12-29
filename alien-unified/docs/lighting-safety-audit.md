# Lighting safety audit

Scope: every way AlienTools Unified can change lighting on an Alienware m16 R1 AMD. Based on review of the AlienRGB SDK, OpenRGB's independent [driver for this type of chassis controller](https://gitlab.com/CalcProgrammer1/OpenRGB/-/blob/master/Controllers/AlienwareController/AlienwareController.h), and tests with fake USB devices.

**Status: colors, brightness and effects passed the live test, and the last lighting returned after a restart of Windows.** See the test log below. Since then, default builds include lighting control, off until the user enables it. Once enabled, it stays on across restarts (see Last lighting). `-p:LiveLighting=0` leaves the sending code out.

## Result

- Colors and brightness can be set with the few commands listed below. A filter in the application refuses everything else.
- None of the chassis commands used for color is a save command. For chassis brightness and for the keyboard, no source says whether the device keeps the value after a restart.
- The current colors cannot be read, so the application cannot restore them.

## Last lighting

At the user's request, the application applies the last lighting when it starts, if lighting control was on when it closed.

- Colors, effects, brightness and the mode light choice are kept in a text file, never in the devices.
- Only changes that the devices accepted are saved. A failure keeps the earlier file.
- When the file is read, damaged lines, unknown lights and the power button are ignored. All commands still pass the filter.
- It is not applied while `alienrgb-gui.exe` or `AWCC.exe` is running. The Lighting page then says why.
- Applying it again after sleep has not been built: in earlier use the lights kept their colors.

## Devices

| Device | USB ID | Lights |
|---|---|---|
| Keyboard | `0D62:D2B0`, SDK API v5 | 90 key lights from `devices.csv` |
| Chassis | `187C:0551`, SDK API v4 | 0 Rear Stadium Top, 1 Rear Stadium Bottom, 2 Rear Alienhead |

Chassis light 4, the power button, is not on the Lighting page. It can only show the thermal mode, if the user turns that on (see the [cooling safety audit](cooling-safety-audit.md)); this works on the laptop. The upstream file names lights 0 and 1 the other way round; the names here follow the live test.

## Commands

### Allowed

| Device | Bytes | Purpose |
|---|---|---|
| Chassis | `03 21 00 04/01/03 FF FF` | Clear, start and play on slot 0xFFFF. OpenRGB calls it "Non-saved animation slot" |
| Chassis | `03 27` | One color for a list of lights, or for the power button alone. OpenRGB notes that it causes a color flash |
| Chassis | `03 26` | Dimming, 0 to 100% |
| Chassis | `03 23` | Zone for the effect steps that follow |
| Chassis | `03 24` | Up to 3 effect steps: pulse or morph, 500 to 5000 ms, tempo 250 for pulse and 15 for fades (OpenRGB's highest and lowest) |
| Keyboard | `CC 94`, `CC 93` | Start of a change, status query |
| Keyboard | `CC 8C 02`, `CC 8C 13` | Key colors, end of colors |
| Keyboard | `CC 8B 01 FF` | Show the change |
| Keyboard | `CC 83 38 9C` | Brightness |
| Keyboard | `CC 80` | Built-in effect 2, 3, 8, 9, 10 or 14, each with its own color mode, speed value 1 to 10; or effect off |

The filter checks the whole report: length, light IDs, counts, value ranges, and that unused bytes are zero.

### Refused

| Bytes | Reason |
|---|---|
| Chassis `03 21` with actions 2, 5, 6, 7, or any slot other than 0xFFFF | Saves an animation in the controller, or selects a saved one as default or startup |
| Chassis `03 22` | Stored power button colors and power states |
| Chassis `03 FF` | Erases the controller's flash memory, according to OpenRGB |
| Effects with other values than those above | Unknown |
| Anything else | Unknown |

## SDK hazards

| Hazard | Handling |
|---|---|
| `WaitForReady` waits forever while the chassis controller is busy | Stops after 2 seconds with an error |
| Status functions pass an uninitialized buffer, whose first byte must be the report ID | The buffer is prepared before the call |
| `AlienFXInitialize` opens every HID device until one matches | Only the two USB IDs above can be opened |
| `SetAction`, `SetPowerAction`, `SaveLightsState` and `SetMultiAction(save)` can write to device memory | Not called, and stopped by the filter |
| `SetAction` puts a fourth step in a report that has room for three, which cuts off its blue value | Chassis effects are sent with the SDK's sending function, three steps per report |
| Several functions ignore failed sends | The filter records the first failure, and the device then gets no more commands |

`Mappings`, `FXHelper` and `EventHandler` are not used. No registry key is written.

## Effects

**Tested on the laptop.** See the test log.

- **Chassis.** Pulse, Breathing, Morph, Spectrum and Rainbow are lists of steps for each zone. Starting a change clears the running animation, so the effects of all zones are sent again each time. OpenRGB does the same.
- **Keyboard.** The controller runs its effects on the whole keyboard. A key color first turns the effect off. The keys not selected then have an unknown color.
- **Keyboard Spectrum and Rainbow.** The bytes come from [USB recordings of Alienware Command Center](https://gitlab.com/CalcProgrammer1/OpenRGB/-/issues/3877) on the same laptop model and keyboard (`0d62:d2b0`). Spectrum is effect 14; Rainbow is effect 3 with the controller's own colors. The recordings do not show what the last byte (1 or 5) means. Both work on this laptop.
- **Restart.** Whether an effect survives is not reliable, according to the user. See the test log.

## Safeguards

1. **Off until enabled.** The code that can send is created only when the user presses **Enable lighting control**. This lasts until they stop it, also across restarts.
2. **Few causes.** Commands are sent only by **Apply color**, **Apply effect** and **Apply brightness**, to apply the last lighting at startup, to show the thermal mode if the user turned that on, and to turn the rear lights off on battery and on again. Selecting, choosing a color, moving the slider, stopping and closing send nothing.
3. **Separate interface.** Monitoring uses `HardwareReader` and another copy of the SDK that cannot send.
4. **Pace.** Chassis commands are at least 60 ms apart, with at least 1 second after a change is shown. The rear lights and the power button are changed in one update when both have to change. OpenRGB uses the same times because the controller "doesn't like" many commands at once.
5. **One program at a time.** Control cannot be enabled while `alienrgb-gui.exe` or `AWCC.exe` is running.

## Evidence

`tests/alien-unified` runs the real SDK and application code with fake devices that record every report:

- All 256 command bytes, each with all 256 values of a second byte, for both devices: only the commands above pass.
- All 65,535 saved chassis slots are refused.
- The SDK's save and power button functions are stopped, and so are effects with other values. Only allowed commands reached the fake device.
- A device that is busy, crashed, unplugged or not answering gives an error within 5 seconds of simulated time, and gets nothing more.
- Opening and closing the devices sends nothing.

## Remaining risk

- **Keyboard memory.** No independent description of the keyboard commands was found. The upstream application sends the same ones for normal color changes.
- **Other lights.** Setting one key left the other keys as they were. Setting one chassis zone appears to leave the other zones as they were.
- **Interrupted change.** If a device fails partway, its lights may show anything until the next change or a restart.
- **Fake devices.** They show what is sent, not how the real controllers react.

## Live test log

| Attempt | Result |
|---|---|
| 1, 2026-12-29: Rear Alienhead to blue | Stopped by the application before anything was sent. It treated a zero status as a crashed controller. That rule was wrong: the reply repeats the last command, so it can be zero before the first one. Now a zero counts as a crash only after a command. Every report and status is written to the log |
| 2, 2026-12-29: Rear Alienhead to blue | Passed. The status before the first command was all zeros, as assumed. Four reports were sent, all accepted: clear, start, color for light 2, play. The user saw the Alienhead turn blue and reported no problem. Power settings and registry were unchanged |
| 3, 2026-12-29: both stadium zones | All commands accepted, and each reached the light number it was meant for, but the names were swapped: the user saw light 1 at the bottom and light 0 at the top. Names corrected. Light 0 kept its green when light 1 was set to red afterwards |
| 4, 2026-12-29: top to red, bottom to light blue, with corrected names | Passed. The user confirmed that both names match the correct locations. No keyboard command had been sent up to this point |
| 5, 2026-12-29: Esc to red | Passed. First keyboard change: start, status, one key color, end of colors, show, all accepted. Esc turned red, the other keys kept their blue, and Esc and typing still work. Power settings and registry were unchanged |
| 6, 2026-12-29: all keyboard to red | Passed. All 90 key lights were sent once and accepted. The user saw the whole keyboard change and the power button stay as it was |
| 7, 2026-12-29: brightness 100%, 30%, 50% | Passed. All commands accepted, and the user confirmed that brightness works. The SDK rounds down, so the chassis was dimmed to 29% and 49%; the application now rounds up |
| 8, 2026-12-29: chassis effects | Breathing (Rear Alienhead) and Rainbow (both stadium zones) work at the same time, and a solid color on one zone leaves the effects of the others running. A solid color stops Breathing. All commands accepted; power settings and registry unchanged. Fading was choppy at speeds 5 and 10 with tempo 250, so fades now use 15. With 15 the user called Breathing, Morph, Spectrum and Rainbow very smooth. Pulse keeps 250 and works |
| 9, 2026-12-29: keyboard effects | Breathing, Pulse, Morph, Side Wave and Bounce work, and speed 10 is faster than 1. Typing works. A solid color ends an effect. Effects 4 (Dual Wave) and 11 (Laser) were accepted but did not work, so they were removed. Effect 14, called Rainbow upstream, is Spectrum. All commands accepted; power settings and registry unchanged |
| 10, 2026-12-29: brightness during effects | Passed at 37% and 100%, both devices |
| 11, 2026-12-29: keyboard Spectrum and Rainbow | Passed with the recorded commands. Rainbow looks choppy at speeds 5 and 6, and smooth but too fast at 10; its command has no known value for smoothness. The user reports that the rainbow shown before Windows starts looks much smoother. The BIOS has no setting for it, and what produces it is unknown |
| 12, 2026-12-29: restart of Windows, installed version 0.3.0 | Passed. After sign-in the application applied brightness, Rainbow on both devices and the power button's color. All commands were accepted, and the user confirmed normal operation |
| Lighting kept by the devices | Not tested. From earlier shutdowns the user reports that effects are sometimes kept and sometimes not. Something sets the lighting before Windows starts, and the BIOS has no setting for it. The application therefore does not rely on it and applies the last lighting itself |

## Live test plan (approved, run in stages by the user)

**Before:** close `alienrgb-gui`. Take a photo or note of the current lighting. Build to a separate folder. Administrator rights were not needed for this test; since version 0.3.0 the application always has them.

| Step | Action | Expected |
|---|---|---|
| 1 | Enable lighting control, wait 10 seconds | No light changes |
| 2 | Rear Alienhead to blue | It turns blue. Note what the other zones do |
| 3 | Rear Stadium Top, then Bottom, to red and green | The right zone changes each time |
| 4 | Esc to red | Esc turns red. Note what the other keys do |
| 5 | All keyboard to white | All keys turn white |
| 6 | Brightness 50%, then 100% | Both devices dim, then return. The power button does not change |
| 7 | Stop lighting control and close | No light changes |
| 8 | Restart the computer | Note which colors and brightness appear. This shows whether anything was kept |

**Stop at once** if the power button changes, a wrong light changes, an error appears, or the keyboard stops typing properly. Close the application. If something still looks wrong, shut the computer down completely and start it again. If the old colors do not return, they can be set again here or in the application that set them.

## Live test plan for effects (approved, run in stages by the user)

Same rules as above. Speed 5 unless stated.

| Step | Action | Expected |
|---|---|---|
| 1 | Rear Alienhead: Breathing, blue | It fades in and out. Other zones do not change |
| 2 | Rear Stadium Top: solid green | Green, and the Alienhead keeps breathing |
| 3 | Rear Alienhead: solid blue | Breathing stops |
| 4 | All chassis: Pulse, Morph, Spectrum, Rainbow, one at a time | Each matches its name. Note the speed |
| 5 | Keyboard: Breathing | The whole keyboard fades. Typing works |
| 6 | Keyboard: speed 1, then 10 | Shows which end is faster |
| 7 | Keyboard: the other seven effects, one at a time | Note what each really does |
| 8 | All keyboard: solid color | The effect stops and all keys have the color |
| 9 | Brightness 50% and 100% during an effect | It dims and returns. Note whether the effect stops |
| 10 | When convenient: leave an effect on and shut down fully | Note what appears at the next start |
