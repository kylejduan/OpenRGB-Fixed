# Fixes and validation

OpenRGB Fixed is an independent fork of upstream OpenRGB
`5e81e26fcc65d3dacfb76b0a30ec0142ec7bb131` (`release_candidate_1.0rc3.1`).
Original source: <https://github.com/CalcProgrammer1/OpenRGB/tree/5e81e26fcc65d3dacfb76b0a30ec0142ec7bb131>.
The upstream project is maintained at <https://gitlab.com/CalcProgrammer1/OpenRGB>.

## Windows idle activity in fixed.14

The Windows Lightspeed watcher opens a separate read-only handle for
seven-byte short reports. It waits for the earliest of a notification,
a stop request, a scheduled slot check or 30 seconds. A timeout leaves
the read pending. The worker cancels any outstanding read and waits for
completion before releasing its buffer. The existing HIDAPI and shared
command paths remain available when the dedicated reader cannot open.
Device removal uses the same retry and recovery logic as the HIDAPI path.

OpenRGB used to request a 0.5 ms timer interval every 500 ms for the
entire session. It now requests precision during hardware discovery and
timed device operations and releases it after two quiet seconds, checked
every 500 ms. Receiver ownership checks and keyboard keepalives release
precision as soon as the query finishes unless another update still needs
it. Outside direct mode the keyboard worker waits for a mode change or
shutdown. A matching multimedia timer request protects against another
component releasing its own request. The timer thread sleeps until needed.

This behavior applies when all local controllers use the scoped timing
code. The initial set covers Kingston Fury DRAM, MSI GPU v2, Mystic Light
185 and 761, Corsair V2 hardware mode and Logitech Lightspeed. Loading
a plugin or registering any other local controller keeps continuous timing
for the rest of the session. No settings or profile changes are required.

The Windows tests cover overlapping timer requests and idle release, as
well as a real overlapped pipe read across timeouts, disconnect and stop.
The portable receiver tests also run with an interruptible event source.

## Hardware discovery in fixed.13

On Windows, the normal scan starts a single HID enumeration while the
detection thread checks the I2C buses, memory and graphics cards. The worker
finishes before HID drivers run. Registration order stays the same. Safe
mode continues to query individual IDs. Other operating systems keep HID
enumeration on the detection thread.

The Windows Lightspeed driver reuses a complete pair of short and long
report interfaces. It falls back to fresh enumeration for ambiguous pairs,
missing interfaces or failed opens. Receiver return checks always use a
fresh list. The first enabled libusb detector reads the USB IDs for the
pass. A missing ID skips redundant scans only when every descriptor was
read and UsbDk is unavailable. Detection keeps its original path on a
match or any uncertainty.

Windows caches successful board and system identity queries on the
detection thread. MSI and Gigabyte check board support before probing
Super I/O. DDR5 detection skips the sensor read when the first hub read
already failed. Memory module copies keep the original JEDEC identifier.
The ROG Arion and Seagate detectors release their full SCSI lists.

The device enumeration and SPD tests exercise scan lifetime, interface
matching, USB fallback, empty slots, page recovery and memory module
copies. To compare real launches, check the detection completion timestamp,
device order and profile results in the log. Debug logging includes the
number of HID interfaces and enumeration time.

## Standalone startup and SDK waits

On Windows, a standalone launch of fixed.10 spent about five seconds checking
for a local SDK server. The detection thread gave up after ten 5 ms checks
and then joined the client thread. That thread could still be waiting for
four seconds in the socket connection attempt and another second in its retry
delay. A trace with hardware detection disabled reproduced both the early
failure message and the delay before the client stopped.

The detection thread now makes one nonblocking loopback connection attempt
with a 50 ms wait budget. A successful socket goes directly to the SDK client.
An unsuccessful attempt starts no client threads. The operating system can
round the wait up or schedule the thread later. Saved and explicit connections
keep their normal connection timeout and retry behavior.

