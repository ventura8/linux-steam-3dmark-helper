#!/usr/bin/env bash
# linux-steam-3dmark-helper — get Steam 3DMark (223850), 3DMark 11 (205270) and
# PCMark 10 (524390) running under Proton on Ubuntu-family distros.
# https://github.com/ventura8/linux-steam-3dmark-helper
set -euo pipefail

VERSION=0.7.1
HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
VDF="python3 $HERE/lib/vdfedit.py"

APP_3DMARK=223850
APP_3DMARK11=205270
APP_PCMARK10=524390
# free Steam demos, for accounts that don't own the full apps (installed in their place)
APP_3DMARK_DEMO=231350
APP_PCMARK10_DEMO=524410
APP_PROTON10=3658110   # "Proton 10.0" tool app
APP_PROTON_EXP=1493710 # "Proton - Experimental"
APP_SLR3=1628350       # Steam Linux Runtime 3.0 (sniper), required by Proton 10

# ---------- output helpers ----------
if [[ -t 1 ]]; then
  C_G=$'\e[32m'
  C_R=$'\e[31m'
  C_Y=$'\e[33m'
  C_B=$'\e[1m'
  C_0=$'\e[0m'
else
  C_G=
  C_R=
  C_Y=
  C_B=
  C_0=
fi
ok() { printf '  %s[ OK ]%s %s\n' "$C_G" "$C_0" "$*"; }
bad() {
  printf '  %s[FAIL]%s %s\n' "$C_R" "$C_0" "$*"
  FAILS=$((FAILS + 1))
  TELEMETRY_FAILURES=$((TELEMETRY_FAILURES + 1))
}
warn() {
  printf '  %s[WARN]%s %s\n' "$C_Y" "$C_0" "$*"
  TELEMETRY_WARNINGS=$((TELEMETRY_WARNINGS + 1))
}
info() { printf '%s==>%s %s\n' "$C_B" "$C_0" "$*"; }
die() {
  printf '%sERROR:%s %s\n' "$C_R" "$C_0" "$*" >&2
  TELEMETRY_LINE=${BASH_LINENO[0]:-0}
  exit 1
}
FAILS=0
TELEMETRY_FAILURES=0
TELEMETRY_WARNINGS=0
TELEMETRY_LINE=0

telemetry_python() {
  local python="${XDG_DATA_HOME:-$HOME/.local/share}/linux-steam-3dmark-helper/telemetry-venv/bin/python"
  if [[ -x $python ]]; then "$python" -I "$HERE/lib/telemetry.py" "$@"; else python3 -I "$HERE/lib/telemetry.py" "$@"; fi
}

telemetry_exit() {
  local status=$?
  trap - EXIT ERR
  # Never capture BASH_COMMAND, arguments, stdout/stderr, paths or environment.
  # A single bounded report per invocation; preserve the original exit status.
  if [[ ${HELPER_TELEMETRY:-} != 0 ]]; then
    telemetry_python emit "$TELEMETRY_COMMAND" "$TELEMETRY_APP" "$TELEMETRY_VERSION" "$status" \
      "$(((SECONDS - TELEMETRY_START) * 1000))" "$TELEMETRY_FAILURES" "$TELEMETRY_WARNINGS" "$TELEMETRY_LINE" \
      </dev/null >/dev/null 2>&1 || true
  fi
  exit "$status"
}

telemetry_start() {
  TELEMETRY_COMMAND=$1
  TELEMETRY_VERSION=$VERSION
  TELEMETRY_APP=${2:-}
  # Normalize before passing to the reporter; never pass a key or unknown argument.
  case $TELEMETRY_APP in
    3dmark | 3dmark11 | pcmark10 | 3dmark-demo | pcmark10-demo) ;;
    223850) TELEMETRY_APP=3dmark ;;
    205270) TELEMETRY_APP=3dmark11 ;;
    524390) TELEMETRY_APP=pcmark10 ;;
    231350) TELEMETRY_APP=3dmark-demo ;;
    524410) TELEMETRY_APP=pcmark10-demo ;;
    *) TELEMETRY_APP= ;;
  esac
  TELEMETRY_START=$SECONDS
  set -E
  trap 'if [[ $TELEMETRY_LINE == 0 ]]; then TELEMETRY_LINE=$LINENO; fi' ERR
  trap telemetry_exit EXIT
  trap 'exit 130' INT
  trap 'exit 143' TERM
}
ASSUME_YES=${ASSUME_YES:-1} # automagic by default; --ask to confirm each step
confirm() {
  [[ $ASSUME_YES == 1 ]] && return 0
  read -r -p "$1 [Y/n] " a
  [[ -z $a || $a =~ ^[Yy] ]]
}

app_id() {
  case "${1:-}" in
    3dmark | 223850 | 231350) edition_of $APP_3DMARK $APP_3DMARK_DEMO "$1" ;;
    3dmark-demo) echo $APP_3DMARK_DEMO ;;
    3dmark11 | 205270) echo $APP_3DMARK11 ;;
    pcmark10 | 524390 | 524410) edition_of $APP_PCMARK10 $APP_PCMARK10_DEMO "$1" ;;
    pcmark10-demo) echo $APP_PCMARK10_DEMO ;;
    *) die "unknown app '$1' (use 3dmark, 3dmark11 or pcmark10)" ;;
  esac
}

# The full app when the account owns or has installed it, else its free Steam demo.
# A numeric argument picks that app as is.
edition_of() { # full-id demo-id name-or-id
  if [[ $3 == "$1" || $3 == "$2" ]]; then
    echo "$3"
    return
  fi
  if [[ " ${DEMO:-} " == *" $(app_family "$1") "* ]]; then
    echo "$2"
    return
  fi
  [[ -n ${STEAM_ROOT:-} ]] || detect_steam &>/dev/null || {
    echo "$1"
    return
  }
  if app_installed "$1"; then echo "$1"; elif app_installed "$2"; then echo "$2"; elif owns_app "$1"; then echo "$1"; else echo "$2"; fi
}
# product of an app id: 3dmark, 3dmark11 or pcmark10 (demos count as their product)
app_family() {
  case $1 in
    "$APP_3DMARK" | "$APP_3DMARK_DEMO") echo 3dmark ;;
    "$APP_3DMARK11") echo 3dmark11 ;;
    "$APP_PCMARK10" | "$APP_PCMARK10_DEMO") echo pcmark10 ;;
    *) return 1 ;;
  esac
}
demo_of() { case $1 in "$APP_3DMARK") echo "$APP_3DMARK_DEMO" ;; "$APP_PCMARK10") echo "$APP_PCMARK10_DEMO" ;; *) return 1 ;; esac }
is_demo() { [[ $1 == "$APP_3DMARK_DEMO" || $1 == "$APP_PCMARK10_DEMO" ]]; }

# Per-app facts. Key locations come from Steam's appinfo (legacykeyregistrylocation);
# newer 3DMark builds also read Software\UL\3DMark.
ALL_APPS=(3dmark 3dmark11 pcmark10)
app_name() { case $1 in "$APP_3DMARK") echo 3DMark ;; "$APP_3DMARK_DEMO") echo "3DMark Demo" ;; "$APP_3DMARK11") echo "3DMark 11" ;; "$APP_PCMARK10") echo "PCMark 10" ;; "$APP_PCMARK10_DEMO") echo "PCMark 10 Demo" ;; *) return 1 ;; esac }
# Steam install folder (the PCMark 10 demo installs into "PCMark 10", like the full app)
app_dir() { case $1 in "$APP_PCMARK10_DEMO") echo "PCMark 10" ;; *) app_name "$1" ;; esac }
app_exe() { case $(app_family "$1") in 3dmark) echo "$(app_dir "$1")/bin/x64/3DMark.exe" ;; 3dmark11) echo "3DMark 11/bin/x64/3DMark11.exe" ;; pcmark10) echo "PCMark 10/bin/x64/PCMark10.exe" ;; *) return 1 ;; esac }
app_proc() { case $(app_family "$1") in 3dmark) echo '^[A-Za-z]:[^/]*bin.x64.3DMark[.]exe' ;; 3dmark11) echo '^[A-Za-z]:[^/]*bin.x64.3DMark11[.]exe' ;; pcmark10) echo '^[A-Za-z]:[^/]*bin.x64.PCMark10[.]exe' ;; *) return 1 ;; esac }
app_keyreg() {
  case $1 in
    "$APP_3DMARK") printf '%s\n' 'HKEY_CURRENT_USER\Software\Futuremark\3DMark' 'HKEY_CURRENT_USER\Software\UL\3DMark' ;;
    "$APP_3DMARK11") printf '%s\n' 'HKEY_CURRENT_USER\Software\Futuremark\3DMark11' ;;
    *) ;; # PCMark 10 on Steam has no legacy CD key: ownership comes from Steam
  esac
}
app_verbs() { echo "d3dcompiler_47"; }
app_desc() { case $1 in "$APP_3DMARK" | "$APP_3DMARK_DEMO") echo "GPU and CPU benchmark by UL" ;; "$APP_3DMARK11") echo "DirectX 11 benchmark by UL" ;; "$APP_PCMARK10" | "$APP_PCMARK10_DEMO") echo "PC performance benchmark by UL" ;; *) return 1 ;; esac }
owns_app() {
  local f
  for f in $(user_configs); do grep -q "\"$1\"" "$f" && return 0; done
  [[ -d $STEAM_ROOT/appcache/librarycache/$1 ]]
}
app_running() { ! no_proc && pgrep -f "$(app_proc "$1")" >/dev/null; }

# ---------- Steam detection ----------
STEAM_KIND=""
STEAM_ROOT=""
detect_steam() {
  local c
  for c in "$HOME/.local/share/Steam:deb" "$HOME/.steam/debian-installation:deb" \
    "$HOME/snap/steam/common/.local/share/Steam:snap" \
    "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam:flatpak"; do
    if [[ -f ${c%:*}/config/config.vdf || -d ${c%:*}/steamapps ]]; then
      STEAM_ROOT=${c%:*}
      STEAM_KIND=${c##*:}
      return 0
    fi
  done
  if snap list steam &>/dev/null; then
    STEAM_KIND=snap
    STEAM_ROOT="$HOME/snap/steam/common/.local/share/Steam"
    return 1
  fi
  if flatpak info com.valvesoftware.Steam &>/dev/null; then
    STEAM_KIND=flatpak
    STEAM_ROOT="$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam"
    return 1
  fi
  if command -v steam &>/dev/null; then
    STEAM_KIND=deb
    STEAM_ROOT="$HOME/.local/share/Steam"
    return 1
  fi
  return 1
}

# When run over SSH/TTY, borrow the logged-in desktop session's environment;
# without D-Bus/XDG/Xauthority Steam starts but never shows its window.
import_session_env() {
  [[ -n ${DBUS_SESSION_BUS_ADDRESS:-} && -n ${DISPLAY:-}${WAYLAND_DISPLAY:-} ]] && return 0
  local p pid
  for p in gnome-shell plasmashell kwin_wayland kwin_x11 ksmserver xfce4-panel xfce4-session lxqt-panel lxqt-session openbox labwc; do
    pid=$(pgrep -u "$(id -u)" -x "$p" | head -1) && [[ -n $pid ]] && break
  done
  [[ -n ${pid:-} && -r /proc/$pid/environ ]] || return 1
  local line
  while IFS= read -r -d '' line; do
    case $line in
      DISPLAY=* | WAYLAND_DISPLAY=* | XAUTHORITY=* | DBUS_SESSION_BUS_ADDRESS=* | XDG_RUNTIME_DIR=* | XDG_CURRENT_DESKTOP=* | XDG_SESSION_TYPE=*)
        export "${line?}"
        ;;
    esac
  done <"/proc/$pid/environ"
}

