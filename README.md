# OpenRGB Fixed

[![Build and tests](https://github.com/kylejduan/OpenRGB-Fixed/actions/workflows/build.yml/badge.svg)](https://github.com/kylejduan/OpenRGB-Fixed/actions/workflows/build.yml)

An independent [OpenRGB](https://openrgb.org/) fork that fixes shared Logitech
receiver handle ownership, controller shutdown races, and lighting-control
recovery. It keeps Powerplay and its paired mouse enabled during device rescans.

Based on OpenRGB **1.0rc3.1**, commit `5e81e26`. This is the complete application
source, including the upstream device controllers, GUI, profiles, and SDK.
It is not an official OpenRGB release.

## Download

Get the **Windows x64 portable ZIP** and its SHA256 checksum from
[Releases](https://github.com/kylejduan/OpenRGB-Fixed/releases).
Starting with fixed.15, [verify the GitHub build attestation](Documentation/Building-Fixed.md#verify-a-release)
for the ZIP or the extracted `OpenRGB.exe`. The attestation identifies the
source commit and build workflow. The executable has no Windows Authenticode
signature, so Windows may show an unknown publisher.

Extract the whole ZIP into a dedicated folder and run `OpenRGB.exe`.
The [Microsoft Visual C++ x64 runtime](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist)
is required. RAM/SMBus access also requires PawnIO and an administrator launch.

Linux and macOS users can [build from source](Documentation/Building-Fixed.md).
The [Build and tests workflow](https://github.com/kylejduan/OpenRGB-Fixed/actions/workflows/build.yml)
builds the application and runs regression tests on Windows, Ubuntu and macOS
for pushes to `main` and pull requests. Hardware compatibility still depends
on upstream device support.

## What is fixed

- **Lower Windows idle activity** lets the Powerplay receiver wait for
  notifications and scheduled checks. Supported controllers release the
  high-resolution timer after a quiet period. Plugins and other hardware
  keep the continuous timing request for compatibility.
- **Hardware discovery** overlaps the Windows HID inventory with memory
  detection. It reuses USB and receiver information within one scan and
  avoids repeated board queries and memory reads. New scans still look
  for newly connected devices.
- **Standalone startup** uses a 50 ms timeout for the local SDK check. If a
  server answers, OpenRGB uses that connection to retrieve its devices. The
  client sleeps between replies, handles overlapping rescans, and stops during
  a pending read or send. Explicit command line clients wait for their device
  list before applying options. If a rescan removes a requested device, the
  client can use the new device count to continue on the same connection.
- **Faster Powerplay and Lightspeed detection** drains reports already in
  each input queue on the first attempt. Failed setups retain the original
  quiet period on retry. A sleeping receiver slot uses one startup attempt
  when its dedicated watcher can register it on wake. Device queries retain
  their full response windows.
- **Less per-update work:** hidden log messages skip formatting and allocation;
  disabled or unavailable file logging no longer retains a hidden backlog. Corsair V2
  hardware frames reuse their packet storage, and preview repaint requests
  can be combined by Qt. Hardware refresh intervals remain unchanged.
- **Idle controller workers:** workers wait for queued updates instead of
  polling every millisecond, while retaining the existing update coalescing.
- **Corsair V2 hardware lifecycle:** interruptible keepalive waits remove the
  long idle exit/rescan delay, frame writes are serialized, and disconnected
  handles or report floods cannot trap the input drain in an endless loop.
- **Corsair V2 startup recovery:** software ownership is established before
  resource probing, and a busy lighting handle is closed and retried instead
  of selecting an incompatible lighting format. Startup replies are
  checked, and HID buffers include the largest negotiated report size.
- **Corsair V2 initialization:** the capability request starts with a defined
  report ID and zeroed reserved bytes instead of uninitialized stack data.
- **Colors after automatic rescan:** saved per-LED colors are queued with the
  restored mode, including devices whose mode update alone does not repaint.
- **Shared Powerplay/mouse handles:** the final controller owner closes each
  receiver HID handle exactly once, preventing the rescan double-close.
- **Failed detection retries:** failed controller objects are released, and
  success on the last permitted attempt is accepted.
- **Shutdown ordering:** active controller workers finish before their hardware
  drivers and buses are destroyed. Cleanup also waits for background controller
  work such as startup profile application.
- **Legacy Logitech lighting recovery:** explicit color updates reacquire lost
  `0x8071` software control and RGB power, use an explicit static-color parameter,
  allow the RGB engine to settle after power recovery, and validate receiver
  replies. See the [lighting RCCA](Documentation/Logitech-Lighting-RCCA.md).
- **Reliable Lightspeed detection:** receiver enumeration and device setup pair
  every query with its own reply, so slow post-wake replies and boot-time report
  ordering no longer skip the mouse or the Powerplay mat.
- **Lightspeed reconnect recovery:** a small watcher per Lightspeed or Powerplay
  receiver repaints a paired device with its current OpenRGB colors when it
  reconnects, when RGB power returns, when it loses software lighting control,
  or if its own firmware repaints its default while OpenRGB still holds control.
  A device that was asleep during detection is registered when it wakes and
  receives the last loaded profile. A watched receiver that is unplugged and
  reconnected, or re-enumerated after resume, triggers a rescan that restores
  the last loaded profile.
- **MSI MAG X870E TOMAHAWK MAX WIFI:** the Mystic Light 761 controller now
  recognizes this MS-7E59 board by its full name, exposing its JAF and three
  JARGB headers. Upstream lists only the non-MAX board name for MS-7E59.

Read the [root-cause analysis, validation, and provenance](Documentation/Fixes.md).

## Known limits

This fork uses a fork-specific binary plugin compatibility version. Plugins built
for upstream OpenRGB API 4 are rejected; rebuild them against this fork's current
headers and controller implementation. Releases since fixed.11 share the
FIX9 plugin API. Rebuild plugins from older releases. The network SDK
protocol is unchanged.

Reconnect recovery applies to devices behind a legacy Lightspeed or Powerplay
receiver on Windows and macOS. CI builds and tests macOS, but macOS recovery has
not been tested on hardware. One receiver of each model is supported. It
checks each awake device every 30 seconds and shortly after it reconnects, and
refreshes static colors every five minutes, so a wrong color can show for up to
that long. Another application continuously writing
to the same device can still interfere; the watcher then logs a warning and
backs off to one attempt every two minutes instead of fighting it faster. See
[Troubleshooting](Documentation/Troubleshooting-Fixed.md#lightspeed-reconnect-watcher)
to change the interval or turn it off.

Recovery after a receiver is reconnected rescans every device and re-applies
the last loaded profile, replacing unsaved changes. Full Windows reboot,
sleep/hibernation/resume, and future driver-update behavior need physical
testing on your hardware. The application
does not disable Logitech services or Windows Dynamic Lighting for you.

## Setup, startup, and updates

See [Troubleshooting and persistence](Documentation/Troubleshooting-Fixed.md)
for missing RAM, ignored colors, elevated startup, and rollback. Save your own
profile and use only one startup entry. To request saved colors after Windows
wakes, enable **Set Profile on Resume** using the
[resume setup instructions](Documentation/Troubleshooting-Fixed.md#sleep-hibernation-and-resume).
That setting is separate from login startup and is disabled by default.

This portable fork does not automatically replace its executable; updates are
intentional downloads from this repository.

## Build and test

[Build instructions](Documentation/Building-Fixed.md) cover the complete app.
The regression tests need only a C++17 compiler and CMake:

```sh
git clone https://github.com/kylejduan/OpenRGB-Fixed.git
cd OpenRGB-Fixed
cmake -S tests -B build/regression -DCMAKE_BUILD_TYPE=Debug
cmake --build build/regression --config Debug --parallel
ctest --test-dir build/regression -C Debug --output-on-failure
```

## Contributing and license

Report fork-specific bugs with the
[bug-report template](https://github.com/kylejduan/OpenRGB-Fixed/issues/new?template=bug_report.md)
and submit [pull requests](https://github.com/kylejduan/OpenRGB-Fixed/pulls).
Include the build revision, OS, device model, connection type, reproduction
steps, and relevant log excerpts. Remove personal device paths and serials
before posting logs. See [Contributing](CONTRIBUTING.md).

OpenRGB Fixed preserves OpenRGB's **GPL-2.0-or-later** licensing and original
copyright notices. See [LICENSE](LICENSE) and
[third-party notices](THIRD_PARTY_NOTICES.md). OpenRGB and its device support are
the work of [the upstream project and contributors](README.upstream.md); this
fork carries focused receiver and lighting repairs and its own release tooling.