The client uses notifications for protocol negotiation, controller discovery,
list refreshes and shutdown. It reads a complete header even when TCP splits
it across multiple reads. Windows uses a cancellable receive so shutdown can
join the listener without waiting for a socket timeout. Writes send complete
packets with a deadline. Socket shutdown wakes a blocked writer when the peer
stops reading. Rescan notifications discard replies from the previous list,
and a missing ambiguous reply leads to a reconnect. A late protocol reply cannot
change the format after the client selects legacy mode. Callbacks run after
releasing their registration mutex, so a callback can unregister itself.
Headless launches wait for initialization without polling every millisecond.

Three Windows runs against a reserved, non-listening loopback port measured
median connection-check times including cleanup of about 5,030 ms with
fixed.10 and 62 ms with the updated client. In a separate Linux test, delaying
the controller count reply for two seconds reduced median voluntary context
switches for the test process from 1,844 to 1 over three runs. These results
cover the isolated SDK paths. They exclude hardware detection and profile
application.

The `network_client` regression uses the real client and a loopback fixture
to exercise an absent server, current and legacy handshakes, controller
transfer, overlapping device list changes, reconnect, an explicit client,
callback self-unregistration and shutdown with a partial reply or stalled
writer. A full application fixture checks that explicit command line clients
list a delayed SDK device before exiting.

### Rescans and connection waits in fixed.12

The server skips a requested description if its index no longer exists.
The client used to wait two seconds for that reply and then reconnect. It
now requests the new count as soon as any old count reply has been consumed.
If the index is outside the new list, the client can immediately enumerate
the remaining devices. When the index can be reused, the client still waits
for the old description or reconnects at the original deadline. Further
notifications cannot keep extending that deadline. The loopback test covers
both cases, including an unrelated reply and a second overlapping rescan.

The SDK client tab copies names and zone details under the controller list
lock before building the Qt tree. Its buttons use connections owned by the
widgets. In an offscreen Qt test, 100 updates grew the old tab from 3 to
303 signal mappers. The new tab created none. The test also checked device
replacement, saved clients and disconnection.

TCP connection waits round a fractional millisecond up. Rounding down
previously made the last part of the wait poll repeatedly with a zero
timeout.

## Logitech input queues

Before fixed.12, each device setup waited 300 ms per interface for an empty
queue to return. A Powerplay mat and mouse sharing two interfaces paid this
cost four times. The first attempt now discards only reports already available.
If setup fails, retries retain the original 300 ms quiet period. A receiver
slot reported asleep uses one attempt when a separate, enabled watcher handle
can observe its wake. Shared or disabled watchers retain ten attempts. A
missing name ends an attempt before further feature queries. The 64-report
and one-second drain limits remain. Connection checks, matched replies,
receiver announcements and RGB power recovery keep their own deadlines.

The `logitech_connection_drain` test feeds queued reports to both interfaces
for two slots. Three Windows runs with a simulated receiver took 1.24 to
1.26 seconds on fixed.11 and 61 to 62 microseconds with the new drain. The
test checks the queue contents and absence of blocking reads on empty queues.
These timings exclude real device response times.

## Shared Logitech receiver handles

A Powerplay receiver can expose both the mat and its paired mouse through the
same HID handles. The original controller objects each closed those shared
handles during destruction. Rescanning could therefore close a live sibling's
handle and later close it again. The observed Windows crash was heap corruption
(`0xc0000374`) in `hidapi!hid_close`.

The usage map now holds `std::shared_ptr<hid_device>` with a `hid_close` deleter.
The final owner closes each handle exactly once. Failed detection attempts are
destroyed promptly, and a device that succeeds on the final retry is accepted.
Powerplay and its paired mouse remain enabled.

## Controller worker shutdown

The RGB worker can still be using a hardware driver when a derived controller
destructor releases it. Stopping the worker in the base destructor happens too
late. Cleanup now joins every hardware controller worker before deleting any
controller or bus. It also serializes cleanup with the background work that
uses controllers after detection, including startup profile application.