steam_cmd() {
  no_proc && return 0
  import_session_env || true
  case $STEAM_KIND in
    snap) snap run steam "$@" ;;
    flatpak) flatpak run com.valvesoftware.Steam "$@" ;;
    *) steam "$@" ;;
  esac
}

# Tests set STEAM_HELPER_NO_PROCESS_CONTROL=1: never look at or signal real processes.
no_proc() { [[ ${STEAM_HELPER_NO_PROCESS_CONTROL:-0} == 1 ]]; }
steam_running() {
  no_proc && return 1
  pgrep -x steam >/dev/null || pgrep -f 'ubuntu12_32/steam' >/dev/null
}

stop_steam() {
  no_proc && return 0
  steam_running || return 0
  info "Closing Steam (config files are only safe to edit while it is closed)"
  steam_cmd -shutdown &>/dev/null || true
  for _ in $(seq 45); do
    steam_running || return 0
    sleep 1
  done
  # leftover steam.sh wrappers restart the client after a shutdown: stop them first
  pkill -TERM -f '[s]team\.sh( |$)' 2>/dev/null || true
  pkill -TERM -x steam 2>/dev/null || true
  for _ in $(seq 30); do
    steam_running || return 0
    sleep 1
  done
  die "Steam is still running; close it manually and retry."
}

library_dirs() {
  local f="$STEAM_ROOT/steamapps/libraryfolders.vdf"
  echo "$STEAM_ROOT"
  [[ -f $f ]] && grep -oP '"path"\s+"\K[^"]+' "$f" | grep -vxF "$STEAM_ROOT" || true
}

app_manifest() {
  local d
  for d in $(library_dirs); do [[ -f $d/steamapps/appmanifest_$1.acf ]] && {
    echo "$d/steamapps/appmanifest_$1.acf"
    return 0
  }; done
  return 1
}
# Installed = StateFlags 4 AND real content (a Windows-only app with no Proton mapping
# "installs" with 0 depots and an empty folder).
app_installed() {
  local m
  m=$(app_manifest "$1") || return 1
  grep -qP '"StateFlags"\s+"4"' "$m" || return 1
  python3 -c 'import re,sys; t=open(sys.argv[1]).read(); m=re.search(r"\"InstalledDepots\"\s*\{\s*\"\d+",t); sys.exit(0 if m else 1)' "$m"
}
app_prefix() {
  local d
  for d in $(library_dirs); do [[ -d $d/steamapps/compatdata/$1/pfx ]] && {
    echo "$d/steamapps/compatdata/$1/pfx"
    return 0
  }; done
  return 1
}

user_configs() { ls "$STEAM_ROOT"/userdata/*/config/localconfig.vdf 2>/dev/null || true; }

logged_in() {
  [[ -f $STEAM_ROOT/config/loginusers.vdf ]] && grep -q '"7656' "$STEAM_ROOT/config/loginusers.vdf" && [[ -n $(user_configs) ]]
}

proton_tool() {
  # Tested 2026-11-28 (Experimental 11.0-20261123b): Time Spy +10 % vs Proton 10 and Steel
  # Nomad runs (it crashes in Proton 10's vkd3d-proton). The May 2026 Proton 11 DX12 refusal
  # (Proton#4034) is gone in this build. PROTON_TOOL=proton_10 falls back.
  if [[ -n ${PROTON_TOOL:-} ]]; then
    echo "$PROTON_TOOL"
    return
  fi
  if app_installed $APP_PROTON_EXP; then echo proton_experimental; else echo proton_10; fi
}

# ---------- GPU detection ----------
GPU_VENDORS=""
detect_gpus() {
  # no GPU (VM, CI runner) or no lspci: empty list, not an error
  GPU_VENDORS=$({ lspci -nn 2>/dev/null || true; } | grep -iE 'vga|3d controller|display' | grep -oE '\[(10de|1002|8086):' | tr -d '[:' | sort -u | tr '\n' ' ' || true)
}
has_gpu() { [[ " $GPU_VENDORS " == *" $1 "* ]]; }
nvidia_ver() { nvidia-smi --query-gpu=driver_version --format=csv,noheader 2>/dev/null | head -1 | cut -d. -f1; }

# The wrapper lives inside the Steam folder so Snap/Flatpak Steam can execute it.
install_wrapper() {
  [[ -n $STEAM_ROOT && -d $STEAM_ROOT ]] || return 1
  install -m644 "$HERE/lib/chorospatch.py" "$STEAM_ROOT/3dmark-helper-chorospatch.py" 2>/dev/null
  install -m755 "$HERE/lib/launch-wrapper.sh" "$STEAM_ROOT/3dmark-helper-launch.sh" 2>/dev/null && echo "$STEAM_ROOT/3dmark-helper-launch.sh"
}

launch_options() {
  local app=$1 env=()
  detect_gpus
  if has_gpu 10de; then
    env+=(PROTON_ENABLE_NVAPI=1 DXVK_ENABLE_NVAPI=1)
    # Hybrid laptop: make sure the dGPU renders.
    if has_gpu 8086 || has_gpu 1002; then
      env+=(__NV_PRIME_RENDER_OFFLOAD=1 __GLX_VENDOR_LIBRARY_NAME=nvidia __VK_LAYER_NV_optimus=NVIDIA_only)
    fi
  elif has_gpu 1002 && has_gpu 8086; then
    env+=(DRI_PRIME=1)
  fi
  [[ $(app_family "$app") == 3dmark ]] && env+=("VKD3D_CONFIG=dxr,dxr11")
  # extra arguments for the app's (Chromium-based) UI, e.g. UI_ARGS=--use-angle=vulkan
  local extra=${UI_ARGS:-}
  [[ ${OSMESA:-0} == 1 ]] && extra="--use-gl=osmesa${extra:+ $extra}"
  local wrap=""
  [[ ${NO_WRAPPER:-0} == 1 ]] || wrap=$(install_wrapper || true)
  [[ -n $wrap ]] && env+=("APP_PROC='$(app_proc "$app")'")
  local pre="${env[*]}"
  echo "${pre:+$pre }${wrap:+\"$wrap\" }%command%${extra:+ $extra}"
}

# ---------- commands ----------
cmd_doctor() {
  FAILS=0
  info "System"
  # shellcheck source=/dev/null
  . /etc/os-release
  ok "desktop profile: $(detect_desktop)"
  ok "$PRETTY_NAME, kernel $(uname -r), desktop ${XDG_CURRENT_DESKTOP:-?} (${XDG_SESSION_TYPE:-?})"
  detect_gpus
  while read -r l; do ok "GPU: $l"; done < <(lspci 2>/dev/null | grep -iE 'vga|3d controller|display' | cut -d: -f3-)
  [[ -n $GPU_VENDORS ]] || warn "no GPU found (lspci)"
  info "Drivers / Vulkan"
  dpkg --print-foreign-architectures | grep -qx i386 && ok "i386 architecture enabled" || bad "i386 architecture not enabled (run: $0 deps)"
  for p in libvulkan1:i386 mesa-vulkan-drivers:i386; do
    dpkg -s "$p" &>/dev/null && ok "$p" || bad "$p missing (launcher will not start without 32-bit Vulkan)"
  done
  if has_gpu 10de; then
    local v
    v=$(nvidia_ver)
    [[ -n $v ]] && ok "NVIDIA driver $v" || bad "NVIDIA GPU present but nvidia-smi not working"
    [[ -n $v ]] && { dpkg -s "libnvidia-gl-$v:i386" &>/dev/null && ok "libnvidia-gl-$v:i386" || bad "libnvidia-gl-$v:i386 missing"; }
  fi
  # PCMark 10 Video Editing needs an OpenCL driver for the GPU
  local icds
  icds=$(find /etc/OpenCL/vendors -maxdepth 1 -name '*.icd' -printf '%f ' 2>/dev/null || true)
  [[ -n $icds ]] && ok "OpenCL drivers: $icds" || warn "no OpenCL driver: PCMark 10 Video Editing fails (run: $0 deps)"
  command -v vulkaninfo &>/dev/null && { vulkaninfo --summary 2>/dev/null | grep -E 'deviceName' | sed 's/^ */  /' || true; } || warn "vulkan-tools not installed"
  command -v tesseract &>/dev/null && ok "tesseract (automatic CD keys)" || warn "tesseract-ocr missing: CD keys need one click (run: $0 deps)"
  info "Steam"
  if detect_steam; then ok "Steam ($STEAM_KIND) at $STEAM_ROOT"; else
    bad "Steam not installed / never started"
    return 1
  fi
  logged_in && ok "a Steam account is logged in" || bad "no Steam login yet"
  for t in $APP_SLR3:"Steam Linux Runtime 3.0 (sniper)" $APP_PROTON10:"Proton 10" $APP_PROTON_EXP:"Proton Experimental"; do
    app_installed "${t%%:*}" && ok "${t#*:} installed" || warn "${t#*:} not installed"
  done
  ok "Proton tool that will be used: $(proton_tool)"
  local id name app
  for app in "${ALL_APPS[@]}"; do
    id=$(app_id "$app")
    name=$(app_name "$id")
    if app_installed "$id"; then
      ok "$name installed ($(app_manifest "$id" | xargs dirname))"
    elif owns_app "$id"; then
      bad "$name ($id) owned but not installed"
      continue
    else continue; fi
    local tool
    tool=$($VDF get "$STEAM_ROOT/config/config.vdf" "InstallConfigStore/Software/Valve/Steam/CompatToolMapping/$id/name" 2>/dev/null || true)
    [[ -n $tool ]] && ok "$name compat tool: $tool" || warn "$name: no forced Proton version (run setup)"
    local lo
    lo=$(for f in $(user_configs); do $VDF get "$f" "UserLocalConfigStore/Software/Valve/Steam/apps/$id/LaunchOptions" 2>/dev/null || true; done | head -1)
    [[ -n $lo ]] && ok "$name launch options: $lo" || warn "$name: no launch options set"
    if app_prefix "$id" >/dev/null; then
      prefix_ready "$id" && ok "$name prefix on $(prefix_proton_version "$id")" || warn "$name prefix not yet upgraded to $(proton_tool) (run: $0 prefix $app)"
      local v
      for v in $(app_verbs "$id"); do has_override "$id" "$v" && ok "$name $v native" || bad "$name: $v missing (run: $0 prefix $app)"; done
      if [[ -n $(app_keyreg "$id") ]]; then has_key "$id" && ok "$name CD key registered" || bad "$name: no CD key → demo mode (run: $0 key $app)"; fi
    else warn "$name: no prefix yet (run: $0 prefix $app)"; fi
    eula_accepted "$id" || warn "$name: EULA not accepted yet — Steam will ask on first launch"
  done
  if app_installed $APP_3DMARK; then
    local dir
    dir="$(dirname "$(app_manifest $APP_3DMARK)")/common/3DMark/dlc"
    [[ -d $dir ]] && ok "3DMark test DLCs present: $(find "$dir" -mindepth 1 -maxdepth 1 -type d -printf '%f ' | sort)" || warn "no 3DMark test DLC folders found (install them in Steam → 3DMark → DLC)"
  fi
  echo
  [[ $FAILS == 0 ]] && info "${C_G}All checks passed${C_0}" || info "${C_R}$FAILS problem(s)${C_0} — run: $0 install"
}

