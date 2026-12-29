# AlienTools Unified

A single Windows application for Alienware lighting and cooling, built on the AlienTools engine by T-Troll. Target hardware: Alienware m16 R1 AMD.

**Status: version 0.3.0, [released](https://github.com/BelcherG/alien-tools-unified/releases/tag/unified-0.3.0) on 2026-12-29.** It controls lighting and thermal modes; the firmware runs the fans. At first, the application is in Monitor Only mode and shows temperatures, fans and diagnostics. On the Lighting page, press **Enable lighting control** to change colors, brightness and effects. Until then nothing is sent to the lights. From then on, the application remembers the last lighting and applies it each time it starts, until you press **Stop lighting control**. All of it has been tested on the laptop, including a restart of Windows: the application started by itself and applied the last lighting. What the lights show between power-on and sign-in is not controlled by the application.

Monitoring reads the hardware but cannot change it (see the [audit](docs/hardware-safety-audit.md)). The application always runs as administrator, because temperatures, fan speeds and thermal modes need it. Windows asks for permission each time you open it, but not when it starts with Windows (see below).

The Cooling page shows the thermal mode and readings. Press **Enable cooling control** to change the mode. The application remembers that control was on and turns it on again at the next start. It does not change the mode at startup, except to Cool on battery. While cooling control is on, Fn+F1 turns Performance on, and then returns to the mode from before. An option shows the current mode as the color of the power button:

| Mode | Power button |
|---|---|
| Cool | Cyan |
| Balanced | Green |
| Performance | Red |
| Manual or unknown | White |

While the Cooling page is open, it also shows the power use of the processor and graphics card, and records per thermal mode, in `%LOCALAPPDATA%\AlienToolsUnified\power.txt`:

- **GPU limit:** what the NVIDIA driver allows. It can move within a mode.
- **CPU and GPU, highest:** the highest average over 10 seconds, on mains power. Windows cannot read the CPU's limit without a kernel driver, so this shows what a mode allows only after a heavy load in that mode.

Quiet and Balanced Performance are left out at the user's request. If another program sets one of them, the application still shows its name, with blue or yellow on the power button.

On battery, the application changes to Cool and turns the rear lights off (both stadium zones and the alienhead on the back). When the laptop is plugged in again, the earlier mode and lighting return. A mode or color chosen on battery is kept. The thermal mode follows only while cooling control is on, and the rear lights only while lighting control is on.

G-Mode is left out: on this laptop it has a [lower power limit than Performance](https://patchew.org/linux/20250611-m16-rev-v1-1-72d13bad03c9@gmail.com).

To try the Dashboard, Lighting and Cooling pages without hardware, start the application with `--simulate`. Other scenarios: `--simulate=partial`, `=fail`, `=denied` and `=unsupported`.

## Installing

Download `AlienToolsUnified-Setup-<version>.exe` from the [releases](https://github.com/BelcherG/alien-tools-unified/releases) and run it. Windows asks for permission once. There is nothing else to install: the application uses only what is part of Windows, plus the NVIDIA driver for graphics power.

- **Not signed:** Windows SmartScreen may warn about a downloaded copy. **More info**, then **Run anyway** continues.
- **Only for the Alienware m16 R1 AMD.** On other models, Setup warns first. A silent installation stops there.
- **What it adds:** `C:\Program Files\AlienTools Unified`, a Start menu shortcut and an entry under installed apps. **Start with Windows, as administrator** is optional.
- **Updating:** the application does not look for new versions. Run the newer Setup. It closes the running application, which returns to the earlier thermal mode, and keeps the settings.
- **Uninstalling:** use installed apps in Windows. It also removes the scheduled task, and asks whether to delete the settings.

To build the installer, install Inno Setup 6 (`winget install JRSoftware.InnoSetup`), then run this in the repository folder. The result is in `x64\installer`.

```powershell
powershell -ExecutionPolicy Bypass -File alien-unified\installer\build-installer.ps1
```

Before a release, raise the version in `src/version.h` and `alien-unified.rc`. Releases are tagged `unified-<version>`, because plain version tags belong to upstream.

## Notification area and startup

Closing the window leaves the application running, with an icon in the notification area. Its menu opens the window, changes the thermal mode while cooling control is on, and exits. While the window is hidden, readings are taken every 10 seconds instead of every 2.

**Start with Windows, as administrator** on the Settings page is off until you turn it on. The application then:

1. Copies itself to `C:\Program Files\AlienTools Unified`.
2. Adds a scheduled task, "AlienTools Unified", that starts this copy with `--tray` when you sign in.

- **Why a task:** a Windows service cannot show a window or icon, or receive Fn+F1.
- **Why a copy:** the task gives administrator rights without asking. In an ordinary folder, any program could replace the exe and get those rights too. Only administrators can change the copy or the task.
- **After building a new version:** exit the running copy, start the new build and press **Update installed copy**. Or run the new Setup.
- **Turning it off** removes the task, and the copy unless it is running or Setup installed it.

## Appearance

Dark mode is on by default, with an aurora behind the controls. Both can be turned off on the Settings page.

- **The aurora shows only while the application is in focus.** Otherwise it fades out and is removed, and nothing moves. If animation is turned off in Windows, it stands still.
- **Cost:** it moves in about 30 small steps a second. Measured on the RTX 4080 Laptop, graphics power was 11.0 W with it and 10.8 W without.
- High contrast in Windows always uses the system colors.

The choices are in `%LOCALAPPDATA%\AlienToolsUnified\appearance.ini`.

## Safety rules

- Starting the application or opening the Dashboard must never change fans, CPU boost, power plans or thermal profiles. It applies the last lighting only if the user turned lighting control on and has not turned it off. `--no-restore` starts without that.
- Every other hardware change needs an explicit user action. Getters and setters stay in separate components.
- The only automatic changes are the ones listed below, and only while the user has that kind of control turned on. This choice persists across restarts. Anything more, such as fan curves, first needs hardware validation, safe initialization, shutdown handling and recovery.
- The Dashboard and Diagnostics get readings only through `HardwareReader`, which has no setters. See the [hardware safety audit](docs/hardware-safety-audit.md).
- Lighting changes only while the user has enabled lighting control, when they press an Apply button, when the last lighting is applied at startup, to show the thermal mode if they turned that on, or for the rear lights when the power source changes. Nothing is saved in the devices. See the [lighting safety audit](docs/lighting-safety-audit.md).
- The thermal mode changes only while the user has enabled cooling control, and only when they press Apply or Fn+F1, choose a mode in the notification area, or when the power source changes. Stopping or closing returns to the earlier mode unless the user chose to keep the new one. See the [cooling safety audit](docs/cooling-safety-audit.md).
- Check constructors before using an engine class. These write to hardware or system settings when created or started:

| Upstream code | Side effect |
|---|---|
| `MonHelper` constructor | Applies the saved power mode and overclock settings, starts fan control |
| `EventHandler` constructor | Applies the active profile: lighting, fans, CPU boost, display refresh rate |
| `UpdateLightDevices` | Sends brightness, effects and colors to newly found devices |
| `ConfigHandler`, `ConfigFan` constructors | Create registry keys |
| `ResetDPIScale` | Writes a compatibility setting to the registry |

## Structure

| File | Purpose |
|---|---|
| `src/main.cpp` | Startup and message loop |
| `src/CommandLine.h` | Command-line options |
| `src/Startup.*` | Starting with Windows: the scheduled task and the copy in Program Files |
| `src/SingleInstance.*` | One instance per Windows session; a second launch activates the first |
| `src/ShellWindow.*` | Main window, navigation, status banner, notification area icon, settings form (standard Windows controls) |
| `src/Theme.*` | Dark mode: colors and drawing of the standard controls |
| `src/Aurora.*` | Aurora and card behind the controls (DirectComposition) |
| `src/Appearance.h` | Saved appearance choices |
| `src/Canvas.*` | Direct2D/DirectWrite child window: text and value tiles |
| `src/HardwareReader.h` | Read-only hardware interface and the data it returns |
| `src/LiveReader.cpp` | Reads real hardware through the AlienFan SDK |
| `src/FirmwareFilter.*` | Filter that passes only known read operations to the firmware |
| `src/RgbDetection.*` | Finds lighting controllers with the AlienRGB SDK, without its write functions |
| `src/SystemIdentity.*` | Computer manufacturer and model |
| `src/sdk/AlienFanSdk.cpp` | Compiles the AlienFan SDK by reference |
| `src/SimulatedReader.cpp` | Made-up readings for testing |
| `src/Monitor.*` | Polls the reader on its own thread |
| `src/LightingController.h` | The only interface that can change lighting |
| `src/LiveLighting.cpp` | Changes lighting through the AlienRGB SDK |
| `src/LightEffects.cpp` | Names and devices of the built-in effects |
| `src/LightingFilter.*` | Passes only the lighting commands that are needed |
| `src/SimulatedLighting.cpp` | Lighting devices for testing |
| `src/LightingSession.*` | Runs lighting control on its own thread while it is enabled |
| `src/LightingSettings.*` | The last lighting: saving, loading and applying it again |
| `src/LightMap.*` | Keys and chassis zones, from the upstream `devices.csv` inside the exe |
| `src/LightMapView.*`, `src/LightingPage.*` | Lighting page |
| `src/ThermalController.h` | The only interface that can change the thermal mode |
| `src/LiveThermal.cpp` | Changes the thermal mode through the AlienFan SDK |
| `src/ThermalFilter.*` | Passes only monitoring reads and the listed automatic modes |
| `src/SimulatedThermal.cpp` | Thermal modes for testing |
| `src/ThermalSession.*` | Runs cooling control on its own thread while it is enabled |
| `src/CoolingPage.*` | Cooling page |
| `src/PowerReader.*` | Reads power use from Windows and the NVIDIA driver |
| `src/PowerRecord.*` | What was measured in each thermal mode |
| `src/Report.*` | Dashboard text and diagnostic report |
| `src/Log.*` | Diagnostic log |
| `installer/alien-unified.iss` | Installer (Inno Setup) |
| `installer/build-installer.ps1` | Builds the application and the installer |
| `../Common/CustomMutex.*` | Upstream lock, compiled by reference |

The last lighting is in `%LOCALAPPDATA%\AlienToolsUnified\lighting.txt`; deleting the file forgets it. With `--simulate`, a separate file is used.

The log is `%LOCALAPPDATA%\AlienToolsUnified\logs\alien-unified.log`. At startup, a file over 1 MB is renamed to `alien-unified.log.1`.

## Building

Requires Visual Studio 2026 with toolset v145 and a Windows 10/11 SDK. No other packages; the installer also needs Inno Setup 6.

```powershell
$repo = 'D:\Tools\Projects\alien-tools-unified'
$msbuild = 'C:\Program Files\Microsoft Visual Studio\18\Professional\MSBuild\Current\Bin\MSBuild.exe'
& $msbuild "$repo\alien-unified\alien-unified.vcxproj" -m -p:Configuration=Release -p:Platform=x64 `
  "-p:SolutionDir=$repo\" -p:VCToolsVersion=14.52.37025
```

Use `Configuration=Debug` for a debug build. Output goes to `x64\<Configuration>\alien-unified.exe`.

Add `-p:LiveHardware=0` to build without monitoring. Add `-p:LiveLighting=0` to build without the code that sends to the lights. Add `-p:LiveCooling=0` to build without the code that changes the thermal mode.

## Tests

Build these like the application, then run them from `x64\<Configuration>\tests`. They do not contact hardware.

| Project | Checks |
|---|---|
| `tests/alien-unified` | Read-only filter, SDK setters, controller detection, failures, report, polling, lighting and cooling commands, startup task |
| `tests/power-mode-blink` | Caps Lock fix in the upstream fan code |

## Compiler version

This project does not pin a compiler version, so it also builds in the IDE. The upstream projects do; see below.

## Upstream compiler pin

Upstream projects set `VCToolsVersion` to 14.50.35717. Without that toolset they fail with `MSB8070`. Passing `-p:VCToolsVersion=14.52.37025` on the command line overrides the pin without editing them.

**What is known**

- Upstream commit `e520e0a` (2026-05-24) added the pin with the message "Compiler version downgrade (bug in 18.0)". It gives no symptom, affected file or bug report.
- The date fits MSVC 14.51 (compiler 19.51), which shipped with Visual Studio 18.6.

**Possible causes (not confirmed)**

- Microsoft's [July 2026 preview update](https://devblogs.microsoft.com/cppblog/msvc-build-tools-preview-updates-july-2026), which targets 14.52, lists "cl.exe 19.51 Regression: Miscompiles Plain Code" as [fixed](https://developercommunity.visualstudio.com/t/C-compiler-miscompiles-doctest-CHECK/11099010).
- The [14.52 release candidate post](https://devblogs.microsoft.com/cppblog/msvc-build-tools-version-14-52-release-candidate-now-available) lists "Bad code gen for x64/x86 with msvc v19.51 VS18.6 with /O2 and inlined methods".

**Consequence**

A miscompile gives no build error, so a clean 14.52 build does not prove the engine is safe. Before engine code controls hardware, compare its behavior in Debug and Release, and ask upstream what failed.

## Warnings C4311 and C4302

Both come from `Common/Common.cpp:50`, where `Blinker` converts its `LPVOID` thread argument to `int`.

- **No address is truncated.** The only caller, `BlinkNumLock(int)`, widens an `int` to pointer size to pass it by value. Converting back returns the same number.
- **It is the only such place in the `alienrgb-gui` build.** A rebuild with C4302, C4311, C4312, C4267 and C4826 forced on in every project found no other.
- **Related defect, fixed.** The count came from `MonHelper::powerMode`, a `WORD`. A failed power-mode read stored -1 as 65535, which could toggle Caps Lock 131,072 times, for about 11 hours. `PowerChangeNotify` in `FanCurve.cpp` now treats such a value as unknown and does not blink. Test: `../tests/power-mode-blink`.

`alien-unified` does not compile `Common.cpp`. If it is needed later, use `static_cast<int>(reinterpret_cast<INT_PTR>(lparam))` and limit the count.

## License

MIT; see `../LICENSE`. Based on [AlienTools](https://github.com/T-Troll/alien-tools) by T-Troll.