## Idle controller workers

Each controller worker waits on a condition variable when no LED or mode
update is pending, instead of waking after a one-millisecond sleep to check
again. Update publication and shutdown use the wait mutex, so a wakeup
cannot be missed between checking the flags and entering the wait. The worker
releases that mutex before device calls, so they can queue another update.

Mode-before-LED order and reset-before/reset-after coalescing are retained,
including requests arriving during an update being dropped in the default
clear-after mode. Shutdown still waits for an active hardware transaction. Synchronization lives
behind the existing worker pointer, preserving the controller's field layout.
Plugins that compile their own copy of `RGBController.cpp` must use matching
updated code. Fixed.8 uses a fork-specific plugin API value (`0x46495808`) so
older upstream-API-4 binaries are rejected instead of being treated as compatible.
Rebuild plugins against this fork. This does not change the network SDK protocol.
The `device_worker_notifications` tests cover publication, reentrant updates,
coalescing, ordering and idle shutdown without hardware or Qt. These tests do
not establish physical LED timing or a whole-application performance gain.
Native MSVC probes measured lower worker cycle totals at low update rates,
but higher totals at 144-240 updates per second across five synthetic devices.
The event-driven design trades polling overhead for wakeup cost; it is not a
universal active-throughput improvement.

## Corsair V2 hardware keepalive

The hardware controller's keepalive retains its existing refresh intervals,
but its idle wait is interruptible during shutdown. Exit and rescan no longer
need to wait out the remaining 12.5-second sleep. Foreground full, zone and
single-LED updates share an I/O mutex with keepalive frames. All three foreground
send paths refresh the timestamp. A cached mode flag keeps the keepalive from
reading the public mode field concurrently with mode changes. Cleanup joins the
device worker and keepalive before releasing the driver. Hardware transactions
already in progress still have to finish.

## Corsair V2 initialization

The initial VID/capability request now clears its output buffer before filling
the command fields. Previously only three bytes were initialized, leaving the
mandatory HID report ID and reserved payload bytes with indeterminate values.
The transport regression checks the actual request; filling uninitialized stack
storage with a known pattern makes the old code fail and the correction pass.
This adds a single buffer initialization during detection, with no periodic
work. It does not establish the cause of a particular physical startup failure.

## Per-update allocation and repaint work

Fixed.9 removes repeated work from three active paths:

- The logger uses thread-safe local-static initialization without locking a
  singleton mutex on every call. When a message has no enabled destination,
  it returns before formatting or allocation. Startup messages still buffer
  until the file destination is configured; GUI history, stdout verbosity,
  fatal escalation and dialog callbacks retain their existing behavior.
  Disabled or unavailable file logging now discards its backlog instead of
  retaining every message indefinitely for a possible later file. An explicit later configuration can retry opening the file. GUI history
  is independent and remains available when enabled.
- Corsair V2 hardware packets reuse their byte storage and pass the private
  helpers' color vectors by reference. Full, zone, single-LED and keepalive
  paths already share the hardware I/O lock. After capacity is established,
  frame construction uses one vector allocation rather than three. The public
  by-value driver method is retained. Packet bytes and hardware timing are
  unchanged; the software-mode driver is not changed.
- Device preview refreshes call Qt `update()` so repeated queued refreshes
  can share a paint. The final preview still uses the latest device state.
  A structural zone resize retains its immediate repaint before selection
  handlers use the updated layout.

The real logger regression covers hidden, buffered, GUI, stdout, fatal,
dialog, disabled-file and failed-file cases. The real Corsair packet builder is tested
against both endpoint layouts and empty, growing and shrinking LED arrays.
An allocation assertion runs on native and address-sanitized builds; the
thread-sanitized build retains packet correctness checks and uses the
sanitizer's allocation interceptors.

