# Architecture

`linux-steam-3dmark-helper` is a single Bash entry point (`3dmark-helper.sh`) with two small, dependency-free Python helpers in `lib/`. It never ships or modifies 3DMark files: it prepares the system, drives the Steam client through its own mechanisms (`steam://` URLs, app manifests, config files), and configures the Proton prefix.

## Components

```mermaid
flowchart LR
    user([User]) --> cli[3dmark-helper.sh]
    cli --> apt[(apt / dpkg)]
    cli --> steam[Steam client<br/>deb · snap · flatpak]
    cli --> vdf[lib/vdfedit.py<br/>text VDF editor]
    cli --> icon[lib/exeicon.py<br/>PE icon extractor]
    cli --> pt[protontricks / wine reg]
    vdf --> cfg[(config/config.vdf<br/>userdata/*/localconfig.vdf)]
    steam --> lib[(steamapps/<br/>appmanifest_*.acf · common/)]
    cli -->|stub manifests| lib
    pt --> pfx[(compatdata/&lt;appid&gt;/pfx<br/>user.reg)]
    icon --> menu[(~/.local/share/applications<br/>hicolor icons)]
```

| Piece | Responsibility |
|---|---|
| `3dmark-helper.sh` | Command dispatch, detection (distro, desktop, GPU, Steam flavour), orchestration, user-facing output |
| `lib/vdfedit.py` | Parse/serialise Valve text-VDF; set `CompatToolMapping` and `LaunchOptions`; writes a one-time `.3dmark-helper.bak` |
| `lib/exeicon.py` | Walk a PE resource table, pull the largest icon → 256 px PNG for menu/taskbar |
| `lib/winereg.py` | Edit Wine `user.reg`/`system.reg` as text (REG_SZ, DWORD, default values, WoW64 COM mirroring) — no Wine/protontricks needed |
| `lib/cdkey.py` | Read a CD key from Steam's dialog on X11: OCR (tesseract) locates the key cell, a click copies it, the clipboard gives the exact text |
| `compat/wtsapi32/` | 32-bit wrapper loaded by UL SystemInfo's scanner: answers `GetSystemFirmwareTable('RSMB')` with the machine's real SMBIOS table (copied once with sudo) |
| `compat/wine/` | Patched 32-bit Wine `wbemprox` (LGPL; patch + source revision): `Win32_PhysicalMemory` from the SMBIOS memory devices |
| `compat/wine-nvml/` | 32-bit wine-nvml build (LGPL): NVML for Proton's NVAPI in SystemInfo (NVIDIA) |
| `scripts/build-thirdparty.sh` | Rebuilds `compat/wine*` from the pinned sources |
| `lib/chorospatch.py` | Patch 3DMark's launcher so missing CPU instruction sets (no CPUID driver under Wine) don't block Time Spy / Night Raid |
| `lib/appsettings.py` | Toggle SystemInfo scanning in 3DMark/PCMark `app-settings.json` |
| `lib/telemetry.py` | Default-on, opt-out allowlisted command completion logs and optional Sentry SDK transport to Better Stack Errors; bounded delivery, no raw output |
| `lib/launch-wrapper.sh` | Installed into the Steam folder; ends the prefix's Wine session after the game exe exits (SystemInfo scanner would keep it alive) |
| `tests/` | Bats tests for VDF editing, GPU launch-option logic, Proton selection |

## The `install` flow

```mermaid
sequenceDiagram
    autonumber
    actor U as User
    participant H as 3dmark-helper
    participant A as apt
    participant S as Steam
    participant P as Proton prefix

    H->>A: enable i386, 32-bit Vulkan, protontricks
    A-->>H: conflict? (amd64/i386 skew)
    H->>A: align whole source package, retry
    H->>S: install steam-installer (if missing)
    H->>S: start in desktop session env
    U->>S: log in (only manual step besides sudo)
    H->>S: shutdown
    H->>H: CompatToolMapping = proton_10 (before download!)
    H->>S: write stub appmanifest (StateFlags 1026)
    H->>S: start -silent → downloads with no dialogs
    S-->>H: StateFlags 4 + InstalledDepots
    H->>H: LaunchOptions per GPU
    H->>S: steam://rungameid → creates prefix
    S-->>U: EULA (if pending, helper waits)
    H->>P: d3dcompiler_43/47
    H->>S: steam://cdkeys/<id>
    U->>H: key via clipboard
    H->>P: KeyCode → HKCU\Software\UL\3DMark (+Futuremark)
    H->>H: .desktop + icon (StartupWMClass=steam_app_<id>)
    H->>U: doctor report
```

