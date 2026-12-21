# Changelog

Format: [Keep a Changelog](https://keepachangelog.com/), versions: [SemVer](https://semver.org/).

## [Unreleased]

## [0.7.2] - 2026-12-21

- Make default-on Better Stack reporting work on fresh installs with a public submission-only DSN, without private Logs credentials, an SDK, or a relay.
- Send analytics as typed structured Log envelopes and failures as separate Error envelopes using the Python standard library.
- Preserve opt-outs and explicit custom destinations, prevent redirects and duplicate delivery, and bound HTTP delivery.
- Document the application's fixed metrics schema and detailed Logs analytics, and discard ingestion-added user data in the maintainer application.

## [0.7.1] - 2026-12-21

- Enable Better Stack telemetry by default when ingestion credentials are configured; no separate opt-in is needed.
- Preserve explicit opt-outs through `HELPER_TELEMETRY=0` or saved `"enabled": false` settings.
- Document the default and opt-out controls, with regression coverage for configuration precedence.

## [0.7.0] - 2026-12-21

### Added

- Optional Better Stack command analytics and error reporting, disabled by default, with private configuration and an environment kill switch.
- Safe command outcomes, release tags, duration, warning and diagnostic failure counts; optional native grouped Errors via the official Sentry SDK.
- `telemetry status` and `telemetry test`, separate credential handling, bounded delivery and privacy regression tests.
- Setup and operations documentation based on RoRadio and Whisper Pro ASR integration lessons.

## [0.6.6] - 2026-12-02

### Fixed

- OpenCL under Steam's runtime: the mapped vendor folder (`/tmp/opencl-vendors-<pid>-*`) is now removed when the process exits, and folders left by killed processes are cleaned up at the next start. Before, every benchmark launch left one behind until reboot.

## [0.6.5] - 2026-12-01

### Fixed

- PCMark 10 Video Editing: the output's video track now lasts as long as the clip (10.25 s, was 8.2 s against 10.3 s of audio). The H.264 parser numbered frames at the encoder type's 30 fps while PCMark's clips have a variable 25-30 fps; `helpermp4mux` now gives video its presentation times as decode times (Wine's encoder emits no B-frames).
- `compat/gst-mp4queue/build.sh` is executable.

## [0.6.4] - 2026-12-01

### Fixed

- v0.6.3 shipped without the queued MP4 muxer plugin (`compat/gst-mp4queue/libgsthelpermp4mux.so`, excluded by `.gitignore`), so Video Editing stayed video-only. A test now checks that every prebuilt binary the helper installs is in the repository.

## [0.6.3] - 2026-12-01

### Fixed

- PCMark 10 Video Editing: the output videos now have their audio track, when the helper's queued MP4 muxer is installed (`prefix pcmark10`; without it, video only as before). `compat/gst-mp4queue` adds `helpermp4mux` (mp4mux with a queue per input), so Wine's MPEG-4 sink no longer blocks with audio and video; `compat/mf` copies samples and passes them on one at a time, and treats near-duplicate video times as repeats (a cause of "Buffer has no PTS"); its timestamp bookkeeping no longer runs out of slots after four transcodes.

## [0.6.2] - 2026-12-01

### Fixed

- PCMark 10 Video Editing on Intel and AMD GPUs: `deps` installs the GPU's OpenCL driver (`intel-opencl-icd`, `mesa-opencl-icd`, `libnvidia-compute-<ver>`), and the helper's Wine OpenCL loads drivers given by host path, plus Intel's kernel compiler, inside Steam's container. `doctor` reports the OpenCL drivers.
- AAC encoder: no input accepted while draining; a failed media type change keeps the current type.

## [0.6.1] - 2026-12-01

### Added

- Free editions: without a paid 3DMark or PCMark 10, `install` sets up the free Steam demos (3DMark Demo 231350, PCMark 10 Demo 524410) with the same fixes; `DEMO="3dmark pcmark10"` forces them. Apps resolve to the edition that is installed or owned. 3DMark 11, no longer sold on Steam, points to UL's free download.

### Fixed