Focused software probes found two avoided allocations per hidden log call,
two fewer allocations per steady-state Corsair frame, and equivalent final
pixels when Qt combined a burst of preview refreshes. These are isolated
software costs, not whole-application speedups or hardware throughput claims.
A one-minute read-only Windows idle sample on a five-controller setup reported
no CPU time at the process counter's resolution and about six thread context
switches per second. It does not establish zero overhead or a gaming FPS gain.
No hardware refresh interval, timer-resolution request or network protocol was
changed for this pass. Physical reboot and sleep/resume acceptance still
require checking the connected hardware.

## Corsair V2 busy-handle startup recovery

On a K70 RGB PRO V2, a failed reboot selected lighting resource `0x01`, while a
working restart of OpenRGB selected `0x22` with the same packet size and device.
Probing while the keyboard was in onboard mode and pre-opening lighting handle
zero both reproduced status `0x03` on the real keyboard. That status does not
establish that the preferred lighting resource is unsupported.

Fixed.10 establishes software ownership before probing lighting resources. It
also closes the handle and retries the same resource when it is busy.
Initialization uses a separate reply buffer, checks the returned command and
length, and treats missing or malformed replies as transport failures. Such
failures only select a different lighting format if the legacy resource accepts
a probe. A valid explicit rejection still permits fallback for devices that require resource `0x01`. Each resource
gets at most three attempts, with bounded reads and deadlines. These checks run
only during initialization; regular frame timing and keepalive intervals are
unchanged. Startup logs record the selected resource and successful recovery.

The K70 negotiates 1025-byte output reports. The transport's frame and drain
buffers now accommodate that size, including the report ID. Regression tests
exercise busy handles, timeouts, read/write failures, short/stale replies,
unsolicited-report floods, explicit fallback, and full-sized reports. The old
code fails the recovery assertions and AddressSanitizer detects its one-byte
stack-buffer overrun with the full-sized-report fixture.

These tests and the controlled real-device reproduction establish the targeted
failure and recovery path. A successful warm restart alone does not establish
that every physical reboot or sleep/resume scenario is fixed.

## Profile colors after automatic rescan

Automatic profile restoration now queues both the mode and its saved per-LED
colors together. A mode update alone does not repaint Direct mode on every
device. Modes that do not use per-LED colors retain their mode-only update;
the bounds check for the extra LED update also handles empty mode lists.

This automatic-restore helper deliberately does not signal UI callbacks from
its background thread. Callback registration semantics remain unchanged.
The standalone tests cover per-LED, effect, empty and invalid mode cases.

The real lower Corsair driver's input drain also retains signed HID errors
and stops after at most 64 reports. A disconnected device or a continuous
report stream can no longer trap that drain in an unbounded loop. Tests use
the real transport with a fake HID endpoint; physical recovery is separate.

## Evidence and limits

The standalone C++ tests compile the actual protocol and worker implementations:

| Test | Behavior checked |
| --- | --- |
| `logitech_receiver_lifetime` | Mat-first and mouse-first destruction, continued use by the survivor, failed initialization attempts, and exactly one close per handle |
| `device_worker_lifetime` | A blocked hardware transaction must finish before driver destruction; repeated worker stop is safe |

Both tests failed on the unpatched baseline at their intended assertions and
passed with the fixes under AddressSanitizer and UndefinedBehaviorSanitizer.
The worker test exercises `StopDeviceThread()` directly; it does not execute
the entire `ResourceManager::Cleanup()` or its background-task mutex.

The original Windows build was exercised with repeated real GUI rescans,
profile loads, and clean exits while Powerplay, a paired G502 X PLUS, Kingston
Fury DDR5, an ASUS Z790 board, and an RTX 4090 remained detected. These are
results from one hardware setup, not coverage of every upstream device.
CI validates compilation and the standalone tests without physical RGB devices.

## G502 lighting recovery

On 2026-09-12, a G502 X PLUS was detected but ignored color commands. A rescan
and profile reload after stopping Logitech's LampArray service restored visible
red. Restarting that service and applying blue also worked. This does not
establish that the service caused the original failure, and it does not justify
disabling that service for every user.