## CD keys

```mermaid
flowchart TD
    k{key in prefix?} -->|yes| done([verify + done])
    k -->|no| d["steam://cdkeys/&lt;id&gt; → xwd capture of Steam's window → tesseract finds key cell"]
    d --> c["click the cell (X event to the window) → clipboard"]
    c -->|X11: copied| w["winereg.py writes KeyCode (value via env, never in ps)"]
    c -->|Wayland: Steam ignores synthetic clicks| o["OCR the key text (crop, ×3, A-Z0-9 whitelist, format check) → Escape via ydotool closes the dialog"]
    o --> w
    o -->|OCR fails| one["user clicks the key once → clipboard"] --> w
    w --> done
```

Key locations come from Steam's appinfo `legacykeyregistrylocation`: `Futuremark\3DMark` (+`UL\3DMark`), `Futuremark\3DMark11`; PCMark 10 has none (Steam ownership).

## UL SystemInfo fix

```mermaid
sequenceDiagram
    participant A as 3DMark 11 (64-bit)
    participant C as COM (Wine ole32)
    participant S as services.exe
    participant F as FMSISvc (32-bit service)
    participant R as RpcSs
    Note over S,R: fix 2 — RpcSs Start=2, running before any app
    A->>C: CoCreateInstance(FuturemarkSystemInfo v2)
    Note over C: fix 1 — class mirrored from Wow6432Node to 64-bit view
    C->>S: start LocalService FMSISvc
    S->>F: start
    F->>R: COM init (RpcSs already up → no nested start)
    A->>F: calls marshaled via typelib (fix 3 — win64 entry)
    F-->>A: CPU / GPU / memory info
    Note over A,F: on exit the launch wrapper ends the session (fix 4)
```

## PCMark 10 under Proton

PCMark 10's workloads exercise parts of Windows that games don't. Each gap below was found by
running the benchmark under Proton Experimental (11) and reading the Wine trace; each fix is
the smallest one that makes the Windows behaviour hold, and lives only in PCMark 10's prefix.

```mermaid
flowchart LR
    src[YUV source<br/>PCMark] --> tee1{{tee}}
    tee1 --> fd[FaceDetect MFT]
    tee1 --> draw[FaceDraw MFT] --> tee2{{tee}}
    tee2 --> enc[H.264 encoder<br/>Wine mfh264enc] --> sink[PCMark sink]
    tee2 --> evr[video renderer]
    enc -.-> gst[GStreamer openh264enc<br/>Debian 12 build for GStreamer 1.22]
```