- `logs` collects every app's Proton log (`~/steam-<appid>.log`), demos included.

## [0.6.0] - 2026-11-30

### Added

- PCMark 10 Video Editing under Proton: the Media Foundation transcode API (`MFCreateTranscodeProfile`, `MFCreateTranscodeTopology`) and a media-session-ready MPEG-4 sink in the helper's `mf.dll` wrapper, Wine's GStreamer MP4 source for the PCMark prefix, and OpenCL for PCMark's ffmpeg (a native `OpenCL.dll` forwarding to the helper's Wine OpenCL build, which uses the host's OpenCL drivers, e.g. NVIDIA's). Wine has no AAC encoder: `compat/aacenc` adds one (FFmpeg's native encoder). Limitation: with video, the audio is encoded but not written into the output file (Wine's MP4 sink can't mux both streams).

## [0.5.1] - 2026-11-30

### Fixed

- PCMark 10 Writing: LibreOffice's Skia/Vulkan renderer stalls inside Steam's runtime container (cold start over Wine's 30 s COM limit, each edit about 70 s). The helper sets `SAL_DISABLESKIA=1`, so LibreOffice uses its classic renderer.

## [0.5.0] - 2026-11-30

### Added

- PCMark 10 Essentials (Video Conferencing, Web Browsing, App Start-up) passes: Media Foundation wrappers and H.264 encoder, Chromium sandbox policies and ANGLE Vulkan, Wine Mono `CloseMainWindow` and thread-name fixes, Firefox window-message fix, and LibreOffice COM clean-up when PCMark ends it.

### Fixed

- PCMark 10 Productivity: after PCMark killed LibreOffice, later starts failed with "Failed to create LibreOffice ServiceManager". Wine's COM service kept the killed server's registration; a patched `rpcss.exe` (PCMark 10 prefix only, `compat/wine/rpcss-dead-servers.patch`) drops registrations of processes that exited, as Windows does.

## [0.4.1] - 2026-11-30

### Fixed

- 3DMark could hang before its UI appeared (seen on Xfce): the launcher's Java splash made AWT message 3DMark.exe, which waits without pumping messages. `lib/chorospatch.py` now keeps the splash hidden.
- `launch-options` with `OSMESA=1` no longer drops the helper's launch wrapper; `UI_ARGS` adds extra CEF arguments.

## [0.4.0] - 2026-11-29

### Added

- SystemInfo reports the real memory modules (manufacturer, slots, type, speed) and, on NVIDIA, the GPU's real core count and board vendor: a patched Wine `wbemprox`, the machine's SMBIOS table (read once with `sudo`) and a 32-bit wine-nvml build, for SystemInfo's programs only. The launch wrapper restores them after Proton or prefix updates. Sources, patch and build script: `compat/wine*`, `scripts/build-thirdparty.sh`.

## [0.3.0] - 2026-11-29

### Changed

- The SystemInfo scan now works and `install` turns it on: 3DMark's "CPU does not support SSSE3" check is patched on CPUs that have it (`lib/chorospatch.py`, re-applied by the launch wrapper), SystemInfo's programs get Wine's DirectDraw and Proton's CUDA switched off (they deadlocked or hung the scan during runs), and on NVIDIA a `dxvk.conf` in `C:\windows` lets the scanner see the real GPU instead of "Generic VGA". Hardware monitoring stays off (it never stopped after a run). `systeminfo off` turns the scan off.
- README badges: CI, release, downloads, quality gate, license.

### Added

- `.deb` and `.rpm` packages on every GitHub release (`/usr/bin/3dmark-helper`), built by `scripts/build-packages.sh`.
- PCMark 10 under Proton: Video Conferencing and Web Browsing now pass. Small wrapper DLLs (`compat/`: mfplat, mf, userenv) fill the Wine gaps; they are installed only in PCMark's prefix. Also added: an H.264 GStreamer encoder from Debian 12, Chromium sandbox policies, and a prefix-local Wine Mono with `Process.CloseMainWindow` fixed. App Start-up (Firefox under AutoIt) still stops responding.
- With `systeminfo off`, the launch wrapper also writes scan-off settings into PCMark 10's empty settings file.

## [0.2.1] - 2026-11-29

### Fixed

- Launch wrapper never exited (its process pattern matched its own command line), so Steam showed the app as running forever. `APP_PROC` now matches only the Wine process (`^X:\…\bin\x64\App.exe`).
- Benchmarks hung on "Collecting System Info" after a fresh install: the app creates its settings with the scan on at first start. The wrapper now turns the scan off before every launch (`systeminfo on` sets `SI_SCAN=on` to keep it).
- `doctor` reported "no CD key" after 3DMark moved its key to `UL\3DMark` and blanked the `Futuremark` one.

### Added

- CD keys fully automatic on GNOME/KDE Wayland: OCR of the key text plus Escape (ydotool) to close Steam's dialog.
- Launch wrapper reads optional overrides from `<Steam>/3dmark-helper.env`.
- Checked PCMark 10 with GE-Proton 11-14: Video Conferencing still has no H.264 encoder, so PCMark 10 scores remain unavailable under Proton.
- Laptop results (RTX 3080 Laptop, GNOME Wayland): Steel Nomad 2551, Speed Way 2603, Time Spy 8688, Port Royal 6415, Fire Strike 16249, 3DMark 11 P16616.

## [0.2.0] - 2026-11-28

### Added

- `titlebar`: real minimise/maximise/close on KDE Plasma (KWin rule) and LXQt (Openbox on X11, labwc on Wayland); desktop detection; clipboard tries X11, Wayland and Klipper.
- PCMark 10 (524390) support; every owned app is installed and configured.
- UL SystemInfo works under Proton (3DMark 11 starts and detects CPU/GPU): WoW64 COM mirroring, RpcSs auto-start, win64 typelib, launch wrapper that ends the leftover session.
- `tests`: downloads every Linux-capable 3DMark test in one go (Steam `optionaldlc`).
- `systeminfo fix|on|off`; automatic CD keys (X11: OCR + click; Wayland: one click); `lib/winereg.py`, `lib/cdkey.py`.
- Detection of Steam's one-app-per-account prompt and of Remote Play starting instead of a local launch.

### Changed

- Proton Experimental is the default (Steel Nomad runs, Time Spy +10 %); Proton 10 fallback.
- protontricks no longer used; d3dcompiler_47 installed directly (sha256-checked).
- Prefixes are configured only after they ran on the final Proton; newer prefixes are moved aside, never deleted.
- 3DMark 11 key path fixed (`Futuremark\3DMark11`).

### Fixed

- Install Steam Linux Runtime 3.0 (sniper) with Proton 10; without it protontricks fails on fresh systems.
- `doctor` aborted when an app had no launch options yet.
- Proton 10 is installed before the apps, so they get mapped to it rather than to Experimental.
- No leading space in launch options.

## [0.1.1] - 2026-11-22

### Fixed

- `3dmark-helper.sh` was committed without the executable bit, so `./3dmark-helper.sh` failed after cloning.

### Added

- `headless` command (auto-run before Steam login): forces an HDMI/DP output on monitor-less VNC machines so Steam's window can appear.
- KDE Plasma (Kubuntu) and LXQt (Lubuntu) support: menu cache refresh, Klipper clipboard, per-desktop window shortcuts.
- Launch Steam with the desktop session environment when run over SSH/TTY (fixes Steam with no window).
- ARCHITECTURE.md (Mermaid diagrams), CONTRIBUTING.md, SECURITY.md, CHANGELOG.md.

## [0.1.0] - 2026-11-22

### Added

- `install`, `doctor`, `deps`, `install-steam`, `login`, `install-apps`, `setup`, `prefix`, `key`, `shortcuts`, `launch-options`, `logs`.
- Dialog-free app installs via stub manifests; Proton 10 pinned before download.
- Per-GPU launch options (NVIDIA hybrid/desktop, AMD, Intel).
- Automatic amd64/i386 multiarch version alignment.
- CD key via `steam://cdkeys` + clipboard; EULA detection.
- App-menu entries with icons extracted from the game executables.