The subsequent [lighting RCCA](Logitech-Lighting-RCCA.md) reproduced failure after
a software-control handoff and recovery with an explicit static parameter,
without a rescan or restart. The legacy driver now checks control and power
before explicit updates, uses the correct feature-generation commands, and
validates replies. These changes are separate from the lifetime fixes.

Physical reboot, sleep/resume, and future driver-update behavior were not part of
that validation; see the reconnect recovery below. See
[Troubleshooting](Troubleshooting-Fixed.md) if a detected device ignores color
commands. Protocol replies and an updated preview alone do not prove the LEDs
changed.

## Lightspeed reconnect recovery

On 2026-09-16, after several reboots, the G502 X PLUS showed its onboard blue
although OpenRGB had applied the saved magenta profile without errors. A direct
HID++ read showed RGB Effects software control `0` with event flags `6`.
OpenRGB claims control as `3` with flags `5`, so another host had taken the
device back to firmware lighting. Logitech's LampArray service contains a HID++
`0x8071` client with software-control, user-activity, and device-connect
handlers, which makes it the likely writer. The same `0/6` state had appeared on
2026-09-13 immediately after the mouse woke. The fixed.2 driver only reclaimed
control inside an explicit update, and nothing requested one. A mouse that was
asleep during detection was also never registered.

Each legacy Lightspeed receiver now gets one watcher thread:

- It waits in a 250 ms read on its own handle to the receiver's short-report
  interface for device connection notifications, which identify the slot and
  whether its link is up. Device queries on the shared handle cannot consume them.
- For each linked `0x8071` device it reads software control every 30 s, and
  while control is held also reads RGB power: two 20-byte requests, each with a
  one-second reply window. It sends nothing while the receiver reports the link
  down, and backs off to 120 s when a device does not answer. Devices without
  `0x8071`, such as the Powerplay mat, are not polled.
- When control is lost, it requests the controller's normal mode update. The
  existing driver path reclaims control, restores RGB power with its settle
  interval, and repaints. A 5 s quiet window prevents repeated requests. Each
  further loss doubles that window up to 120 s, and the count resets after ten
  minutes without one, so another application driving the device is not fought
  ever faster. Ownership is checked before any periodic refresh, and refreshes
  pause while losses continue, because a refresh reclaims control and would
  otherwise hide the takeover. The first three losses are logged, then only
  every power of two.
- A device can also repaint its own default while keeping our software control,
  so ownership checks alone are not enough. Colours are re-applied 1.5 s and
  10 s after a link comes up, when RGB power returns to full, and every five
  minutes for host-painted colours (`repaint_seconds`, 0 disables). Refreshes
  skip device-side animations, which a re-apply would restart, and devices in
  RGB power save, which a re-apply would cancel. Breathing takes per-LED colours
  but is a device-side animation, so any mode with a speed is excluded. The
  controller records that decision on its own thread whenever a mode is
  applied; the watcher never reads mode state the GUI may be changing.
- When a slot that failed detection links up, was already linked when detection
  failed, or links up without having been enumerated at all, it retries creation
  0.5 s, 3 s, 10 s, 60 s and 5 min later, then every 5 min while it stays
  linked, one initialization attempt each. A successful attempt applies the
  last loaded profile to the controller, updates it, and only then registers it,
  so the GUI and SDK never see it change. A profile is remembered when it is
  loaded even if none of its devices are present yet.