cmd_deps() {
  if ! command -v apt-get >/dev/null || ! command -v dpkg >/dev/null; then
    warn "no apt/dpkg (RPM-based distro?): install 32-bit Vulkan (e.g. Fedora: vulkan-loader.i686 mesa-vulkan-drivers.i686), python3-pillow, xdotool, tesseract and Steam yourself"
    return 0
  fi
  info "Installing system dependencies (needs sudo)"
  detect_gpus
  local pkgs=(libvulkan1 libvulkan1:i386 mesa-vulkan-drivers mesa-vulkan-drivers:i386 vulkan-tools python3 curl python3-pil pciutils xclip xsel wl-clipboard xdotool x11-apps imagemagick tesseract-ocr)
  if has_gpu 10de; then
    local v
    v=$(nvidia_ver)
    # libnvidia-compute: the driver's OpenCL (PCMark 10 Video Editing)
    if [[ -n $v ]]; then pkgs+=("libnvidia-gl-$v:i386" "libnvidia-compute-$v"); else warn "NVIDIA GPU found but no working driver — install one with: sudo ubuntu-drivers install"; fi
  fi
  # OpenCL for PCMark 10 Video Editing: the loader and the GPU's driver (Intel: compute runtime,
  # AMD: Mesa's rusticl); binutils' strings maps the driver's own run-time libraries
  pkgs+=(ocl-icd-libopencl1 binutils)
  has_gpu 8086 && pkgs+=(intel-opencl-icd)
  has_gpu 1002 && pkgs+=(mesa-opencl-icd)
  echo "  packages: ${pkgs[*]}"
  confirm "Enable i386 and install these?" || return 1
  dpkg --print-foreign-architectures | grep -qx i386 || sudo dpkg --add-architecture i386
  sudo apt-get update
  local extra=() out
  # Multiarch skew: an amd64 lib installed at a version with no matching i386 build
  # (e.g. from a removed PPA) blocks every :i386 package. Detect and align versions.
  for _ in 1 2 3 4 5; do
    out=$(LC_ALL=C apt-get install -s "${pkgs[@]}" "${extra[@]}" 2>&1) && break
    local fix
    fix=$(sed -nE 's/.* ([^ ]+):i386 Breaks [^ ]+ \(!= ([^)]+)\).*/\1 \2/p' <<<"$out" | sort -u | head -5)
    [[ -z $fix ]] && break
    local name ver
    local src b
    while read -r name ver; do
      src=$(dpkg-query -W -f='${source:Package}' "$name" 2>/dev/null)
      warn "multiarch mismatch in source '$src' ($name): aligning to $ver (downgrade)"
      # every installed binary from the same source at the orphaned version must move together
      while read -r b _; do
        [[ " ${extra[*]} " == *" $b=$ver "* ]] || extra+=("$b=$ver")
      done < <(dpkg-query -W -f='${source:Package} ${Package} ${Version} ${db:Status-Abbrev}\n' 2>/dev/null |
        awk -v s="$src" -v v="$ver" '$1==s && $3!=v && $4 ~ /^ii/ {print $2, $3}')
      extra+=("$name:i386=$ver")
    done <<<"$fix"
  done
  if ((${#extra[@]})); then confirm "Apply version alignment: ${extra[*]}?" || return 1; fi
  sudo apt-get install -y --allow-downgrades "${pkgs[@]}" "${extra[@]}" || return 1
  # new OpenCL drivers: refresh the vendor list the launch wrapper copies into Proton
  if detect_steam && [[ -d $STEAM_ROOT/3dmark-helper-opencl-vendors ]]; then
    opencl_vendors_prepare || warn "OpenCL vendor list not refreshed"
  fi
}

cmd_install_steam() {
  if detect_steam || [[ -n $STEAM_KIND ]]; then
    ok "Steam already installed ($STEAM_KIND)"
    return 0
  fi
  command -v apt-get >/dev/null || die "Steam not found: install it with your distribution's package manager (e.g. Fedora: dnf install steam), log in once, then re-run"
  info "Installing Steam (official Valve installer package from Ubuntu multiverse)"
  confirm "Install steam-installer via apt?" || return 1
  sudo add-apt-repository -y multiverse >/dev/null 2>&1 || true
  sudo apt-get update
  sudo apt-get install -y steam-installer steam-devices
  STEAM_KIND=deb
  STEAM_ROOT="$HOME/.local/share/Steam"
}

# Headless boxes (VNC, no monitor): Steam's UI refuses to create windows when X has
# no connected output ("Failed to create popup"). Force the first HDMI/DP connector on.
cmd_headless() {
  import_session_env || true
  [[ ${XDG_SESSION_TYPE:-x11} == x11 && -n ${DISPLAY:-} ]] || return 0
  command -v xrandr &>/dev/null || return 0
  if xrandr 2>/dev/null | grep -q ' connected'; then return 0; fi
  local c
  c=$(compgen -G '/sys/class/drm/card*-HDMI-A-1' || compgen -G '/sys/class/drm/card*-DP-1' || true)
  c=${c%%$'\n'*}
  [[ -n $c ]] || {
    warn "headless and no HDMI/DP connector found — plug in a monitor or HDMI dummy plug"
    return 0
  }
  warn "No monitor connected (headless/VNC). Forcing ${c##*/} on so Steam can open windows (sudo)."
  echo on | sudo tee "$c/status" >/dev/null || return 1
  sleep 2
  local out
  out=$(xrandr | awk '/ connected/{print $1; exit}')
  [[ -n $out ]] && xrandr --output "$out" --auto
  ok "virtual display active on $out (lost on reboot; for permanent: HDMI dummy plug or kernel arg video=${c##*card?-}:1920x1080@60e)"
}

cmd_login() {
  detect_steam || true
  if logged_in && steam_running; then
    ok "Steam is running and logged in"
    return 0
  fi
  cmd_headless || true
  info "Starting Steam — log in with your account in the Steam window (first start downloads ~400 MB)"
  import_session_env || true
  [[ -z ${DISPLAY:-}${WAYLAND_DISPLAY:-} ]] && die "No graphical session (DISPLAY/WAYLAND_DISPLAY unset). Run this from the desktop."
  (steam_cmd &>/tmp/3dmark-helper-steam.log &)
  for _ in $(seq 1800); do
    detect_steam || true
    if logged_in; then
      ok "Login detected"
      sleep 5
      return 0
    fi
    sleep 2
  done
  die "Timed out waiting for Steam login"
}

wait_installed() {
  local id=$1 name=$2
  info "Waiting for $name to finish downloading (watch progress in Steam → Downloads)"
  for _ in $(seq 7200); do
    app_installed "$id" && {
      ok "$name installed"
      return 0
    }
    sleep 3
  done
  die "$name did not finish installing"
}

install_dir_of() {
  case $1 in "$APP_PROTON10") echo "Proton 10.0" ;; "$APP_PROTON_EXP") echo "Proton - Experimental" ;; "$APP_SLR3") echo "SteamLinuxRuntime_sniper" ;; *) app_dir "$1" ;; esac
}

# Queue a download without any Steam dialog: Steam picks up an appmanifest with
# StateFlags 1026 (update required + update started) on its next start.
write_stub_manifest() {
  local id=$1 dir
  dir=$(install_dir_of "$id")
  cat >"$STEAM_ROOT/steamapps/appmanifest_$id.acf" <<EOM
"AppState"
{
	"appid"		"$id"
	"Universe"		"1"
	"name"		"$dir"
	"StateFlags"		"1026"
	"installdir"		"$dir"
	"LastUpdated"		"0"
	"SizeOnDisk"		"0"
	"buildid"		"0"
	"BytesToDownload"		"0"
	"BytesDownloaded"		"0"
	"AutoUpdateBehavior"		"0"
	"AllowOtherDownloadsWhileRunning"		"1"
	"ScheduledAutoUpdate"		"0"
}
EOM
}