| Symptom | Wine gap | Fix |
|---|---|---|
| Video Conferencing: encoder setup hangs 90 s | `mfplat!MFCreateVideoMediaTypeFromBitMapInfoHeaderEx` is a stub that aborts the thread | implemented in `compat/mfplat` |
| no H.264 encoder | Proton ships no GStreamer H.264 encoder | `openh264enc` for GStreamer 1.22 from Debian 12 (SHA-256 pinned), `DT_NEEDED` → `$ORIGIN` copy of libopenh264 |
| `MF_E_TOPO_CODEC_NOT_FOUND` | topology loader reads a tee's type from its preferred type only | `compat/mf`: set it from the upstream node |
| tee output 2 never connects | tee type handler sets the *input* type at the *output* index | `compat/mf`: `SetInputPrefType` on a tee always targets input 0 |
| 0 frames through the pipeline | media session has no tee node support | `compat/mf`: resolved tees become a 1-in/N-out transform (`tee.c`) |
| session never starts | session subscribes to streams on `MENewStream` only; PCMark's source sends `MEUpdatedStream` | `compat/mfplat`: first announcement of a stream becomes `MENewStream` |
| encoder outputs nothing | loader sets input then output type; the encoder drops its input type on `SetOutputType` | `compat/mf`: re-apply the upstream type after loading |
| "Failed to get average frame rate" | `IQualProp` statistics are stubs | `compat/mf`: frame rate from frames drawn, others 0 |
| Web Browsing: Chromium exits `0xC06D007F` | no `userenv!DeriveAppContainerSidFromAppContainerName` (no AppContainers) | `compat/userenv`: report "not supported" |
| Chromium's network service crashes | its sandbox needs an AppContainer | Chromium policies in the prefix: `NetworkServiceSandboxEnabled`, `AudioSandboxEnabled`, `RendererAppContainerEnabled` = 0 |
| Web Browsing: a batch times out on a white Chromium window | ANGLE on Direct3D 11 (through DXVK) often never presents a frame, so `requestAnimationFrame` never fires | `compat/version` (loaded by chrome.exe) adds `--use-angle=vulkan` to PCMark's Chromium; Wine caches the command line, so `GetCommandLineW` is redirected |
| App Start-up: AutoIt hangs moving Firefox's window | `GetProcessMitigationPolicy` is a stub returning success without writing; Firefox reads garbage, decides win32k is locked down and stops pumping window messages | `compat/cryptbase` (loaded with Firefox's mozglue) makes it report "no mitigations" |
| "process exitcode -2" after every batch | Wine Mono's `Process.CloseMainWindow()` is a stub: `TerminateProcess(handle, -2)` | prefix-local Wine Mono (symlink mirror, `lib/monopatch.py`) whose `System.dll` exits with 0 there |
| Productivity: "Failed to create LibreOffice ServiceManager" after PCMark killed LibreOffice | Wine's `rpcss` keeps a dead server's COM class registration | patched `rpcss.exe` (`compat/wine/rpcss-dead-servers.patch`) drops registrations of exited processes; used only with the Proton build it was made from |
| Writing: LibreOffice cold start > 30 s (Wine's COM limit), each edit ~70 s | inside Steam's runtime container, LibreOffice's Skia renderer over Vulkan stalls (outside it, the same script runs 5–10× faster than the limits) | `SAL_DISABLESKIA=1` in the helper's environment file: LibreOffice uses its classic renderer |
| Video Editing: workload hangs at the first transcode | `MFCreateTranscodeProfile` / `MFCreateTranscodeTopology` are unimplemented (the thread aborts) | `compat/mf/transcode.c` implements both: source → encoder MFT → MPEG-4 file sink, as Windows documents |
| Wine's MPEG-4 sink unusable from a media session | `IsMediaTypeSupported`, `SetCurrentMediaType`, clock, `GetCharacteristics`, markers, `Flush` are stubs; it never requests samples | `compat/mf` hooks the sink: rateless/fixed streams, follows the presentation clock, requests a sample on start and after each one, answers end-of-segment markers |
| output file incomplete or locked when the app opens it | Wine finalizes archive sinks only on `Close` (Windows: when the presentation ends); `IMFByteStream::Close` is a stub | finalize when every stream reached the end, before the end markers; write through a sharing `IStream` closed after finalize; a file still held by an earlier reader is moved aside |
| encoder loses its input type; rejects 1920×1088 frames; muxer gets frames without PTS | Wine's H.264 encoder clears the input type on every `SetOutputType`; decoder output is padded to 16 lines after a format change and repeats a time stamp | re-setting an unchanged output type is a no-op; padded frames are accepted as the encoder's frame size; sample times are kept strictly increasing |
| H.264 from the MP4 source decodes only ~17 frames | Proton's FFmpeg-based demuxer lacks the H.264 bitstream filter | PCMark prefix uses Wine's GStreamer MP4 source (`HKCU\Software\Wine\MediaFoundation\DisableGstByteStreamHandler` = 0) |
| ffmpeg: STATUS_DLL_NOT_FOUND for `OpenCL.dll` | Proton builds Wine's OpenCL without an OpenCL library and disables it (`opencl=n,d`) | native `OpenCL.dll` forwarder (`compat/opencl`) to the helper's Wine OpenCL built against `libOpenCL.so.1` (`compat/wine-opencl`), with the host's vendor files; NVIDIA's OpenCL runs in Steam's container |
| no AAC encoder in Wine: Video Editing's output would have no audio track | — | `compat/aacenc`: AAC encoder MFT (PCM 16-bit in, raw AAC-LC out, Windows encoder's types and `MF_MT_USER_DATA`) on FFmpeg's native encoder, linked statically; `compat/mf` registers it in-process (`MFTRegisterLocal`) when `MFTEnumEx` finds none. Without the DLL, AAC types are still listed and audio is left out (logged) |
| audio + video into Wine's MPEG-4 sink blocks for good | the sink pushes all streams into mp4mux from one thread, holding its lock; mp4mux's inputs hold one buffer each and it takes buffers only while every input holds one | `compat/gst-mp4queue`: `helpermp4mux` (mp4mux behind a queue per input, ranked above mp4mux) on the PCMark launch's `GST_PLUGIN_PATH_1_0`; `compat/mf` copies each sample (the H.264 encoder reuses one sample object) and hands them to the sink one at a time (its work queue is multithreaded), choosing the earlier of the samples held at that moment. Without the plugin, audio is encoded and discarded as before. The plugin also sets video decode times to presentation times (the parser numbers frames at the type's rate, short for variable frame rate clips) |
| MPEG-4 sink: "Need codec_data for raw AAC" | winegstreamer strips the 12-byte `HEAACWAVEINFO` tail of `MF_MT_USER_DATA` twice | the sink's AAC type repeats that tail |
| benchmark stuck on "Collecting System Info" | SystemInfo scan under Proton | launch wrapper writes scan-off settings (PCMark's file is empty) |

The wrappers are tiny MinGW DLLs (`compat/build.sh`; built and committed, rebuilt by CI). Each
forwards every other export to Proton's own DLL, copied next to it as `<name>_wine.dll`, and is
enabled with a `native,builtin` override in PCMark 10's prefix. Before installing, the helper
checks that the wrapper exports everything the installed Proton's DLL does; the launch wrapper
refreshes the `*_wine.dll` copies when Proton updates.

## Desktop handling

All integration is XDG/X11-generic: `.desktop` + hicolor icon (`StartupWMClass=steam_app_<id>`), cache refresh (`update-desktop-database`, `gtk-update-icon-cache`, `kbuildsycoca6/5`, `xdg-desktop-menu`), window capture with `xwd` on Steam's own window (works under XWayland too). Only input differs. X11 sessions (XFCE, LXQt, KDE on X11) accept synthetic clicks everywhere. On Wayland (GNOME, KDE) global synthetic input is blocked, but an X event sent to a specific XWayland window still reaches Wine apps (3DMark/PCMark UIs), while Steam's Chromium UI ignores it; there the CD key is read by OCR and the dialog closed with a real Escape key press (ydotool). Unattended benchmark runs also need the display kept awake (`gnome-session-inhibit --inhibit idle`), otherwise DXGI reports the window occluded.

## Key decisions

| Decision | Why |
|---|---|
| **Proton Experimental by default, Proton 10 fallback** | Measured Nov 2026: Experimental 11.0-20261123b runs Steel Nomad (crashes on 10) and Time Spy +10 %; the May 2026 DX12 refusal is fixed there. |
| **No protontricks** | protontricks 1.13 can't drive Proton 11's Wine; registry edits are done as text, DLLs copied with sha256 checks. |
| **Edit the prefix only after it ran on the final Proton** | The first launch under a new Proton upgrades the prefix and drops earlier registry edits (lost keys + d3dcompiler on the NUC). |
| **SystemInfo scan on, with two fixes** | The CPUID SDK can't load its kernel driver under Wine, so the scan reports no instruction sets and 3DMark would block Time Spy ("no SSSE3"): the launcher check is patched, only on CPUs that have SSSE3/SSE4.2. The scanner is started by a service with the Windows system environment only, so Proton's DLL overrides and `DXVK_ENABLE_NVAPI` never reach it: Wine's DirectDraw (via wined3d) deadlocked it during runs and CUDA hung it, so both are off for SystemInfo's executables (`AppDefaults\<exe>\DllOverrides`); on NVIDIA a `dxvk.conf` in `C:\windows` (its working directory) unhides the GPU and NVAPI is allowed for the scanner only. A system-wide `DXVK_ENABLE_NVAPI` coincided with benchmark stalls, so it is not used. Hardware monitoring (its process never stops after a run) stays off. |
| **Preselect test DLC via `UserConfig/optionaldlc`** | 3DMark normally installs tests one by one from its UI; Steam honours this list on next start. |
| **Map Proton before download** | Without a compat mapping Steam picks Linux depots for a Windows-only app and "installs" 0 depots. |
| **Stub manifests instead of `steam://install`** | No dialogs → no user input. Steam treats `StateFlags 1026` as "update required + started". |
| **"Installed" = StateFlags 4 *and* InstalledDepots** | Catches the empty-install case above. |
| **Edit VDF only with Steam closed** | Steam rewrites config on exit; edits made while running are lost. |
| **Align multiarch by source package** | An orphaned amd64 build (e.g. from a removed PPA) blocks every `:i386` package; downgrading one binary drags its siblings. |
| **Start Steam with the desktop session env** | From SSH/TTY Steam lacks D-Bus/XDG vars and its UI never shows a window. |
| **No title-bar hacks** | 3DMark is a borderless window by design; forcing decorations breaks rendering. Documented shortcuts instead. |
| **Pure-Python core helpers, no required pip deps** | Works on a fresh install (Pillow only for icons; optional). Better Stack Logs use the standard library; native Errors optionally use the official Sentry SDK in a private environment. |

## Steam flavours

```mermaid
flowchart TD
    d{detect_steam} -->|~/.local/share/Steam or ~/.steam/debian-installation| deb[deb: steam]
    d -->|~/snap/steam/common/.local/share/Steam| snap[snap: snap run steam]
    d -->|~/.var/app/com.valvesoftware.Steam| fp[flatpak: flatpak run ...]
    d -->|none| inst[install steam-installer]
```

## GPU → launch options

```mermaid
flowchart TD
    g{GPU vendors} -->|NVIDIA + iGPU| h["PRIME offload vars + NVAPI + VKD3D_CONFIG=dxr,dxr11"]
    g -->|NVIDIA only| n["NVAPI + VKD3D_CONFIG=dxr,dxr11"]
    g -->|AMD + Intel| a["DRI_PRIME=1 + VKD3D_CONFIG"]
    g -->|AMD or Intel| i["VKD3D_CONFIG=dxr,dxr11"]
```

## Desktop integration

Works on GNOME, XFCE, KDE Plasma and LXQt (X11 and Wayland): XDG `.desktop` + hicolor icon, cache refresh (`update-desktop-database`, `gtk-update-icon-cache`, `kbuildsycoca6/5`, `xdg-desktop-menu`), clipboard via `wl-paste` / `xclip` / `xsel` / Klipper.

## Files touched on the user's system

| Path | Change | Backup |
|---|---|---|
| `Steam/config/config.vdf` | `CompatToolMapping/<appid>` | `config.vdf.3dmark-helper.bak` |
| `Steam/userdata/*/config/localconfig.vdf` | `LaunchOptions` | `.3dmark-helper.bak` |
| `Steam/steamapps/appmanifest_<id>.acf` | stub (only if app missing) | — |
| `compatdata/<id>/pfx/user.reg` | `KeyCode`, `DllOverrides` | `user.reg.3dmark-helper.bak` |
| `compatdata/<id>/pfx/system.reg` | RpcSs auto-start, SystemInfo COM 64-bit view, typelib win64 | `system.reg.3dmark-helper.bak` |
| `compatdata/<id>/pfx/drive_c/windows/{system32,syswow64}/d3dcompiler_47.dll` | native DLL | — |
| `compatdata/<id>/pfx/drive_c/users/steamuser/AppData/Local/UL/*/app-settings.json` | SystemInfo scan on/off | — |
| `compatdata/<id>.bak-<date>` | prefix made by a newer Proton, moved aside (never deleted) | itself |
| `Steam/3dmark-helper-launch.sh` | launch wrapper | — |
| `Steam/steamapps/appmanifest_223850.acf` | `UserConfig/optionaldlc` (test DLC) | `.3dmark-helper.bak` |
| `~/.local/share/applications/3dmark-helper-<id>.desktop` | new | — |
| `~/.local/share/icons/hicolor/256x256/apps/steam_icon_<id>.png` | new | — |