- If reads on the receiver fail three times in a row, the receiver was unplugged
  or re-enumerated, for example by a USB reset on resume, and every handle the
  slots hold is dead. The watcher stops all device traffic and registers the
  receiver as missing with `ResourceManager`. Every 5 s the detection thread,
  which owns HID enumeration on macOS, looks for it: its own short-report
  interface path, or, if it moved ports, a receiver of the same model that no
  running watcher owns. A found receiver resolves only one missing receiver,
  preferring the one whose path it has. After two consecutive sightings it
  rescans and re-applies the last loaded profile. The receiver stays tracked
  until detection actually rebuilds it; if the scan fails, for example because
  the receiver reset again, it is retried after about one minute and then every
  five. Missing receivers survive rescans, so two receivers unplugged together
  are both recovered, and exit stops the check before cleanup. The
  receiver counts as recovered only once a rescan has opened both of its
  interfaces and started its watcher. With the GUI running, the rescan is
  posted to the GUI thread and runs exactly as the Rescan button does, after
  any open modal dialog has closed and any running detection has finished,
  because a rescan frees every controller and such a dialog may hold one. Exit
  stops return checks before the GUI is destroyed. Without a GUI it runs on the
  detection thread. A receiver whose long-report interface is not yet available
  is not used, so it stays tracked until a later check finds it complete.
  Recovery covers receivers that were already watched; it is not general
  hotplug discovery, and upstream detection groups identical receivers, so one
  receiver per model is supported.
- A late device is built only when the receiver's long-report interface is
  open, and a controller whose second connection check fails is discarded
  rather than registered as an empty "Idle Lightspeed Device"; the slot is
  retried instead.
- If a second handle to the short-report interface cannot be opened, the
  watcher reads the shared command handle without blocking, under the receiver
  lock. A device query can then consume a link report, so link state is not
  trusted: sleeping slots are still polled at the backoff interval and pending
  slots are retried every 5 min, including after a link-down report.

The Powerplay mat uses the older `0x8070` RGB page, and every rescan sets it up
again, including automatic ones. Its LED and effect queries used the upstream
pattern of writing a request and accepting the next report within 300 ms. They
now use the same matched, one-second transactions as `0x8071`.

`ResourceManager::Cleanup()` stops watchers before any controller or handle is
released. A late device is queried without holding the background lock;
registering it and re-applying lighting wait until detection, startup profile
application, and cleanup are idle. If the watcher is stopping, an unregistered
controller is stopped and discarded, so a rescan or exit waits for at most one
initialization attempt. That attempt is bounded: the wireless connection query,
inherited from upstream as a read with no timeout, now waits at most one second
for this slot's own reply, and read-queue flushes stop after 64 reports or one
second. A
no-reply backoff never polls faster than the configured interval.
Device initialization now holds the receiver mutex so a late device cannot
interleave with its sibling's lighting transaction.

The first fixed.3 installation exposed an older detection fault. Every
initialization query wrote a request and accepted the next report within 300 ms.
After a wake, replies had been measured at about 487 ms, so one late reply shifted
every later answer and the attempt failed validation. In that start all ten
attempts failed over 64 s, although the mouse answered normally minutes later;
fixed.2 logs show the same fault as occasional 14 s and 35 s registrations. The
queries now use the matched request path with a one-second deadline and abandon
an attempt on a missing reply.

A Windows restart at 21:36 the same evening exposed the same fault one step
earlier. Receiver enumeration also read a fixed number of reports: at boot the
receiver acknowledged the reconnect request first and announced both devices
after the 300 ms reads. Detection invented slot 0, retried it for 21 s, and
registered neither the mouse nor the Powerplay mat, leaving the mouse in firmware
blue. Register reads now wait for their own replies, and announcements are
collected until every paired device has reported or 3 s pass. The watcher starts
even when enumeration finds nothing, so late announcements still register devices.

