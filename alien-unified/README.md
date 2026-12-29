# AlienTools Unified

A single Windows application for Alienware lighting, cooling and profiles, built on the AlienTools engine by T-Troll. Target hardware: Alienware m16 R1 AMD.

**Status: Phase 1, application shell.** It starts in Monitor Only mode and does not access hardware. The pages are placeholders.

## Safety rules

- Starting the application or opening the Dashboard must never change fans, CPU boost, power plans, thermal profiles or lighting.
- Every hardware change needs an explicit user action. Getters and setters stay in separate components.
- Automatic control may later persist across restarts once the user enables it. It must not be added before hardware validation, safe initialization, shutdown handling and recovery exist.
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
| `src/SingleInstance.*` | One instance per Windows session; a second launch activates the first |
| `src/ShellWindow.*` | Main window, navigation, status banner, settings form (standard Windows controls) |
| `src/Canvas.*` | Direct2D/DirectWrite child window |
| `src/Log.*` | Diagnostic log |
| `../Common/CustomMutex.*` | Upstream lock, compiled by reference |

The log is `%LOCALAPPDATA%\AlienToolsUnified\logs\alien-unified.log`. At startup, a file over 1 MB is renamed to `alien-unified.log.1`.

## Building

Requires Visual Studio 2026 with toolset v145 and a Windows 10/11 SDK. No other packages.

```powershell
$repo = 'D:\Tools\Projects\alien-tools-unified'
$msbuild = 'C:\Program Files\Microsoft Visual Studio\18\Professional\MSBuild\Current\Bin\MSBuild.exe'
& $msbuild "$repo\alien-unified\alien-unified.vcxproj" -m -p:Configuration=Release -p:Platform=x64 `
  "-p:SolutionDir=$repo\" -p:VCToolsVersion=14.52.37025
```

Use `Configuration=Debug` for a debug build. Output goes to `x64\<Configuration>\alien-unified.exe`.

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
