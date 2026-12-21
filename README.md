# linux-steam-3dmark-helper

[![CI](https://github.com/ventura8/linux-steam-3dmark-helper/actions/workflows/ci.yml/badge.svg)](https://github.com/ventura8/linux-steam-3dmark-helper/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/ventura8/linux-steam-3dmark-helper)](https://github.com/ventura8/linux-steam-3dmark-helper/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/ventura8/linux-steam-3dmark-helper/total)](https://github.com/ventura8/linux-steam-3dmark-helper/releases)
[![Quality Gate](https://sonarcloud.io/api/project_badges/measure?project=ventura8_linux-steam-3dmark-helper&metric=alert_status)](https://sonarcloud.io/summary/new_code?id=ventura8_linux-steam-3dmark-helper)
[![License: MIT](https://img.shields.io/github/license/ventura8/linux-steam-3dmark-helper)](LICENSE)
[![Last commit](https://img.shields.io/github/last-commit/ventura8/linux-steam-3dmark-helper)](https://github.com/ventura8/linux-steam-3dmark-helper/commits/main)
![Platforms](https://img.shields.io/badge/Ubuntu%20%7C%20Xubuntu%20%7C%20Kubuntu%20%7C%20Lubuntu-26.10-E95420?logo=ubuntu&logoColor=white)
![Packages](https://img.shields.io/badge/packages-.deb%20%7C%20.rpm%20%7C%20.tar.gz-blue)

One script that takes a fresh Ubuntu / Xubuntu / Kubuntu / Lubuntu (26.10; GNOME, XFCE, KDE Plasma, LXQt) machine to a working **Steam 3DMark** (app 223850) and **3DMark 11** (app 205270) under Proton — on Intel, AMD and NVIDIA (including hybrid laptops).

> ## 🙏 Tribute to 3DMark and UL
>
> **3DMark** is the world's most popular GPU benchmark, created by **Futuremark** (Finland, founded 1997) and developed today by **[UL Solutions — UL Benchmarks](https://benchmarks.ul.com/)**. For more than 25 years — from 3DMark99 through 3DMark 11, Fire Strike, Time Spy, Port Royal, Speed Way and Steel Nomad — their work has been the common yardstick that gamers, overclockers, reviewers and hardware makers use to compare graphics performance. This project exists because we love their software and want to run it on Linux too; UL has said a native Linux version is planned, and we look forward to it.
>
> **This helper does not include, crack or redistribute any 3DMark files.** You need your own legitimate copy:
>
> - 🛒 **Buy 3DMark on Steam:** <https://store.steampowered.com/app/223850/3DMark/>
> - 🛒 **Buy 3DMark 11 on Steam:** <https://store.steampowered.com/app/205270/3DMark_11/>
> - 🛒 **Buy directly from UL:** <https://benchmarks.ul.com/3dmark>
>
> ### 🙏 Tribute to Valve and Steam
>
> None of this would be possible without **[Valve](https://www.valvesoftware.com/)** and **[Steam](https://store.steampowered.com/)**. Through **[Proton](https://github.com/ValveSoftware/Proton)** — built on Wine, DXVK and vkd3d-proton, with years of work by Valve, CodeWeavers and open-source contributors such as Hans-Kristian Arntzen and Philip Rebohle — plus the Steam Linux Runtime and the Steam Deck, Valve turned Linux into a real gaming platform. Thank you.
>
> 3DMark, Time Spy, Fire Strike, Port Royal, Night Raid, Speed Way, Steel Nomad and related names are trademarks of UL Solutions Inc. Steam, Proton and Steam Deck are trademarks of Valve Corporation. This is an unofficial community project, not affiliated with or endorsed by UL Solutions or Valve.

Install the package from the [latest release](https://github.com/ventura8/linux-steam-3dmark-helper/releases/latest) (`.deb` for Ubuntu/Debian, `.rpm` for Fedora/openSUSE), then run it. The automatic `deps` and Steam-install steps use apt; on RPM distros they are skipped, so install Steam and 32-bit Vulkan yourself first.

```bash
sudo apt install ./linux-steam-3dmark-helper_*_all.deb      # Fedora: sudo dnf install ./linux-steam-3dmark-helper-*.noarch.rpm
                                                            # openSUSE: sudo zypper install ./linux-steam-3dmark-helper-*.noarch.rpm
3dmark-helper                 # = install: deps → Steam → login → apps → tests → configure
```

Or run it from a clone:

```bash
git clone https://github.com/ventura8/linux-steam-3dmark-helper
cd linux-steam-3dmark-helper
./3dmark-helper.sh
```

Supported apps: **3DMark** (223850), **3DMark 11** (205270), **PCMark 10** (524390) — whatever your Steam account owns.

**No paid copy?** `install` then uses the free Steam demos instead: **3DMark Demo** (231350: Steel Nomad, Time Spy, Night Raid, Fire Strike and more, advanced tests locked) and the **PCMark 10 Demo** (524410: the main PCMark 10 benchmark). The helper gets the free license with `steam://install`, so nothing needs buying or clicking, and applies the same fixes to them. No CD key is involved. `DEMO="3dmark pcmark10"` picks the demos even on an account that owns the full apps. 3DMark 11 is no longer sold on Steam; UL gives it away with a public key at <https://benchmarks.ul.com/3dmark11> (outside Steam, not set up by the helper).

What `install` does, with no questions asked:

1. Installs dependencies (sudo): 32-bit Vulkan (`mesa-vulkan-drivers:i386`, `libnvidia-gl-<ver>:i386` on NVIDIA), OCR/X tools for automatic CD keys, and fixes amd64/i386 version skew in apt.
2. Installs Steam if missing, opens it, waits for your login (on a monitor-less VNC box it first forces a display output on).
3. Installs Steam Linux Runtime 3.0, **Proton Experimental**, Proton 10 and every owned app — no Steam dialogs.
4. Downloads **every 3DMark test that works on Linux** in one go (Fire Strike, Time Spy, Port Royal, Steel Nomad, …).
5. Pins Proton, writes per-GPU launch options and a small launch wrapper.
6. Builds each prefix under that Proton, installs native `d3dcompiler_47` (no protontricks needed).
7. Fetches and registers your **CD keys** (Steam on Linux never does → demo mode).
8. Makes **UL SystemInfo** work under Proton (needed by 3DMark 11) — see below.
9. Adds menu entries with the real icons; prints a `doctor` report.

## Commands

| Command | Purpose |
|---|---|
| `doctor` | pass/fail report: Proton, prefix version, d3dcompiler, CD keys, EULAs, tests |
| `deps`, `install-steam`, `login`, `install-apps`, `headless` | individual install steps |
| `tests` | download all Linux-capable 3DMark tests (`STORAGE=1` adds the 30 GB storage test) |
| `setup <app>` | pin Proton + launch options (closes Steam) |
| `prefix <app>` | create/upgrade prefix, native d3dcompiler_47 |
| `key <app> [KEY]` | fetch the CD key from Steam automatically and register it |
| `systeminfo fix\|on\|off` | SystemInfo service fix (always) + scan on/off |
| `shortcuts` | app-menu entries + icons |
| `titlebar` | real title bars: KDE (KWin rule), LXQt (Openbox / labwc rule); XFCE already has them |
| `launch-options <app>`, `logs` | inspect / bug-report bundle |

Apps: `3dmark`, `3dmark11`, `pcmark10`. Env: `PROTON_TOOL=proton_10`, `OSMESA=1`, `STORAGE=1`, `NO_WRAPPER=1`, `--ask` (confirm each step).

### Launch options written

| GPU | Options (plus `APP_PROC=… <Steam>/3dmark-helper-launch.sh %command%`) |
|---|---|
| NVIDIA + iGPU (laptop) | `PROTON_ENABLE_NVAPI=1 DXVK_ENABLE_NVAPI=1 __NV_PRIME_RENDER_OFFLOAD=1 __GLX_VENDOR_LIBRARY_NAME=nvidia __VK_LAYER_NV_optimus=NVIDIA_only VKD3D_CONFIG=dxr,dxr11` |
| NVIDIA desktop | `PROTON_ENABLE_NVAPI=1 DXVK_ENABLE_NVAPI=1 VKD3D_CONFIG=dxr,dxr11` |
| AMD / Intel | `VKD3D_CONFIG=dxr,dxr11` (`DRI_PRIME=1` on AMD+Intel hybrids) |

AMD tip: if Time Spy hangs or shows artifacts on older Mesa, add `RADV_DEBUG=syncshaders` (costs ~20 %).

## Results (measured by this project, Nov 2026)

NUC — Xubuntu 26.10 (XFCE, X11), Intel Core Ultra 7 255H / **Intel Arc 140T**, Mesa 26.2:

| Test | API | Proton 10 | Proton Experimental (11) |
|---|---|---|---|
| 3DMark CPU Profile | — | ✅ 5858 (max threads) | |
| 3DMark Fire Strike | DX11 | ✅ 5664 | |
| 3DMark Time Spy | DX12 | ✅ 1933 | ✅ **2138** |
| 3DMark Night Raid | DX12 | ✅ 12459 | |
| 3DMark Port Royal | DXR | ✅ 787 | |
| 3DMark Steel Nomad | DX12 | ❌ crash at start (vkd3d-proton 3.0) | ✅ **541** |
| 3DMark 11 Performance | DX11 | | ✅ **P7820** (SystemInfo detects CPU/GPU) |
| PCMark 10 | mixed | | ✅ full run completes (laptop: **4045**) |

Laptop — Ubuntu 26.10 (GNOME, Wayland), Intel Core i9-11900H / **RTX 3080 Laptop GPU** (NVIDIA 615, PRIME offload), Snap Steam, Proton Experimental:

| Test | API | Score |
|---|---|---|
| 3DMark Steel Nomad | DX12 | ✅ **2551** |
| 3DMark Speed Way | DX12 Ultimate (RT) | ✅ **2603** |
| 3DMark Time Spy | DX12 | ✅ **8688** |
| 3DMark Time Spy Extreme | DX12 (4K) | ✅ **4785** |
| 3DMark Port Royal | DXR | ✅ **6415** |
| 3DMark Fire Strike | DX11 | ✅ **16249** |
| 3DMark 11 Performance | DX11 | ✅ **P16616** (SystemInfo detects CPU/GPU) |

Speed Way, widely reported as broken under Proton, runs on NVIDIA with the current Experimental build.

Why Experimental is the default: in the current build (`experimental-11.0-20261123b`) the May 2026 "You need a DirectX 12 compatible GPU" regression ([Proton#4034](https://github.com/ValveSoftware/Proton/issues/4034)) is gone, Time Spy scores ~10 % higher and Steel Nomad runs. `PROTON_TOOL=proton_10` switches back.

**PCMark 10**: `install` (or `prefix pcmark10`) applies PCMark-only fixes, see [ARCHITECTURE.md](ARCHITECTURE.md#pcmark-10-under-proton). Among them:

- Media Foundation fixes, an H.264 encoder and Chromium sandbox policies;
- Wine Mono fixes;
- a patched COM service so LibreOffice can be restarted;
- LibreOffice without Skia;
- the Media Foundation transcode API with an MP4 writer and an AAC encoder;
- OpenCL for PCMark's ffmpeg, which runs on NVIDIA's driver inside Steam's container.

Status on the laptop (RTX 3080 Laptop, Proton Experimental), 2026-11-30:

| Workload group | Status |
|---|---|
| Essentials (Video Conferencing, Web Browsing, App Start-up) | ✅ 6335 |
| Productivity (Writing, Spreadsheets) | ✅ 6504 |
| Digital Content Creation (Photo, Video, Rendering) | ✅ 4359 |
| **PCMark 10 score** | ✅ **4045** (not validated online) |

Without a usable OpenCL driver in Steam's container (for example Intel without `intel-opencl-icd`), PCMark's ffmpeg uses its CPU paths.

Report yours: `./3dmark-helper.sh logs` and open an issue.

## UL SystemInfo under Proton (solved)

UL's hardware detector never worked under Wine/Proton — 3DMark 11 refuses to start ("SystemInfo initialization failed"), 3DMark shows "System information not available". Root causes found here:

1. SystemInfo's COM classes are registered only in the 32-bit registry view (`Wow6432Node`); 64-bit apps get "class not registered".
2. Its service (FMSISvc) starts Wine's RPC service from inside its own start-up; Wine's service manager can't do that nested start, so FMSISvc dies.
3. The type library used to marshal calls between the 32-bit service and 64-bit apps has only a `win32` entry.
4. Its scanner keeps running after the app exits, so Steam keeps showing the app as running.

The helper mirrors the classes to the 64-bit view, sets RpcSs to auto-start, adds the `win64` typelib entry, and its launch wrapper ends the leftover session. Result: 3DMark 11 runs and uploads results; 3DMark shows the GPU and CPU.

The scan itself (hardware details in every result) needed two more fixes:

1. The CPUID SDK inside SystemInfo needs a kernel driver (`cpuz165.sys`) that Wine can't run, so the scan lists no CPU instruction sets, and 3DMark blocked Time Spy and Night Raid with "Your CPU does not support SSSE3". On a CPU that does have SSSE3/SSE4.2 (checked in `/proc/cpuinfo`), the helper turns that one check in 3DMark's launcher (`choros.jar`) into a pass; the launch wrapper re-applies it after Steam updates.
2. SystemInfo's scanner is started by its service with only the Windows system environment, so Proton's settings never reach it. It then used Wine's own DirectDraw, which deadlocks while a game runs (the scan before a benchmark never finished), Proton's CUDA library hung it, and DXVK hid the NVIDIA GPU from it. The helper switches DirectDraw and CUDA off for SystemInfo's programs and, on NVIDIA, puts a `dxvk.conf` (`dxgi.hideNvidiaGpu = False`) in `C:\windows`, the folder the scanner runs from, with NVAPI allowed for the scanner only. Results now carry the full system info (CPU, GPU name and IDs via GPU-Z, NVAPI and DXGI); UL still lists the GPU as "Generic VGA" (its server decides; Wine reports driver 35.0.99.9999).

3. Hardware details: Wine's WMI reports one fixed memory bank ("Wine") and its SMBIOS table has no memory devices, and Proton has no NVML for 32-bit programs. The helper adds, for SystemInfo's programs only, a patched Wine `wbemprox` that lists the real memory modules, the machine's real SMBIOS table (read once with `sudo`), and on NVIDIA a 32-bit build of [wine-nvml](https://github.com/Saancreed/wine-nvml). Results then show the memory modules (manufacturer, slot, type, speed) and the GPU's real core count and board vendor. The two Wine pieces are LGPL; their sources, patch and build script are in `compat/wine*` and `scripts/build-thirdparty.sh`.

Hardware monitoring stays off: under Proton its process never stops after a run, so the run never finished.

So `install` now turns the scan **on**: Time Spy runs with the scan included (laptop, RTX 3080 Laptop, 2026-11-29: 8,646; unattended: 8,339) and the result shows the full system info. `systeminfo off` switches it off again.

## Desktop support (GNOME, XFCE, KDE Plasma, LXQt)

| | GNOME (Ubuntu) | XFCE (Xubuntu) | KDE Plasma (Kubuntu) | LXQt (Lubuntu) |
|---|---|---|---|---|
| Session | Wayland | X11 | Wayland (default) or X11 | X11 |
| CD key | automatic (OCR; Escape via ydotool closes the dialog) | automatic (OCR + click) | automatic | automatic |
| Menu entry + taskbar icon | ✅ `StartupWMClass=steam_app_<id>` | ✅ | ✅ (+ `kbuildsycoca6` refresh) | ✅ |
| Clipboard | wl-paste | xclip/xsel | wl-paste / Klipper | xclip/xsel |
| 3DMark title bar | none (Mutter can't override) | ✅ drawn by xfwm4 | ✅ KWin rule written by `titlebar` | ✅ Openbox (X11) / labwc (Wayland) rule written by `titlebar` |
| Status | ✅ laptop | ✅ NUC | needs testers | needs testers |

Everything the helper does is desktop-neutral (XDG `.desktop`, hicolor icons, X11/XWayland window capture); the differences above are only in how the CD-key dialog is clicked and how windows are managed.

## What still needs you

Your **sudo password**, your **Steam login** and accepting each app's **EULA** in Steam. CD keys are read automatically on X11 and Wayland; only if OCR fails does the helper ask for one click on the key.

## Troubleshooting

- **No title-bar buttons (GNOME)** → 3DMark draws its own borderless window. Use the keyboard or the taskbar entry:

  | Desktop | Minimise | Maximise | Close | Move |
  |---|---|---|---|---|
  | GNOME (Ubuntu) | Super+H | Super+↑ | Alt+F4 | Super+drag |
  | XFCE (Xubuntu) | title bar / taskbar | Alt+F10 | Alt+F4 | Alt+drag |
  | KDE Plasma (Kubuntu) | Meta+PgDn | Meta+PgUp | Alt+F4 | Meta+drag |
  | LXQt (Lubuntu, Openbox) | Alt+Space menu | Alt+Space → Maximize | Alt+F4 | Alt+drag |
- **"Your CPU does not support SSSE3" on Time Spy / Night Raid** → the launcher patch is missing (new 3DMark version?): `./3dmark-helper.sh systeminfo on` re-applies it; `systeminfo off` avoids the check.
- **Log shows `xml parsing error: Content is not allowed in prolog` / `addAchievement` errors after a run** → harmless: the result was uploaded, but UL doesn't validate Proton results, so 3DMark gets no validation back. On 3dmark.com (signed in) such results are hidden with "Time measurement data not available", "Graphics card is not recognized" (SystemInfo reports the real GPU and its IDs, but UL lists it as "Generic VGA") and "Graphics driver is not approved" (Wine reports driver 35.0.99.9999). Scores are still saved locally and in your account; the helper does not fake hardware or driver data to get them validated.
- **3DMark 11: "SystemInfo initialization failed"** → `./3dmark-helper.sh systeminfo fix`.
- **App still "running" in Steam after closing / next launch says another session is running** → old launch options without the wrapper: `./3dmark-helper.sh setup <app>`. Steam allows one running app per account across all your PCs.
- **Benchmark stuck on "Collecting System Info" / "timed out after 90 seconds" in the log** → re-run `./3dmark-helper.sh systeminfo on` (keeps CUDA away from the scanner), or `systeminfo off`.
- **Long tests fail with `IDXGISwapChain::Present failed [0X87A0001]` or hang (GPU 0 %)** → the screen went idle/blank mid-run and the window counts as occluded. Stay at the machine, or for unattended runs on GNOME: `gnome-session-inhibit --inhibit idle sleep 3h &`.
- **Steel Nomad "No result produced"** → you are on Proton 10: `./3dmark-helper.sh setup 3dmark` (Experimental).
- **Steam starts but no window (headless / VNC)** → `./3dmark-helper.sh headless`; permanent: HDMI dummy plug or kernel arg `video=HDMI-A-1:1920x1080@60e`.
- **Demo mode** → `./3dmark-helper.sh key 3dmark`.
- **CPU Profile / Time Spy "D3DCompile2 … not yet implemented"** → native d3dcompiler missing: `./3dmark-helper.sh prefix 3dmark`.
- **Launcher never opens, no log** → 32-bit Vulkan missing: `./3dmark-helper.sh deps`.
- **Apt "… :i386 Breaks …"** → handled by `deps` (aligns amd64/i386 versions).
- **Blank white launcher** → `OSMESA=1 ./3dmark-helper.sh setup 3dmark`.
- Logs: `PROTON_LOG=1` in launch options → `~/steam-<appid>.log`; `./3dmark-helper.sh logs` bundles everything.

## Competition / prior art

| Project | What it does | Gap |
|---|---|---|
| [daniellog/3dmark_proton_registration](https://github.com/daniellog/3dmark_proton_registration) (closest, Nov 2026) | installs 223850, CD key via `steam://cdkeys` + clipboard, patches launcher jar to skip a bogus SSSE3 gate on Time Spy/Night Raid | 3DMark only (no 3DMark 11), no deps/32-bit Vulkan, no Steam install/login, no Proton pin, no GPU-specific launch options |
| [Lutris 3dmark-proton](https://lutris.net/games/install/16682/view) | launches Steam 223850 via Proton | no key fix, verbs, Proton pin, 3DMark 11 |
| [z0z0z/mf-install](https://github.com/z0z0z/mf-install) | generic Media Foundation installer | not 3DMark-specific |
| [GamingOnLinux thread](https://www.gamingonlinux.com/forum/topic/5936/), [Steam Community](https://steamcommunity.com/app/223850/discussions/0/5586172045660180811), [Proton#4034](https://github.com/ValveSoftware/Proton/issues/4034) | manual steps | scattered, manual, partly outdated |
| [ProtonDB](https://www.protondb.com/app/223850) | user reports | no automation |
| protontricks, ProtonUp-Qt, umu-launcher, Bottles, Heroic | generic building blocks | no 3DMark knowledge |
| [Phoronix Test Suite](https://openbenchmarking.org/test/pts/3dmark), Unigine, vkmark, glmark2 | native benchmarks | not 3DMark scores |
| UL native Linux 3DMark | [announced June 2025](https://www.gamingonlinux.com/2025/06/3dmark-are-planning-a-linux-version-but-no-date-for-it-yet) | not public |

No umu-protonfixes / GE protonfixes entry exists for 223850 or 205270, and the AUR has no package. This project is the only one covering the full path from a bare system to a running 3DMark and 3DMark 11.

## Docs

[Architecture](ARCHITECTURE.md) · [Contributing](CONTRIBUTING.md) · [Changelog](CHANGELOG.md) · [Security](SECURITY.md)

## Development

```bash
pip install -r requirements-dev.txt && pre-commit install   # or run the CI steps by hand
bats tests/                                                  # unit + end-to-end (fake Steam, no GPU needed)
scripts/build-release.sh                                     # dist/*.tar.gz + SHA256SUMS
scripts/build-packages.sh                                    # dist/*.deb + *.rpm (rpm needs rpmbuild)
scripts/sync-version.py 0.3.0                                # bump; then CHANGELOG + docs/releases/v0.3.0.md
```

Releases: push a tag `vX.Y.Z` on `main`; CI checks it matches `VERSION`, runs the tests and publishes the tarball, the standalone script and `SHA256SUMS`. Dependabot keeps actions and dev tools up to date.

## Optional error reporting and analytics

Better Stack reporting is enabled by default using a bundled public submission-only DSN; no setup or SDK is needed. It records safe command outcomes, diagnostic counts and
durations, with separate native error grouping through an optional SDK. It never uploads CD keys or raw logs.
See [setup, privacy, verification and analytics](docs/telemetry.md). `HELPER_TELEMETRY=0` always disables reporting.