| Test | Behavior checked |
| --- | --- |
| `logitech_lighting_control_read` | One GET, no claim; `-1` on no reply within the deadline or write failure; `-2` and no I/O without `0x8071` |
| `logitech_lighting_init_locked` | A new device sends nothing while a sibling holds the receiver mutex |
| `logitech_lighting_init_slow` | Name, feature and LED queries stay paired with their replies when every reply takes 450 ms |
| `background_worker` | Idle wait runs work under a free mutex and abandons the wait on stop while the mutex stays held |
| `logitech_enumeration_*` | Both paired devices found when announcements precede or follow the acknowledgement by 800 ms, with a sleeping mouse, with a stale report queued before a register reply, and when notifications must be enabled |
| `logitech_watcher_*` | Late creation after link up, when linked at detection, or for a slot enumeration missed, with retries that continue while linked and stop when the link drops; no polls while the link is down; re-apply after link up and on periodic loss; quiet window; contention backoff with a bounded log, which periodic refreshes can neither bypass nor postpone; no-reply backoff; receiver removal stops device traffic and is reported once; transient read failures recover and clear it; shared-handle reads never block or hold the lock while idle, and pending slots keep retrying after a link-down report; unsupported devices ignored; malformed reports ignored; prompt stop |
| `background_worker` (return tracking) | A missing receiver is reported after two consecutive sightings; a miss resets the count; it stays tracked until recovery is confirmed, with 12 and then 60 sightings before each retry; one found receiver resolves one missing receiver, preferring its own path, and confirming it clears only that entry |
| `logitech_lighting_init_8070*` | Powerplay `0x8070` setup pairs each LED and effect query with its own reply when replies take 450 ms and when unrelated, wrong-function, and other-application reports arrive first; the upstream reads failed both |
| `logitech_lightspeed_modes` | The real Lightspeed controller, built from a fake mouse, refreshes Direct and Static but never Off, Spectrum Cycle, or Breathing |
| `logitech_connection_*` | The connection query matches this slot's reply or error, ignores other slots' reports, gives up within its deadline on a silent receiver, and a streaming receiver cannot stall the read-queue flush |

Deliberately breaking link-down gating, the quiet window, backoff, unsupported
device handling, post-link checks, link-state parsing, creation retries, the
linked-slot schedule, or name reply matching made the matching test fail. CI also runs the suite under ThreadSanitizer. Doing
so exposed an upstream race: the `RGBController` base constructor started the
device thread through a virtual call while the derived constructor was still
writing the vtable pointer. The thread is now started with a non-virtual call. Physical acceptance of the installed build is recorded in the
[lighting RCCA](Logitech-Lighting-RCCA.md#reconnect-and-takeover-follow-up-2026-09-16).

## MSI MAG X870E TOMAHAWK MAX WIFI

The Mystic Light 761 controller selects a board configuration by its exact DMI
name. The MAX revision of the MS-7E59 board reports
`MSI MAG X870E TOMAHAWK MAX WIFI (MS-7E59)`, which was missing from the table.
Detection found the USB controller (`0DB0:0076`) but logged
`Found Board ... but does not have valid config` and registered nothing.

The board now uses the configuration shared by every other 761 board: the JAF
header and JARGB 1 to 3 in zone-based direct mode. Each JARGB header shows one
direct color; its resizable length (0 to 30) only sets the length of hardware
effects. Upstream master lists `MSI MAG X870E TOMAHAWK WIFI (MS-7E59)` and
`MSI MAG X870E TOMAHAWK MAX WIFI PZ (MS-7E84)` but not this name.

Hardware test, 2026-11-05, Windows 11 on this board with the fixed.7 build:
detection registered `MSI MYSTIC LIGHT`; a static Direct color set on JARGB 1
to 3 lit an ASUS ROG Loki power supply's ARGB fan on one of those headers; the
color was saved to a profile, and after a clean exit and restart that profile
loaded successfully on the board alongside Kingston Fury DDR5, Powerplay, a
G502 X PLUS, and a Corsair K70 RGB PRO. Hardware effects and per-LED control
were not tested. CI covers compilation only.

## Provenance

- Imported upstream source archive SHA256:
  `83fbf2c628508733ec3b73877e5bdb34f904b2135645763b1ca7c61d92e87e5d`.
- Recovered original local repair patch SHA256:
  `6987fac148d1edc4a5c10def7a1c9f3533def997784ba0a6edc957062a473262`.
- Public builds retain the same lifetime corrections and report the fork's
  actual Git revision instead of the old local build's fixed revision string.

The full source and original authors' notices are preserved under
[GPL-2.0-or-later](../LICENSE). Dependencies retain their own licenses.
