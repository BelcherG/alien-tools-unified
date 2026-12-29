# Hardware safety audit: read-only monitoring

Scope: every path that AlienTools Unified uses for monitoring, on an Alienware m16 R1 AMD. Based on source review, tests with fake firmware and fake USB devices, inspection of the built files, and a first live test on 2026-12-29 (see "Live test results").

## Result

- Seven firmware read operations are allowed. No side effect was seen in the live test. Everything else is refused by a filter in the application.
- Lighting controllers can be identified without sending any HID report.
- `MonHelper`, `EventHandler`, `FXHelper`, `ConfigHandler` and `ConfigFan` are not used.
- What the BIOS does internally during a read cannot be proven from source. See "Remaining risk".

## Constructors and initialization

| Code | What it does | Used |
|---|---|---|
| `AlienFan_SDK::Control` constructor | Connects to WMI. Calls no firmware method. Requests process-wide COM security without authentication | Yes. The application sets normal COM security first, so that request is ignored |
| `Control::Probe(false)` | Lists fans, sensors and modes. Also calls `TccControl` operations 1 and 2 (getters) | Yes, through the filter, which refuses `TccControl` |
| `AlienRGB_SDK::Functions` constructor | Nothing | Yes |
| `Functions::AlienFXProbeDevice` | Opens a device for reading and writing, reads its IDs, report sizes and names, sets a timeout | Yes, changed at compile time to open without read or write access and set no timeout |
| `Functions::Reset`, status queries, all color calls | Send HID reports. For API v2, v3 and v5 even the status query sends one | No. The sending functions are removed at compile time |
| `Mappings::AlienFXEnumDevices` | Opens every HID device on the computer | No. Only vendors 187C and 0D62 are opened |
| `Mappings::LoadMappings`, `SaveMappings` | Create or rewrite registry keys | No |
| `MonHelper` constructor | Applies power mode, TCC and XMP; starts fan control | No |
| `EventHandler` constructor | Applies the active profile: lighting, fans, CPU boost, refresh rate | No |
| `ConfigHandler`, `ConfigFan` constructors | Create registry keys | No |

The computer model comes from `GetSystemFirmwareTable`, which returns the copy of the BIOS table that Windows keeps.

## Firmware operations (WMI class `AWCCWmiMethodFunction`)

### Allowed

| Method | Operation | Purpose | When |
|---|---|---|---|
| `Thermal_Information` | 0x02 | System description | Once |
| `Thermal_Information` | 0x03 | List fan, sensor and mode IDs | Once, at most 64 entries |
| `GetFanSensors` | 0x02 | Sensor paired with a fan | Once per fan |
| `Thermal_Information` | 0x04 | Temperature | Every poll, per sensor |
| `Thermal_Information` | 0x05 | Fan RPM | Every poll, per fan |
| `Thermal_Information` | 0x0B | Current thermal mode | Every poll |
| `Thermal_Information` | 0x09 | Maximum fan RPM, as stated by the firmware | Once per fan |