cmd_install_apps() {
  detect_steam || die "Steam not found"
  logged_in || cmd_login
  local id want=()
  local apps=("$APP_SLR3" "$APP_PROTON_EXP" "$APP_PROTON10")
  # what the account owns; otherwise the free Steam demo (3DMark 11 has none on Steam)
  for id in "$APP_3DMARK" "$APP_PCMARK10"; do
    if [[ " ${DEMO:-} " != *" $(app_family "$id") "* ]] && { owns_app "$id" || app_installed "$id"; }; then apps+=("$id"); else
      apps+=("$(demo_of "$id")")
      info "$(app_name "$id") is not owned by this Steam account: installing the free $(app_name "$(demo_of "$id")") instead"
    fi
  done
  if owns_app "$APP_3DMARK11" || app_installed "$APP_3DMARK11"; then apps+=("$APP_3DMARK11"); else
    info "3DMark 11 is not sold on Steam any more; UL offers it free (Windows installer, public key) at https://benchmarks.ul.com/3dmark11"
  fi
  for id in "${apps[@]}"; do
    [[ $id == "$APP_3DMARK11" && ${SKIP_3DMARK11:-0} == 1 ]] && continue
    app_installed "$id" && {
      ok "$(install_dir_of "$id") already installed"
      continue
    }
    want+=("$id")
  done
  ((${#want[@]})) || return 0
  # Install Proton 10 first so the apps can be mapped to it (not Experimental).
  local tools=() x
  for x in "${want[@]}"; do [[ $x == "$APP_PROTON10" || $x == "$APP_PROTON_EXP" || $x == "$APP_SLR3" ]] && tools+=("$x"); done
  if ((${#tools[@]})); then
    stop_steam
    for x in "${tools[@]}"; do write_stub_manifest "$x"; done
    (steam_cmd -silent &>/tmp/3dmark-helper-steam.log &)
    for x in "${tools[@]}"; do wait_installed "$x" "$(install_dir_of "$x")"; done
    local rest=()
    for x in "${want[@]}"; do [[ $x != "$APP_PROTON10" && $x != "$APP_PROTON_EXP" && $x != "$APP_SLR3" ]] && rest+=("$x"); done
    want=("${rest[@]}")
    ((${#want[@]})) || return 0
  fi
  stop_steam
  for id in "${want[@]}"; do
    # Windows-only apps need a Proton mapping BEFORE download or Steam fetches 0 depots.
    [[ $id != "$APP_PROTON10" ]] && $VDF compat "$STEAM_ROOT/config/config.vdf" "$id" "$(proton_tool)"
    write_stub_manifest "$id"
  done
  info "Queued: ${want[*]} — starting Steam in the background to download"
  (steam_cmd -silent &>/tmp/3dmark-helper-steam.log &)
  # a demo the account has no license for yet is skipped by Steam's stub-manifest pickup;
  # steam://install grants the free license and starts its download
  for id in "${want[@]}"; do
    if is_demo "$id"; then
      sleep 20
      (steam_cmd "steam://install/$id" &>>/tmp/3dmark-helper-steam.log &)
    fi
  done
  for id in "${want[@]}"; do wait_installed "$id" "$(install_dir_of "$id")"; done
  info "3DMark test DLCs download with the base game when owned; check Steam → 3DMark → Manage → DLC if a test is missing."
}

cmd_setup() {
  local id
  id=$(app_id "${1:-3dmark}")
  detect_steam || die "Steam not found"
  stop_steam
  local tool
  tool=$(proton_tool)
  info "Setting $id → $tool"
  $VDF compat "$STEAM_ROOT/config/config.vdf" "$id" "$tool"
  local lo
  lo=$(launch_options "$id")
  local f
  for f in $(user_configs); do $VDF launch "$f" "$id" "$lo"; done
  ok "Launch options: $lo"
}

# Steam blocks the first launch on the publisher EULA; that needs a human click.
eula_pending() {
  local log="$STEAM_ROOT/logs/console_log.txt"
  [[ -f $log ]] || return 1
  tail -n 400 "$log" | grep "AppID $1, " | tail -1 | grep -q 'waiting for user response to ShowEula'
}

cdkey_prompt_pending() {
  local log="$STEAM_ROOT/logs/console_log.txt"
  [[ -f $log ]] && tail -n 400 "$log" | grep "AppID $1, " | tail -1 | grep -q 'waiting for user response to ShowCDKey'
}

# Steam shows the CD key on launch until "Don't show me this again" is ticked; it blocks
# the launch. Handled automatically (and the key is kept); if OCR fails, one click by the user.
LAUNCH_KEY="" LAUNCH_KEY_APP=""
handle_cdkey_prompt() {
  local id=$1 sc=steam k
  case $STEAM_KIND in snap) sc="snap run steam" ;; flatpak) sc="flatpak run com.valvesoftware.Steam" ;; esac
  if command -v tesseract &>/dev/null && k=$(python3 -I "$HERE/lib/cdkey.py" "$id" --no-open --steam-cmd "$sc" --timeout 60 2>/dev/null); then
    LAUNCH_KEY=$k LAUNCH_KEY_APP=$id
  else
    warn "Steam shows your $(app_name "$id") CD key: click the key once, tick \"Don't show me this again\", then Close." >&2
    k=$(wait_clipboard_key 300) && LAUNCH_KEY=$k LAUNCH_KEY_APP=$id
  fi
  for _ in $(seq 150); do
    cdkey_prompt_pending "$id" || return 0
    sleep 2
  done
}

eula_accepted() {
  local f
  for f in $(user_configs); do grep -q "\"${1}_eula_" "$f" && return 0; done
  return 1
}

launch_app() {
  local id=$1
  steam_cmd "steam://rungameid/$id" &>/dev/null &
  sleep 5
  if pgrep -f '[s]treaming_client' >/dev/null; then
    pkill -f '[s]treaming_client' || true
    die "Steam started Remote Play: $(app_name "$id") is running on another PC with this account. Close it there and retry."
  fi
  for _ in $(seq 20); do
    sleep 2
    if cdkey_prompt_pending "$id"; then handle_cdkey_prompt "$id"; fi
    if tail -n 200 "$STEAM_ROOT/logs/console_log.txt" 2>/dev/null | grep "AppID $id, " | tail -1 | grep -q 'waiting for user response to KickingOtherSession'; then
      die "Steam allows one running app per account: something (see Steam) is running on another PC with this account. Close it there, dismiss the prompt in Steam, and retry."
    fi
    if eula_pending "$id"; then
      warn "Steam is showing the license agreement (EULA) for app $id — accept it in the Steam window. Waiting..."
      for _ in $(seq 600); do
        eula_pending "$id" || return 0
        sleep 2
      done
      die "EULA was not accepted"
    fi
  done
}

# The prefix must already have run under the final Proton version: the first launch
# under a new version upgrades the prefix and drops earlier registry edits.
prefix_proton_version() {
  local p
  p=$(app_prefix "$1") || return 1
  cat "$p/../version" 2>/dev/null
}
# prefix format, e.g. 10.1000-105 (Proton 10) / 11.0-100 (Experimental, 11-based)
proton_dir() {
  local d="$STEAM_ROOT/steamapps/common/Proton 10.0"
  [[ $(proton_tool) == proton_experimental ]] && d="$STEAM_ROOT/steamapps/common/Proton - Experimental"
  echo "$d"
}
tool_version() {
  local d
  d=$(proton_dir)
  sed -n 's/^CURRENT_PREFIX_VERSION="\(.*\)"/\1/p' "$d/proton" 2>/dev/null | head -1
}
# wineserver pid serving this app's prefix (if any)
prefix_wineserver() {
  no_proc && return 1
  local p
  for p in $(pgrep -f '[w]ineserver' 2>/dev/null); do
    tr '\0' '\n' <"/proc/$p/environ" 2>/dev/null | grep -q "^WINEPREFIX=.*compatdata/$1/pfx" && {
      echo "$p"
      return 0
    }
  done
  return 1
}
stop_app() {
  local id=$1 ws exe
  if app_running "$id"; then
    pkill -f "$(app_proc "$id")" || true
    for _ in $(seq 30); do
      app_running "$id" || break
      sleep 2
    done
  fi
  # UL SystemInfo's scanner outlives the app under Wine and keeps the session (and Steam's
  # "running" state) alive: end the prefix's wineserver cleanly.
  sleep 3
  if ws=$(prefix_wineserver "$id"); then
    exe=$(readlink -f "/proc/$ws/exe")
    WINEPREFIX="$(app_prefix "$id")" "$exe" -k 2>/dev/null || true
    for _ in $(seq 20); do
      prefix_wineserver "$id" >/dev/null || return 0
      sleep 1
    done
  fi
  return 0
}
prefix_ready() {
  local id=$1 want
  want=$(tool_version)
  app_prefix "$id" >/dev/null && [[ -z $want || $(prefix_proton_version "$id") == "$want" ]]
}
ensure_prefix() {
  local id=$1
  prefix_ready "$id" && return 0
  local have want
  have=$(prefix_proton_version "$id" || true)
  want=$(tool_version)
  if [[ -n $have && -n $want ]] && [[ $(printf '%s\n%s\n' "$have" "$want" | sort -V | tail -1) == "$have" ]]; then
    # made by a newer Proton (e.g. 11): Proton can't downgrade it — move it aside, never delete
    local pfxdir
    pfxdir=$(dirname "$(app_prefix "$id")")
    stop_app "$id"
    mv "$pfxdir" "$pfxdir.bak-$(date +%Y%m%d%H%M%S)"
    warn "$(app_name "$id") prefix was made by Proton $have; moved it aside (backup kept) to recreate it with $want"
  fi
  info "Launching $(app_name "$id") once so Proton creates/upgrades its prefix"
  launch_app "$id"
  for _ in $(seq 150); do
    prefix_ready "$id" && app_running "$id" && break
    sleep 2
  done
  sleep 15
  stop_app "$id"
  sleep 3
  prefix_ready "$id" || die "prefix for $(app_name "$id") was not created"
}
user_reg() { echo "$(app_prefix "$1")/user.reg"; }
has_override() { grep -A60 'DllOverrides\]' "$(user_reg "$1")" 2>/dev/null | grep -q "\"\*$2\"=\"native"; }
# true when every key location holds a real key
has_key() {
  local id=$1 path sec
  [[ -z $(app_keyreg "$id") ]] && return 0
  while read -r path; do
    sec=${path#HKEY_CURRENT_USER\\}
    sec=${sec//\\/\\\\}
    # any location counts: 3DMark moves the key to UL\3DMark and blanks the Futuremark one
    grep -A3 -F "[$sec]" "$(user_reg "$id")" 2>/dev/null | grep -qE '"KeyCode"="[0-9A-Z]{2,6}(-[0-9A-Z]{3,6}){3,}"' && return 0
  done < <(app_keyreg "$id")
  return 1
}
# a real key already present in any location (reused instead of asking Steam again)
existing_key() {
  # shellcheck disable=SC1003 # literal backslashes of the .reg format
  grep -A3 -E '^\[Software\\\\(UL|Futuremark)\\\\' "$(user_reg "$1")" 2>/dev/null |
    grep -oE '"KeyCode"="[0-9A-Z]{2,6}(-[0-9A-Z]{3,6}){3,}"' | head -1 | cut -d'"' -f4
}

# Wine rewrites user.reg when its wineserver exits: only edit an idle prefix.
wait_prefix_idle() {
  no_proc && return 0
  local id=$1 p busy
  for _ in $(seq 60); do
    busy=0
    for p in $(pgrep -f '[w]ineserver' 2>/dev/null); do
      tr '\0' '\n' <"/proc/$p/environ" 2>/dev/null | grep -q "^WINEPREFIX=.*compatdata/$id/pfx" && busy=1
    done
    ((busy)) || return 0
    sleep 2
  done
  die "$(app_name "$id") prefix is still in use; close the app and retry"
}
reg_set() { WINEREG_VALUE=$4 python3 -I "$HERE/lib/winereg.py" set "$1" "$2" "$3" -; }

# Native d3dcompiler_47 (the builtin one can't compile 3DMark's SM5.1 shaders).
# Same files and checksums as winetricks; installed without running Wine.
D3DC47_64=(https://raw.githubusercontent.com/mozilla/fxc2/master/dll/d3dcompiler_47.dll 4432bbd1a390874f3f0a503d45cc48d346abc3a8c0213c289f4b615bf0ee84f3)
D3DC47_32=(https://raw.githubusercontent.com/mozilla/fxc2/master/dll/d3dcompiler_47_32.dll 2ad0d4987fc4624566b190e747c9d95038443956ed816abfd1e2d389b5ec0851)
fetch() { # url sha256 -> cached path
  local cache="$HOME/.cache/3dmark-helper" f
  f="$cache/$(basename "$1")"
  mkdir -p "$cache"
  for c in "$f" "$HOME/.cache/winetricks/d3dcompiler_47/$(basename "$1")"; do
    [[ -f $c ]] && echo "$2  $c" | sha256sum -c --status && {
      echo "$c"
      return 0
    }
  done
  curl -fsSL --retry 3 -o "$f.part" "$1" && echo "$2  $f.part" | sha256sum -c --status && mv "$f.part" "$f" && echo "$f"
}
install_dll() {
  local id=$1 dll=$2 pfx src64 src32
  [[ $dll == d3dcompiler_47 ]] || die "unknown dll $dll"
  pfx=$(app_prefix "$id")
  src64=$(fetch "${D3DC47_64[@]}") && src32=$(fetch "${D3DC47_32[@]}") || die "could not download d3dcompiler_47"
  install -m644 "$src64" "$pfx/drive_c/windows/system32/d3dcompiler_47.dll"
  install -m644 "$src32" "$pfx/drive_c/windows/syswow64/d3dcompiler_47.dll"
  reg_set "$pfx/user.reg" 'Software\Wine\DllOverrides' '*d3dcompiler_47' 'native,builtin'
  info "$(app_name "$id"): installed native d3dcompiler_47"
}

cmd_prefix() {
  local id
  id=$(app_id "${1:-3dmark}")
  detect_steam || die "Steam not found"
  ensure_prefix "$id"
  stop_app "$id"
  wait_prefix_idle "$id"
  local verbs v
  verbs=$(app_verbs "$id")
  for v in $verbs; do has_override "$id" "$v" || install_dll "$id" "$v"; done
  for v in $verbs; do has_override "$id" "$v" || die "$v override missing after install ($(app_name "$id"))"; done
  [[ $(app_family "$id") == pcmark10 ]] && pcmark_video_fix "$id"
  ok "$(app_name "$id") prefix ready ($(prefix_proton_version "$id"), native ${verbs// /, })"
}

# ---------- PCMark 10 under Proton (Video Conferencing, Web Browsing) ----------
# The workload builds a Media Foundation topology source -> tee -> face detect / H.264
# encoder -> its own sinks. Under Proton (Experimental 11, 2026-11) that hits a chain of
# Wine gaps, filled by two small wrapper DLLs (compat/, MinGW, source in the repo) that
# forward everything else to Proton's own DLLs (copied next to them as *_wine.dll):
#  mfplat.dll: MFCreateVideoMediaTypeFromBitMapInfoHeaderEx (a stub that aborts the
#    encoder thread); MEUpdatedStream for a stream never announced -> MENewStream (Wine's
#    session only subscribes to new streams).
#  mf.dll: topology loader fixes for tee nodes (type from upstream, outputs >= 1), tee
#    nodes swapped for a 1-in/N-out transform (Wine's session has no tee support), encoder
#    input type re-applied after the loader, IQualProp frame statistics (stubs in Wine).
#  userenv.dll (Web Browsing): DeriveAppContainerSidFromAppContainerName reports "not
#    supported" instead of being missing, so the bundled Chromium starts without an
#    AppContainer (Wine has none) instead of dying on a delay-load exception; Chromium
#    policies turn its AppContainer sandboxes off, and a prefix-local Wine Mono with
#    Process.CloseMainWindow() fixed (lib/monopatch.py) lets Chromium close with 0, not -2.
#  cryptbase.dll (App Start-up): loaded with Firefox's mozglue.dll; on load it makes
#    GetProcessMitigationPolicy report "no mitigations" instead of leaving Firefox's struct
#    uninitialised (Wine stub), which made Firefox turn off native message processing.
#  aacenc.dll (Video Editing): AAC encoder MFT (FFmpeg's encoder) that mf.dll registers
#    in-process, so transcodes keep their audio track (Wine has no AAC encoder).
#  version.dll (Web Browsing): loaded by chrome.exe; adds --use-angle=vulkan to PCMark's
#    Chromium (its default ANGLE-on-D3D11 path often never draws a frame under DXVK).
# Wine's H.264 encoder (mfh264enc) also needs a GStreamer H.264 encoder; Proton ships none.
# openh264enc built for GStreamer 1.22 (Proton's version) comes from Debian 12, pinned by
# SHA-256; its libopenh264 dependency is pointed at the copy next to it ($ORIGIN).
# Only PCMark 10's prefix gets the DLL overrides.
MF_WRAPPERS=(mfplat mf userenv cryptbase version)
GST_DEBS=(
  "https://deb.debian.org/debian/pool/main/g/gst-plugins-bad1.0/gstreamer1.0-plugins-bad_1.22.0-4+deb12u7_amd64.deb bc9b5680cd0625dee5dbd39641ce181f6a7937c1e7578692ca8c228e2b43251e"
  "https://deb.debian.org/debian/pool/main/o/openh264/libopenh264-7_2.3.1+dfsg-3+deb12u2_amd64.deb d453c4d81b7b3ff14663da75471250a4894543ae5ab5e902e225aca56aec56e8"
)
gst_dir() { echo "$STEAM_ROOT/3dmark-helper-gst"; }

install_gst_openh264() {
  local d t u h f
  d=$(gst_dir)
  [[ -f $d/libgstopenh264.so && -f $d/oh264.so ]] && return 0
  t=$(mktemp -d)
  for u in "${GST_DEBS[@]}"; do
    read -r u h <<<"$u"
    f=$(fetch "$u" "$h") || {
      rm -rf "$t"
      warn "download failed: $u"
      return 1
    }
    dpkg-deb -x "$f" "$t/x"
  done
  mkdir -p "$d"
  cp -L "$t/x/usr/lib/x86_64-linux-gnu/libopenh264.so.7" "$d/oh264.so"
  # point the plugin's DT_NEEDED at the copy next to it: glibc expands $ORIGIN in
  # DT_NEEDED, and the new name has the same length, so this is an in-place edit
  python3 -I - "$t/x/usr/lib/x86_64-linux-gnu/gstreamer-1.0/libgstopenh264.so" "$d/libgstopenh264.so" <<'PY'
import sys
data = open(sys.argv[1], "rb").read()
old, new = b"libopenh264.so.7\0", b"$ORIGIN/oh264.so\0"
assert len(old) == len(new) and data.count(old) == 1, "unexpected libgstopenh264.so"
open(sys.argv[2], "wb").write(data.replace(old, new))
PY
  rm -rf "$t"
}

# the launch wrapper exports this for every app; it only adds an encoder plugin
set_env_line() { # KEY VALUE
  local envf="$STEAM_ROOT/3dmark-helper.env"
  touch "$envf"
  sed -i "/^export $1=/d" "$envf"
  echo "export $1=\"$2\"" >>"$envf"
}

# PCMark 10: install the helper's rpcss.exe (compat/wine/rpcss-dead-servers.patch) into the
# prefix, only while Proton's own rpcss.exe is the build it was made from
# (compat/wine/rpcss.base.sha256); the launch wrapper re-checks this at every start.
pcmark_rpcss_fix() { # prefix
  local pfx=$1 base
  base="$(proton_dir)/files/lib/wine/x86_64-windows/rpcss.exe"
  install -m644 "$HERE/compat/wine/rpcss.exe" "$STEAM_ROOT/3dmark-helper-rpcss.exe"
  install -m644 "$HERE/compat/wine/rpcss.base.sha256" "$STEAM_ROOT/3dmark-helper-rpcss.base.sha256"
  if [[ ! -f $base ]] || ! grep -q "^$(sha256sum "$base" | cut -d' ' -f1) " "$HERE/compat/wine/rpcss.base.sha256"; then
    warn "this Proton's rpcss.exe is not the one the helper's COM fix was built for: PCMark 10 Productivity may fail (update linux-steam-3dmark-helper)"
    return 1
  fi
  rm -f "$pfx/drive_c/windows/system32/rpcss.exe"
  install -m644 "$STEAM_ROOT/3dmark-helper-rpcss.exe" "$pfx/drive_c/windows/system32/rpcss.exe"
  reg_set "$pfx/user.reg" 'Software\Wine\DllOverrides' rpcss.exe native,builtin
}

# PCMark 10 Video Editing: OpenCL for its ffmpeg (compat/opencl, compat/wine-opencl). Proton
# disables Wine's OpenCL (opencl=n,d) and builds it without an OpenCL library; the prefix gets
# a native OpenCL.dll forwarding to the helper's Wine OpenCL build, installed next to Proton's
# DLLs (the launch wrapper restores it after Proton updates).
pcmark_opencl_fix() { # prefix
  local pfx=$1 lib s32
  lib="$(proton_dir)/files/lib/wine"
  s32="$pfx/drive_c/windows/system32"
  [[ -d $lib/x86_64-unix && -d $s32 ]] || return 1
  install -m644 "$HERE/compat/opencl/opencl.dll" "$STEAM_ROOT/3dmark-helper-opencl.dll"
  install -m644 "$HERE/compat/wine-opencl/opencl_wine.dll" "$STEAM_ROOT/3dmark-helper-opencl_wine.dll"
  install -m644 "$HERE/compat/wine-opencl/opencl.so" "$STEAM_ROOT/3dmark-helper-opencl.so"
  opencl_install_proton "$lib" || return 1
  rm -f "$s32/opencl.dll" "$s32/opencl_wine.dll"
  install -m644 "$STEAM_ROOT/3dmark-helper-opencl.dll" "$s32/opencl.dll"
  install -m644 "$STEAM_ROOT/3dmark-helper-opencl_wine.dll" "$s32/opencl_wine.dll"
}

# the helper's Wine OpenCL into a Proton's lib/wine, with the host's OpenCL vendor files
opencl_install_proton() { # proton lib/wine dir
  local lib=$1 icd
  install -m644 "$STEAM_ROOT/3dmark-helper-opencl_wine.dll" "$lib/x86_64-windows/opencl_wine.dll" || return 1
  install -m644 "$STEAM_ROOT/3dmark-helper-opencl.so" "$lib/x86_64-unix/opencl.so" || return 1
  opencl_vendors_prepare || return 1
  rm -rf "$lib/x86_64-unix/opencl-vendors"
  mkdir -p "$lib/x86_64-unix/opencl-vendors"
  for icd in "$STEAM_ROOT/3dmark-helper-opencl-vendors"/*; do
    [[ -f $icd ]] && install -m644 "$icd" "$lib/x86_64-unix/opencl-vendors/"
  done
  return 0
}

# The host's OpenCL vendor files, plus "preload": host libraries a driver loads by name at
# run time (Intel: its kernel compiler libigc), which Steam's container can't find
# (compat/wine-opencl/vendors.c loads them). The launch wrapper copies this folder into
# Proton after updates.
opencl_vendors_prepare() {
  local dir=$STEAM_ROOT/3dmark-helper-opencl-vendors icd lib name path
  local -a libs=()
  [[ -n $STEAM_ROOT ]] || return 1
  rm -rf "$dir" && mkdir -p "$dir" || return 1
  for icd in /etc/OpenCL/vendors/*.icd; do
    [[ -f $icd ]] || continue
    install -m644 "$icd" "$dir/"
    lib=$(head -1 "$icd")
    [[ $lib == /* && -f $lib ]] || continue
    libs+=("$lib")
    # libraries it names (dlopen() targets) that the host has
    for name in $(strings "$lib" 2>/dev/null | grep -xE 'lib[A-Za-z0-9_+-]+\.so\.[0-9]+' | sort -u); do
      path=$(ldconfig -p 2>/dev/null | awk -v n="$name" '$1 == n && /x86-64/ {print $NF; exit}')
      [[ -n $path ]] && libs+=("$path")
    done
  done
  ((${#libs[@]})) || return 0
  # each with its dependencies, minus the C/C++ runtime the container provides
  for lib in "${libs[@]}"; do
    echo "$lib"
    ldd "$lib" 2>/dev/null | awk '$2 == "=>" && $3 ~ /^\// {print $3}'
  done | grep -vE '/(libc|libm|libdl|libpthread|librt|libresolv|libstdc\+\+|libgcc_s|ld-linux[^/]*)\.so' |
    awk '!seen[$0]++' >"$dir/preload"
}

pcmark_video_fix() {
  local id=$1 pfx s32 wine_dir n extra ok_all=1
  pfx=$(app_prefix "$id") || return 0
  install_wrapper >/dev/null || true # the launch wrapper keeps these fixes applied
  # Productivity: PCMark kills LibreOffice; Wine's COM service then keeps the dead server's
  # class registration and every later start fails ("Failed to create LibreOffice
  # ServiceManager"). A patched rpcss forgets registrations of exited servers, as Windows does.
  pcmark_rpcss_fix "$pfx" || true # warns itself; independent of the wrappers below
  # Productivity: inside Steam's runtime container LibreOffice's Skia/Vulkan renderer stalls
  # (cold start > 30 s, each edit ~70 s); its classic renderer is fast. Only LibreOffice reads it.
  set_env_line SAL_DISABLESKIA 1
  # Video Editing: ffmpeg needs OpenCL.dll; Media Foundation transcoding (compat/mf) needs
  # the GStreamer MP4 source: Proton's default one can't decode its H.264 (no bitstream filter)
  pcmark_opencl_fix "$pfx" || warn "PCMark 10: OpenCL for Video Editing not installed"
  reg_set "$pfx/user.reg" 'Software\Wine\MediaFoundation' DisableGstByteStreamHandler dword:00000000
  s32="$pfx/drive_c/windows/system32"
  wine_dir="$(proton_dir)/files/lib/wine/x86_64-windows"
  for n in "${MF_WRAPPERS[@]}"; do
    [[ -f $wine_dir/$n.dll ]] || {
      warn "Proton's $n.dll not found: PCMark 10 Video Conferencing not fixed"
      return 0
    }
    # never shadow an export we do not forward (a newer Proton may add some)
    extra=$(comm -23 <(python3 -I "$HERE/lib/peexports.py" "$wine_dir/$n.dll" | sort) \
      <(python3 -I "$HERE/lib/peexports.py" "$HERE/compat/$n/$n.dll" | sort))
    if [[ -n $extra ]]; then
      warn "this Proton's $n.dll has exports the PCMark wrapper lacks ($(echo "$extra" | tr "\n" " " | head -c 80)…)"
      ok_all=0
    fi
  done
  if ((ok_all)); then
    for n in "${MF_WRAPPERS[@]}"; do
      install -m644 "$HERE/compat/$n/$n.dll" "$STEAM_ROOT/3dmark-helper-$n.dll"
      rm -f "$s32/$n.dll" # Proton's link to its builtin; Proton restores it on prefix upgrades
      install -m644 "$STEAM_ROOT/3dmark-helper-$n.dll" "$s32/$n.dll"
      install -m644 "$wine_dir/$n.dll" "$s32/${n}_wine.dll"
      reg_set "$pfx/user.reg" 'Software\Wine\DllOverrides' "$n" native,builtin
    done
    # Video Editing: AAC encoder MFT (compat/aacenc), loaded by mf.dll from its own folder
    install -m644 "$HERE/compat/aacenc/aacenc.dll" "$STEAM_ROOT/3dmark-helper-aacenc.dll"
    rm -f "$s32/aacenc.dll"
    install -m644 "$STEAM_ROOT/3dmark-helper-aacenc.dll" "$s32/aacenc.dll"
  else
    warn "PCMark 10 Video Conferencing wrappers not installed (update linux-steam-3dmark-helper)"
  fi
  install_gst_openh264 && set_env_line GST_PLUGIN_PATH_1_0 "$(gst_dir)"
  # Video Editing: mp4mux with a queue per input, so audio and video both reach the file
  # (compat/gst-mp4queue)
  if mkdir -p "$(gst_dir)" && install -m644 "$HERE/compat/gst-mp4queue/libgsthelpermp4mux.so" "$(gst_dir)/"; then
    set_env_line GST_PLUGIN_PATH_1_0 "$(gst_dir)"
  else
    warn "PCMark 10 Video Editing: queued MP4 muxer not installed; its videos will have no audio"
  fi
  # Web Browsing: Wine Mono's Process.CloseMainWindow() kills with exit code -2
  local mono
  mono=$(find "$(proton_dir)/files/share/wine/mono" -maxdepth 1 -name 'wine-mono-*' -type d 2>/dev/null | sort -V | tail -1)
  if [[ -n $mono ]] && WINE_MONO_DIR=$mono PREFIX_MONO_DIR=$pfx/drive_c/windows/mono/mono-2.0 \
    python3 -I "$HERE/lib/monopatch.py" >/dev/null; then
    :
  else
    warn "could not prepare Wine Mono for PCMark 10 (Web Browsing will report exit code -2)"
  fi
  # Web Browsing: Chromium's network/audio/renderer sandboxes need AppContainers (not in Wine)
  local k v
  for k in 'Software\Policies\Chromium' 'Software\Policies\Google\Chrome'; do
    for v in NetworkServiceSandboxEnabled AudioSandboxEnabled RendererAppContainerEnabled; do
      reg_set "$pfx/system.reg" "$k" "$v" dword:00000000
    done
  done
  ((ok_all)) && ok "PCMark 10: Media Foundation, H.264 encoder and Chromium fixes installed"
  return 0
}

# Fetch the CD key without asking: read it from Steam's CD-key dialog (OCR locates the
# key, a click copies it). Works on X11 and on Wayland: the click is an X event sent to
# Steam's XWayland window, which GNOME/KDE do not block (unlike global synthetic input).
# If that fails, the dialog stays open and the user's single click is picked up.
get_key() {
  local id=$1 key
  [[ -n ${CDKEY:-} ]] && {
    echo "$CDKEY"
    return 0
  }
  import_session_env || true
  if command -v tesseract &>/dev/null; then
    local sc=steam
    case $STEAM_KIND in snap) sc="snap run steam" ;; flatpak) sc="flatpak run com.valvesoftware.Steam" ;; esac
    key=$(python3 -I "$HERE/lib/cdkey.py" "$id" --steam-cmd "$sc" --timeout 60 2>/dev/null) && {
      echo "$key"
      return 0
    }
  fi
  warn "Click your $(app_name "$id") key in the Steam window that just opened (one click copies it)." >&2
  steam_cmd "steam://cdkeys/$id" &>/dev/null &
  wait_clipboard_key 300
}

cmd_key() {
  local id
  id=$(app_id "${1:-3dmark}")
  detect_steam || die "Steam not found"
  [[ -z $(app_keyreg "$id") ]] && {
    ok "$(app_name "$id") uses Steam ownership (no CD key needed)"
    return 0
  }
  ensure_prefix "$id"
  local key=${2:-} # an explicit key always replaces the registered one
  if [[ -z $key ]] && has_key "$id"; then
    ok "$(app_name "$id") key already registered"
    return 0
  fi
  [[ -n $key ]] || key=$(existing_key "$id" || true)
  # a key captured from a launch prompt belongs to that app only
  [[ -n $key || $LAUNCH_KEY_APP != "$id" ]] || key=$LAUNCH_KEY
  [[ -n $key ]] || key=$(get_key "$id") || true
  [[ $key =~ ^[0-9A-Z]{2,6}(-[0-9A-Z]{3,6}){3,6}$ ]] || {
    warn "no CD key obtained for $(app_name "$id") — it will open in demo mode"
    return 0
  }
  stop_app "$id"
  wait_prefix_idle "$id"
  local pfx path
  pfx=$(app_prefix "$id")
  while read -r path; do
    reg_set "$pfx/user.reg" "${path#HKEY_CURRENT_USER\\}" KeyCode "$key" # value via env, never in ps
  done < <(app_keyreg "$id")
  has_key "$id" && ok "$(app_name "$id") key registered" || die "could not write the $(app_name "$id") key into the prefix"
}

clipboard() {
  # Steam runs under X11/XWayland, so its copy lands in the X clipboard; Wayland
  # compositors (Mutter, KWin, labwc) sync it to the Wayland one as well.
  local c=""
  command -v xclip &>/dev/null && c=$(xclip -o -selection clipboard 2>/dev/null)
  [[ -z $c ]] && command -v xsel &>/dev/null && c=$(xsel -ob 2>/dev/null)
  [[ -z $c && -n ${WAYLAND_DISPLAY:-} ]] && command -v wl-paste &>/dev/null && c=$(wl-paste -n 2>/dev/null)
  [[ -z $c ]] && command -v qdbus &>/dev/null && c=$(qdbus org.kde.klipper /klipper getClipboardContents 2>/dev/null)
  [[ -z $c ]] && command -v qdbus6 &>/dev/null && c=$(qdbus6 org.kde.klipper /klipper getClipboardContents 2>/dev/null)
  printf '%s' "$c"
}
# A real key looks like 3DM-ICF-XXXXX-XXXXX-XXXXX-XXXXX (older: 4-char groups).
wait_clipboard_key() {
  local t=$1 c
  for _ in $(seq "$t"); do
    c=$(clipboard | tr -d '[:space:]') || true
    [[ $c =~ ^[0-9A-Z]{2,4}(-[0-9A-Z]{3,6}){3,6}$ ]] && {
      echo "$c"
      return 0
    }
    sleep 1
  done
  return 1
}

# App-menu entries + taskbar icon. Proton windows carry WM_CLASS steam_app_<id>,
# so StartupWMClass makes GNOME/XFCE docks show the right icon for the running app.
cmd_shortcuts() {
  detect_steam || die "Steam not found"
  local id name exe desc dir steam_exec
  case $STEAM_KIND in
    snap) steam_exec="snap run steam" ;;
    flatpak) steam_exec="flatpak run com.valvesoftware.Steam" ;;
    *) steam_exec="steam" ;;
  esac
  local appsdir="$HOME/.local/share/applications" icondir="$HOME/.local/share/icons/hicolor/256x256/apps"
  mkdir -p "$appsdir" "$icondir"
  local app
  for app in "${ALL_APPS[@]}"; do
    id=$(app_id "$app")
    name=$(app_name "$id")
    exe=$(app_exe "$id")
    desc="$(app_desc "$id") (Steam, Proton)"
    app_installed "$id" || continue
    dir="$(dirname "$(app_manifest "$id")")/common"
    python3 -I "$HERE/lib/exeicon.py" "$dir/$exe" "$icondir/steam_icon_$id.png" 256 2>/dev/null ||
      warn "could not extract icon for $name"
    cat >"$appsdir/3dmark-helper-$id.desktop" <<EOD
[Desktop Entry]
Type=Application
Name=$name
Comment=$desc
Exec=$steam_exec steam://rungameid/$id
Icon=steam_icon_$id
Terminal=false
Categories=Game;
Keywords=benchmark;gpu;cpu;3dmark;pcmark;ul;futuremark;
StartupWMClass=steam_app_$id
StartupNotify=true
EOD
    chmod +x "$appsdir/3dmark-helper-$id.desktop"
    ok "menu entry: $name"
  done
  update-desktop-database "$appsdir" &>/dev/null || true
  gtk-update-icon-cache -f -t "$HOME/.local/share/icons/hicolor" &>/dev/null || true
  # KDE Plasma caches menus in ksycoca; GNOME/XFCE/LXQt watch the XDG dirs directly.
  local k
  for k in kbuildsycoca6 kbuildsycoca5; do command -v "$k" &>/dev/null && {
    "$k" &>/dev/null || true
    break
  }; done
  xdg-desktop-menu forceupdate &>/dev/null || true
}

# 3DMark tests are Steam DLC that the app normally installs one by one from its UI.
# Steam keeps that selection in appmanifest UserConfig/optionaldlc, so preselect them all.
# IDs from the Steam store (appdetails "dlc" of 223850). Storage Benchmark (30 GB) only with STORAGE=1.
DLC_3DMARK=(
  402290  # Fire Strike, Extreme, Ultra
  496100  # Time Spy
  496101  # Time Spy upgrade (Extreme)
  496102  # Night Raid
  496103  # Port Royal
  2019730 # Speed Way
  2695340 # Steel Nomad, Steel Nomad Light
  1654370 # CPU Profile
  393480  # Sky Diver
  406960  # Cloud Gate
  406950  # Ice Storm
  1276160 # Wild Life, Wild Life Extreme
  2313300 # Solar Bay
  3941790 # Solar Bay Extreme
  407080  # API Overhead feature test
  1498800 # Mesh Shader feature test
  496104  # PCI Express feature test
  1498801 # Sampler Feedback feature test
  556150  # VRS feature test
)
DLC_3DMARK_STORAGE=1322770

cmd_tests() {
  detect_steam || die "Steam not found"
  local m
  m=$(app_manifest $APP_3DMARK) || die "3DMark not installed"
  local want=("${DLC_3DMARK[@]}")
  [[ ${STORAGE:-0} == 1 ]] && want+=("$DLC_3DMARK_STORAGE")
  local cur
  cur=$($VDF get "$m" AppState/UserConfig/optionaldlc 2>/dev/null || true)
  local all
  local cur_ids
  IFS=, read -r -a cur_ids <<<"$cur"
  all=$(printf '%s\n' "${cur_ids[@]}" "${want[@]}" | grep -E '^[0-9]+$' | sort -un | paste -sd,)
  if [[ $all == "$cur" ]]; then ok "all 3DMark tests already selected"; else
    stop_steam
    $VDF set "$m" AppState/UserConfig/optionaldlc "$all"
    sed -i -E 's/("StateFlags"\s+)"4"/\1"6"/' "$m" # 4|2 = installed + update required
    info "Selected ${#want[@]} 3DMark tests for download — starting Steam"
    (steam_cmd -silent &>/tmp/3dmark-helper-steam.log &)
  fi
  # wait for the update to start (StateFlags != 4) and then settle back to 4 (installed)
  local started=0 stable=0 f
  no_proc && return 0 # tests: Steam isn't running, nothing to wait for
  for _ in $(seq 7200); do
    f=$($VDF get "$m" AppState/StateFlags 2>/dev/null || echo 0)
    if [[ $f != 4 ]]; then
      started=1
      stable=0
    else stable=$((stable + 1)); fi
    { [[ $started == 1 ]] || [[ $all == "$cur" ]]; } && ((stable >= 6)) && break
    sleep 5
  done
  ((stable >= 6)) || die "3DMark tests did not finish downloading within 10 h (StateFlags $f): check Steam's Downloads page, then re-run: $0 tests"
  ok "3DMark tests installed: $(find "$(dirname "$m")/common/3DMark/dlc" -mindepth 1 -maxdepth 1 -type d -printf '%f ' 2>/dev/null)"
}

# UL SystemInfo under Proton. Out of the box its COM service (FMSISvc) can't be reached:
#  1. its class is registered only in the 32-bit view (Wow6432Node) -> 64-bit apps get
#     "class not registered" (3DMark 11: "SystemInfo initialization failed");
#  2. when started on demand it asks the SCM to start RpcSs from inside its own start
#     and Wine fails that nested start;
#  3. the typelib used for 32/64-bit marshaling has only a win32 entry.
# fix: mirror the classes to the 64-bit view, auto-start RpcSs, add the win64 typelib entry.
SI_TYPELIB='Software\Classes\Typelib\{0E985ACA-E998-460F-B705-8436E606F78C}\1.0\0'
si_fix_prefix() {
  local id=$1 pfx sys W="python3 -I $HERE/lib/winereg.py"
  pfx=$(app_prefix "$id") || return 0
  [[ -d "$pfx/drive_c/Program Files (x86)/Futuremark/SystemInfo" ]] || return 0
  sys="$pfx/system.reg"
  stop_app "$id"
  wait_prefix_idle "$id"
  $W set "$sys" 'System\ControlSet001\Services\RpcSs' Start dword:00000002
  $W mirror-wow64 "$sys" 'Futuremark\SystemInfo' >/dev/null
  local lib
  lib=$($W get "$sys" "$SI_TYPELIB\\win32" @ 2>/dev/null || true)
  [[ -n $lib ]] && $W set "$sys" "$SI_TYPELIB\\win64" @ "$lib"
  # SystemInfo's scanner is started by its service with the Windows system environment
  # only, so Proton's settings don't reach it:
  # - it gets Wine's own DirectDraw, which (via wined3d) deadlocks on the loader lock
  #   while a game runs, so the scan before a benchmark never finishes: off;
  # - CUDA (Proton's nvcuda) hangs the 32-bit scanner: off;
  # - DXVK hides an NVIDIA GPU unless DXVK_ENABLE_NVAPI=1, so NVAPI finds none and UL
  #   shows "Generic VGA". The scanner runs from C:\windows, so a dxvk.conf there
  #   (dxgi.hideNvidiaGpu = False) reaches it and nothing else; NVAPI is allowed for the
  #   scanner programs only (the service gets none).
  local exe dll conf="$pfx/drive_c/windows/dxvk.conf" nv=""
  detect_gpus
  if has_gpu 10de; then
    nv="native,builtin"
    printf '%s\n' '# linux-steam-3dmark-helper: SystemInfo (started from C:\windows) sees the NVIDIA GPU' \
      'dxgi.hideNvidiaGpu = False' >"$conf"
  elif grep -qs linux-steam-3dmark-helper "$conf"; then
    rm -f "$conf"
  fi
  for exe in "${SI_EXES[@]}"; do
    for dll in ddraw nvcuda; do
      WINEREG_VALUE="" $W set "$pfx/user.reg" "Software\\Wine\\AppDefaults\\$exe\\DllOverrides" "$dll" -
    done
    for dll in nvapi nvapi64; do
      case $exe in
        FMSIScan.exe | EasyFMSI.exe) WINEREG_VALUE=$nv $W set "$pfx/user.reg" "Software\\Wine\\AppDefaults\\$exe\\DllOverrides" "$dll" - ;;
        *) WINEREG_VALUE="" $W set "$pfx/user.reg" "Software\\Wine\\AppDefaults\\$exe\\DllOverrides" "$dll" - ;;
      esac
    done
  done
  ok "$(app_name "$id"): SystemInfo service made reachable"
  si_hw_fix "$pfx"
  if [[ $(app_family "$id") == 3dmark ]]; then choros_patch "$id"; fi
}

# Hardware details for UL SystemInfo (32-bit), see compat/{wtsapi32,wine,wine-nvml}:
# - memory modules: Wine's Win32_PhysicalMemory is one fixed row and its SMBIOS table has no
#   memory devices. A patched wbemprox lists the SMBIOS memory devices, and the wtsapi32
#   wrapper gives SystemInfo the machine's real SMBIOS table (root-only: copied once, sudo);
# - NVIDIA: 32-bit NVML for Proton's NVAPI (core count, board vendor, sensors).
# Copies are kept in the Steam folder; the launch wrapper restores them after Proton or
# prefix updates.
si_hw_fix() { # PREFIX
  local pfx=$1 W="python3 -I $HERE/lib/winereg.py" w64 wine32 exe dll extra smbios
  w64="$pfx/drive_c/windows/syswow64"
  wine32="$(proton_dir)/files/lib/wine/i386-windows"
  [[ -d $w64 && -f $wine32/wtsapi32.dll ]] || return 0
  extra=$(comm -23 <(python3 -I "$HERE/lib/peexports.py" "$wine32/wtsapi32.dll" | sort) \
    <(python3 -I "$HERE/lib/peexports.py" "$HERE/compat/wtsapi32/wtsapi32.dll" | sort))
  if [[ -n $extra ]]; then
    warn "SystemInfo: this Proton's wtsapi32.dll has exports the wrapper lacks; memory details skipped"
    return 0
  fi
  install -m644 "$HERE/compat/wtsapi32/wtsapi32.dll" "$STEAM_ROOT/3dmark-helper-wtsapi32.dll"
  install -m644 "$HERE/compat/wine/wbemprox.dll" "$STEAM_ROOT/3dmark-helper-wbemprox.dll"
  rm -f "$w64/wtsapi32.dll" "$w64/wbem/wbemprox.dll"
  install -m644 "$STEAM_ROOT/3dmark-helper-wtsapi32.dll" "$w64/wtsapi32.dll"
  install -m644 "$wine32/wtsapi32.dll" "$w64/wtsapi32_wine.dll"
  install -D -m644 "$STEAM_ROOT/3dmark-helper-wbemprox.dll" "$w64/wbem/wbemprox.dll"
  for exe in "${SI_EXES[@]}"; do
    for dll in wtsapi32 wbemprox; do
      WINEREG_VALUE="native,builtin" $W set "$pfx/user.reg" "Software\\Wine\\AppDefaults\\$exe\\DllOverrides" "$dll" -
    done
  done
  smbios="$pfx/drive_c/windows/3dmark-helper-smbios.bin"
  if [[ ! -s $smbios ]]; then
    if smbios_table "$smbios"; then
      ok "SystemInfo: memory module details from the SMBIOS table"
    else
      warn "SystemInfo: SMBIOS table not readable (needs sudo once): memory modules not reported"
    fi
  fi
  detect_gpus
  if has_gpu 10de; then
    install -m644 "$HERE/compat/wine-nvml/nvml.dll" "$STEAM_ROOT/3dmark-helper-nvml.dll"
    install -m644 "$HERE/compat/wine-nvml/nvml.so" "$STEAM_ROOT/3dmark-helper-nvml.so"
    install -m644 "$STEAM_ROOT/3dmark-helper-nvml.dll" "$wine32/nvml.dll"
    install -D -m644 "$STEAM_ROOT/3dmark-helper-nvml.so" "${wine32%-windows}-unix/nvml.so"
    install -m644 "$STEAM_ROOT/3dmark-helper-nvml.dll" "$w64/nvml.dll"
    ok "SystemInfo: 32-bit NVML for NVIDIA details"
  fi
}

# The machine's SMBIOS table in the RawSMBIOSData layout of GetSystemFirmwareTable('RSMB')
smbios_table() { # OUTFILE
  local t
  t=$(mktemp -d)
  # shellcheck disable=SC2024 # only reading needs root; the copy belongs to the user
  if ! sudo cat /sys/firmware/dmi/tables/smbios_entry_point >"$t/ep" 2>/dev/null ||
    ! sudo cat /sys/firmware/dmi/tables/DMI >"$t/dmi" 2>/dev/null; then
    rm -rf "$t"
    return 1
  fi
  python3 -I - "$t/ep" "$t/dmi" "$t/out" <<'PY'
import struct, sys
ep = open(sys.argv[1], "rb").read()
table = open(sys.argv[2], "rb").read()
if ep[:5] == b"_SM3_":
    major, minor, rev = ep[7], ep[8], ep[9]
else:  # _SM_ (2.x)
    major, minor, rev = ep[6], ep[7], 0
open(sys.argv[3], "wb").write(struct.pack("<BBBBI", 0, major, minor, rev, len(table)) + table)
PY
  local rc=$?
  # publish only a complete file, so a failed write is retried next time
  if ((rc == 0)) && mv -f "$t/out" "$1"; then rc=0; else rc=1; fi
  rm -rf "$t"
  return $rc
}
# SystemInfo can't read the CPU's instruction sets under Wine (the CPUID SDK needs a
# kernel driver), so 3DMark would block Time Spy/Night Raid ("CPU does not support
# SSSE3"). On a CPU that has them, lib/chorospatch.py drops that check from the launcher.
SI_EXES=(EasyFMSI.exe FMSIScan.exe FMSISvc.exe FMSIX.exe FMSIDiag.exe FMSICompat.exe)
# patch a jar with a stdin->stdout patcher: a unique temporary file next to it, then
# moved into place (concurrent runs never share a file). Exit 4 = already patched.
patch_jar() { # JAR PATCHER
  local jar=$1 tmp rc=0
  tmp=$(mktemp "$(dirname "$jar")/.choros-XXXXXX.jar") || return 1
  python3 -I "$2" <"$jar" >"$tmp" || rc=$?
  if ((rc == 0)); then
    chmod --reference="$jar" "$tmp" && mv -f "$tmp" "$jar"
  else
    rm -f "$tmp"
    ((rc == 4))
  fi
}
choros_patch() {
  local m jar
  grep -qw ssse3 /proc/cpuinfo && grep -qw sse4_2 /proc/cpuinfo || return 0
  m=$(app_manifest "${1:-$APP_3DMARK}") || return 0
  jar="$(dirname "$m")/common/$(app_dir "${1:-$APP_3DMARK}")/bin/x64/choros.jar"
  [[ -f $jar ]] || return 0
  if patch_jar "$jar" "$HERE/lib/chorospatch.py"; then
    ok "3DMark: CPU instruction-set check adjusted for SystemInfo under Wine"
  else
    warn "3DMark: launcher changed, CPU check not patched (Time Spy may be blocked with the scan on)"
  fi
}
settings_file() {
  local pfx
  pfx=$(app_prefix "$1") || return 1
  case $1 in
    "$APP_PCMARK10" | "$APP_PCMARK10_DEMO") echo "$pfx/drive_c/users/steamuser/AppData/Local/UL/PCMark 10/app-settings.json" ;;
    "$APP_3DMARK" | "$APP_3DMARK_DEMO") echo "$pfx/drive_c/users/steamuser/AppData/Local/UL/3DMark/app-settings.json" ;;
    *) return 1 ;;
  esac
}
cmd_systeminfo() {
  local si_mode=${1:-fix} app id f
  [[ $si_mode =~ ^(fix|on|off)$ ]] || die "usage: systeminfo fix|on|off"
  detect_steam || die "Steam not found"
  for app in "${ALL_APPS[@]}"; do
    id=$(app_id "$app")
    app_installed "$id" || continue
    si_fix_prefix "$id"
    [[ $si_mode == fix ]] && continue
    f=$(settings_file "$id") || continue
    [[ -f $f ]] || {
      warn "$(app_name "$id"): settings not created yet (launch it once)"
      continue
    }
    stop_app "$id"
    python3 -I "$HERE/lib/appsettings.py" "$f" "$si_mode" >/dev/null && ok "$(app_name "$id"): SystemInfo scan $si_mode"
  done
  [[ $si_mode == fix ]] && return 0
  # remembered for the launch wrapper, which enforces it before every launch
  local envf="$STEAM_ROOT/3dmark-helper.env"
  no_proc || {
    touch "$envf"
    sed -i '/^SI_SCAN=/d' "$envf"
    [[ $si_mode == off ]] && echo "SI_SCAN=off" >>"$envf"
  }
  return 0
}

# Real title bars where the window manager can be told to override the app's
# borderless window: KDE (KWin rule), LXQt X11 (Openbox), LXQt Wayland (labwc).
# GNOME/Mutter can't; XFCE (xfwm4) already does it.
detect_desktop() {
  import_session_env || true
  local d=${XDG_CURRENT_DESKTOP:-}
  case ${d,,} in
    *kde* | *plasma*) echo kde ;;
    *lxqt*) if [[ ${XDG_SESSION_TYPE:-} == wayland ]] || pgrep -x labwc >/dev/null; then echo lxqt-labwc; else echo lxqt-openbox; fi ;;
    *xfce*) echo xfce ;;
    *gnome* | *unity* | *ubuntu*) echo gnome ;;
    *) pgrep -x openbox >/dev/null && echo lxqt-openbox || echo other ;;
  esac
}
cmd_titlebar() {
  local de r
  de=$(detect_desktop)
  case $de in
    kde)
      r=$(python3 -I "$HERE/lib/titlebar.py" kde "${XDG_CONFIG_HOME:-$HOME/.config}/kwinrulesrc")
      { qdbus6 org.kde.KWin /KWin reconfigure || qdbus org.kde.KWin /KWin reconfigure ||
        dbus-send --session --type=method_call --dest=org.kde.KWin /KWin org.kde.KWin.reconfigure; } &>/dev/null || true
      ok "KDE: KWin rule forces a title bar on 3DMark/PCMark windows ($r)"
      ;;
    lxqt-openbox)
      r=$(python3 -I "$HERE/lib/titlebar.py" openbox "${XDG_CONFIG_HOME:-$HOME/.config}/openbox/lxqt-rc.xml")
      openbox --reconfigure &>/dev/null || true
      ok "LXQt (Openbox): title bar rule added ($r)"
      ;;
    lxqt-labwc)
      r=$(python3 -I "$HERE/lib/titlebar.py" labwc "${XDG_CONFIG_HOME:-$HOME/.config}/labwc/rc.xml")
      labwc --reconfigure &>/dev/null || true
      ok "LXQt (labwc): title bar rule added ($r)"
      ;;
    xfce) ok "XFCE: xfwm4 already draws title bars" ;;
    gnome) warn "GNOME can't add a title bar to 3DMark's borderless window: Super+H minimise, Super+↑ maximise, Alt+F4 close" ;;
    *) warn "unknown desktop '${XDG_CURRENT_DESKTOP:-?}': no title-bar rule written" ;;
  esac
}

cmd_logs() {
  detect_steam || die "Steam not found"
  local out
  out="$HOME/3dmark-helper-logs-$(date +%Y%m%d-%H%M%S).tar.gz"
  local tmp
  tmp=$(mktemp -d)
  cmd_doctor >"$tmp/doctor.txt" 2>&1 || true
  local id pfx
  for id in $APP_3DMARK $APP_3DMARK_DEMO $APP_3DMARK11 $APP_PCMARK10 $APP_PCMARK10_DEMO; do
    [[ -f $HOME/steam-$id.log ]] && cp "$HOME/steam-$id.log" "$tmp/"
    pfx=$(app_prefix "$id") || continue
    find "$pfx/drive_c/users" \( -path '*3DMark*' -o -path '*PCMark*' \) \( -name '*.log' -o -name '*.txt' -o -name '*.xml' \) -size -5M -exec cp --parents {} "$tmp/" \; 2>/dev/null || true
  done
  tar -C "$tmp" -czf "$out" . && rm -rf "$tmp"
  ok "logs: $out   (set PROTON_LOG=1 in launch options to get steam-<appid>.log in ~)"
}

cmd_install() {
  cmd_deps
  cmd_install_steam
  cmd_login
  cmd_install_apps
  app_installed $APP_3DMARK && cmd_tests
  local app id
  for app in "${ALL_APPS[@]}"; do
    id=$(app_id "$app")
    app_installed "$id" || continue
    cmd_setup "$app"
    cmd_prefix "$app"
    cmd_key "$app"
  done
  cmd_systeminfo on # service + CPU-check + NVAPI fixes for all, scan on
  cmd_shortcuts
  cmd_titlebar
  cmd_doctor || true
  info "Done. Start 3DMark / PCMark from your app menu or Steam. Working tests: Fire Strike, Time Spy, Port Royal (RT GPUs), Night Raid, Sky Diver, Cloud Gate, Ice Storm, CPU Profile, feature tests. See README for the full matrix."
}

usage() {
  cat <<EOF
Usage: $0 [--ask] <command> [args]   (default: fully automatic)
  install                 full guided flow: deps, Steam, login, install apps, configure
  doctor                  check everything and print a pass/fail report
  deps                    install 32-bit Vulkan, OCR/X tools, etc. (sudo)
  install-steam           install Steam if missing
  login                   start Steam and wait for you to log in
  install-apps            install Proton 10 + every owned app (3DMark, 3DMark 11, PCMark 10)
  setup <app>             pin Proton version + set launch options (closes Steam)
  prefix <app>            create Proton prefix + d3dcompiler_43/47
  key <app> [KEY]         fetch the CD key from Steam automatically and register it
  launch-options <app>    print recommended launch options for this machine
  headless                force a display output on monitor-less (VNC) machines so Steam can show windows
  systeminfo fix|on|off   make UL SystemInfo reachable under Proton (always) and toggle 3DMark/PCMark scanning.
                          install uses "on" (also patches 3DMark's CPU check and keeps NVAPI/CUDA
                          away from SystemInfo, see ARCHITECTURE.md); "off" if a scan misbehaves
  tests                   download every 3DMark test that works on Linux (STORAGE=1 adds the 30 GB storage test)
  titlebar                real title bars on KDE (KWin rule) and LXQt (Openbox / labwc rule)
  shortcuts               add 3DMark / 3DMark 11 to the app menu with proper icons
  logs                    bundle diagnostics into ~/3dmark-helper-logs-*.tar.gz
  telemetry status|test   inspect telemetry or send a synthetic connection test
Apps: 3dmark, 3dmark11, pcmark10
Without a paid 3DMark / PCMark 10, the free Steam demos are used (DEMO="3dmark pcmark10" forces them).
Env: PROTON_TOOL=proton_experimental  OSMESA=1 (blank launcher fix)  SKIP_3DMARK11=1  ASSUME_YES=1
Telemetry is enabled by default when configured. See docs/telemetry.md; HELPER_TELEMETRY=0 always disables it.
EOF
}

main() {
  [[ ${1:-} == -y ]] && {
    ASSUME_YES=1
    shift
  }
  [[ ${1:-} == --ask ]] && {
    ASSUME_YES=0
    shift
  }
  local c=${1:-install}
  shift || true
  case $c in
    install | doctor | deps | install-steam | login | install-apps | setup | prefix | key | launch-options | logs | tests | systeminfo | shortcuts | titlebar | headless)
      telemetry_start "$c" "${1:-}"
      ;;
    *) ;; # Help, version, telemetry controls and unknown commands are not reported.
  esac
  case $c in
    telemetry) telemetry_python "${1:-status}" "$VERSION" ;;
    install) cmd_install ;;
    doctor) cmd_doctor ;;
    deps) cmd_deps ;;
    install-steam) cmd_install_steam ;;
    login) cmd_login ;;
    install-apps) cmd_install_apps ;;
    setup) cmd_setup "$@" ;;
    prefix) cmd_prefix "$@" ;;
    key) cmd_key "$@" ;;
    launch-options)
      detect_steam || true
      launch_options "$(app_id "${1:-3dmark}")"
      ;;
    logs) cmd_logs ;;
    tests) cmd_tests ;;
    systeminfo) cmd_systeminfo "$@" ;;
    shortcuts) cmd_shortcuts ;;
    titlebar) cmd_titlebar ;;
    headless) cmd_headless ;;
    -V | --version | version) echo "linux-steam-3dmark-helper $VERSION" ;;
    -h | --help | help) usage ;;
    *)
      usage
      exit 2
      ;;
  esac
}

if [[ ${BASH_SOURCE[0]} == "$0" ]]; then main "$@"; fi