The [Linux kernel documentation](https://docs.kernel.org/wmi/devices/alienware-wmi.html) independently describes all seven as reads. The [kernel driver](https://github.com/torvalds/linux/blob/master/drivers/platform/x86/dell/alienware-wmi-wmax.c) uses this interface for temperatures, fans and thermal modes, and lists "Alienware m16 R1 AMD" by name.

### Refused

| Method | Operation | Reason |
|---|---|---|
| `Thermal_Control` | all | Sets thermal mode (0x01) and fan boost (0x02) |
| `GameShiftStatus` | all | 0x01 toggles G-Mode. 0x02 only reads, but is not needed |
| `TccControl` | all | 0x04 sets the CPU temperature limit. The getters are not needed, and the kernel documentation does not describe this method |
| `MemoryOCControl` | all | 0x03 sets the memory profile. The getter is not needed; the kernel documentation calls the method "very intricate" and undeciphered |
| `Set24BitsLEDColor`, `LEDBrightness` | all | Set lighting |
| `GetThermalInfo2`, `SetThermalControl2` | all | Desktop interface |
| `Thermal_Information` | all others | Not needed, or documented as unknown (0x01, 0x07) |

## Power readings

`PowerReader` runs only while the Cooling page is selected, because watching the graphics card can keep it awake. It uses no firmware calls.

| Source | Calls | Changes anything |
|---|---|---|
| Windows performance counter `Energy Meter(RAPL_Package0_PKG)` | Read | No |
| NVIDIA driver library `nvml.dll`, loaded only from System32 | `nvmlInit_v2`, `nvmlDeviceGetHandleByIndex_v2`, `nvmlDeviceGetPowerUsage`, `nvmlDeviceGetEnforcedPowerLimit`, `nvmlShutdown` | No. The functions that set limits are never looked up |

## Safeguards

1. **Interface.** The window receives plain data (`HardwareSnapshot`). `HardwareReader` has only `Connect` and `Poll`. The SDK object is private to `LiveReader.cpp`.
2. **Firmware filter.** `FirmwareFilter` sits between the SDK and WMI. It passes the operations above and refuses the rest, including unknown ones. Refused calls are listed in the diagnostic report.
3. **HID.** `RgbDetection.cpp` compiles the SDK with every sending function and registry write replaced by a function that fails.
4. **Build switch.** Since the live test was accepted, default builds include read-only hardware access. `-p:LiveHardware=0` leaves it out.
5. **Failure handling.** Failed or implausible readings show as `--`, never as old values. After three failed polls in a row, polling slows from 2 to 30 seconds.

## Evidence

`tests/alien-unified` runs the real SDK and the real application code with fakes that record every call:

- Of 3,072 method and operation pairs, exactly the seven are allowed.
- All eight SDK setter calls, and the ACPI lighting setters, fail without reaching the firmware.
- In a full connect and poll, and in 1,000 failed polls, the firmware receives only allowed operations.
- Only the two vendors' devices are opened, without read or write access, and all are closed.

Imports of the monitoring-only build in Phase 2, before lighting and cooling control were added: no HID report function, `DeviceIoControl`, registry write, power setting or service function.

## SDK defects worked around

Not changed upstream. The filter prevents each one:

- `Probe` uses an uninitialized pointer if the WMI class has no instance.
- `Probe` releases an object twice if the class has no thermal method.
- `Probe` lists resources without a limit, so faulty firmware could make it run forever.

## Remaining risk

- **BIOS behavior.** Each read runs vendor code in the BIOS. The kernel documentation reports a firmware bug where reading a different, unused function (GPIO status) changes it. No such report is known here for the seven reads, and the live test showed no change, but it was short.
- **Administrator rights.** Windows requires them for temperatures and fans (confirmed). Since version 0.3.0 the application always runs with them, so a fault in it could do more harm. The filters and separate interfaces limit what reaches the hardware.
- **Sensor meaning.** Sensors 0x01 (CPU) and 0x06 (GPU) come from the SDK and the kernel driver. The two extra fans are named after their paired sensor; which physical fans they are is not confirmed.
- **Slow calls.** A read may take long enough to cause brief stutter. The user noticed no problem in the live test; the call time was not measured.

## Live test results

Alienware m16 R1 AMD, 2026-12-29, Release build with live access.

| Stage | Result |
|---|---|
| A: standard user | Both controllers detected: `0D62:D2B0` API v5, `187C:0551` API v4. Firmware access denied by Windows, as expected. No firmware calls sent |
| B: administrator, 96 seconds | 47 polls, none failed. Temperatures and fan speeds plausible. Thermal mode constant (0xA0). Only `TccControl` 0x01 and 0x02 refused |
| C: administrator, light use | 191 polls in about 6.5 minutes including stage B, none failed. Thermal mode constant. Shortened by the user |

- The active power plan, processor power settings (including CPU boost), AlienTools registry keys and compatibility settings were unchanged after every stage.
- The user confirmed that the lighting did not change and the system was stable.
- The firmware lists four fans (0x32, 0x33, 0x35, 0x37) and each of its two sensors twice. Fans 0x35 and 0x37 read 0 RPM throughout.
- Maximum fan speeds, read once on 2026-12-29 in a test build, then approved by the user for normal builds: 0x32 3800, 0x33 4030, 0x35 4915 and 0x37 4536 RPM. These are the firmware's own figures; no published figures for this model were found to compare them with. **They are not the real limits.** In Performance with the CPU at 89 °C and the GPU at 70 °C, the user saw 4688, 4888, 6993 and 5635 RPM, 21 to 42% above them. The application therefore shows the highest measured speed instead, and the firmware's figure only in the diagnostic report.
- According to the user, the laptop has five fans, one of them for the memory. The firmware lists four, so the fifth cannot be monitored through this interface.

**Not tested in these stages:** heavy load (seen later, see the maximum fan speeds above), sleep and wake (skipped by the user), a run of 30 minutes or more, and comparison with another monitor. The sensor list and fan names were corrected after this test; the corrected version has since been in normal use on the laptop.

## Live test procedure

`alienrgb-gui` and Alienware Command Center must not be running.

**Before**

1. Record the active power plan, CPU boost setting and AlienTools registry keys. Note the lighting and fan noise.
2. Build the application. Check its imports again.

**Stage A: standard user, about 1 minute.** Possible only before version 0.3.0, which always requires administrator rights. Start the application normally. Expected: both RGB controllers are detected. Temperatures and fans probably report that administrator rights are needed. Lighting must not change.

**Stage B: administrator, about 2 minutes.** Start it as administrator and export the report. Pass criteria:

- Temperatures and fan speeds are plausible and change over time.
- The thermal mode is the same in the first and last reading.
- The only refused calls are `TccControl` 0x01 and 0x02.
- Everything recorded before the test is unchanged. Lighting and fan behavior are unchanged.

**Stage C: administrator, about 30 minutes.** Leave it running through light and heavy use and one sleep and wake cycle. Compare readings with another monitor if one is already installed. Watch for stutter.

**Stop at once** if the lighting, fan behavior or thermal mode changes, if another call is refused, or if the computer stutters or freezes. Close the application; it has no settings to undo. If something still looks wrong, restart the computer.
