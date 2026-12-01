#!/bin/bash
# Steam launch wrapper installed by linux-steam-3dmark-helper.
# Launch options: APP_PROC='<pgrep pattern of the game exe>' <this file> %command%
#
# Under Proton, UL SystemInfo's scanner (FMSIScan.exe) keeps running after 3DMark /
# 3DMark 11 / PCMark exits. That keeps the Wine session alive, so Steam still shows the
# game as running (and, since an account runs one app at a time, blocks the next launch).
# On Windows the SystemInfo service stops the scanner; here we end the session once the
# game's own executable has exited.
# Optional per-user overrides next to this file, e.g. GAMESCOPE="gamescope -W 2560 -H 1440 --"
# to run the app in a nested gamescope session (scriptable with xdotool on GNOME Wayland).
env_file="$(dirname "$0")/3dmark-helper.env"
# shellcheck source=/dev/null
[[ -f $env_file ]] && . "$env_file"

# 3DMark: keep the launcher's CPU instruction-set check patched after Steam updates
# (lib/chorospatch.py; only on CPUs that really have SSSE3/SSE4.2).
jar=${STEAM_COMPAT_INSTALL_PATH:+$STEAM_COMPAT_INSTALL_PATH/bin/x64/choros.jar}
if [[ -n $jar && -f $jar && -f "$(dirname "$0")/3dmark-helper-chorospatch.py" ]] &&
  grep -qw ssse3 /proc/cpuinfo && grep -qw sse4_2 /proc/cpuinfo; then
  # stdin -> stdout patcher; a unique temporary file next to the jar, then moved into place
  if tmp=$(mktemp "$(dirname "$jar")/.choros-XXXXXX.jar"); then
    if python3 -I "$(dirname "$0")/3dmark-helper-chorospatch.py" <"$jar" >"$tmp" 2>/dev/null; then
      chmod --reference="$jar" "$tmp" && mv -f "$tmp" "$jar"
    fi
    rm -f "$tmp"
  fi
fi

# `3dmark-helper.sh systeminfo off` sets SI_SCAN=off: then keep UL SystemInfo's scan off.
# The app creates app-settings.json with the scan on at first start, so enforce it
# before every launch.
if [[ ${SI_SCAN:-on} == off && -n ${STEAM_COMPAT_DATA_PATH:-} ]]; then
  for f in "$STEAM_COMPAT_DATA_PATH"/pfx/drive_c/users/steamuser/AppData/Local/UL/*/app-settings*.json; do
    [[ -f $f ]] || continue
    if [[ ! -s $f ]]; then
      # PCMark 10 leaves its settings file empty (defaults: scan on); these two entries suffice
      printf '%s' '[{"SCAN_SYSTEM_INFO":false,"mutable":true,"group":"help_systeminfo","onChange":{"disableIfEqual":{"targets":["HARDWARE_MONITORING"],"value":false}},"disabledValue":false,"units":"","info":""},{"HARDWARE_MONITORING":false,"mutable":true,"group":"help_systeminfo","disabledValue":false,"units":"","info":""}]' >"$f"
    else
      sed -i -E 's/"(SCAN_SYSTEM_INFO|HARDWARE_MONITORING)":true/"\1":false/g' "$f"
    fi
  done
fi
# UL SystemInfo (32-bit): keep the helper's wtsapi32 wrapper, patched wbemprox and, on NVIDIA,
# 32-bit NVML in place; Proton updates replace its own files and prefix upgrades re-link DLLs.
h=$(dirname "$0")
w64=${STEAM_COMPAT_DATA_PATH:+$STEAM_COMPAT_DATA_PATH/pfx/drive_c/windows/syswow64}
if [[ -n $w64 && -f $w64/wtsapi32_wine.dll && -f $h/3dmark-helper-wtsapi32.dll ]]; then
  for a in "$@"; do
    p=${a%/proton}/files/lib/wine
    [[ $a == */proton && -d $p ]] || continue
    if [[ -f $p/i386-windows/wtsapi32.dll ]] && ! cmp -s "$p/i386-windows/wtsapi32.dll" "$w64/wtsapi32_wine.dll"; then
      install -m644 "$p/i386-windows/wtsapi32.dll" "$w64/wtsapi32_wine.dll"
    fi
    if [[ -f $h/3dmark-helper-nvml.dll ]]; then
      cmp -s "$h/3dmark-helper-nvml.dll" "$p/i386-windows/nvml.dll" || install -m644 "$h/3dmark-helper-nvml.dll" "$p/i386-windows/nvml.dll"
      cmp -s "$h/3dmark-helper-nvml.so" "$p/i386-unix/nvml.so" || install -m644 "$h/3dmark-helper-nvml.so" "$p/i386-unix/nvml.so"
    fi
  done
  for f in wtsapi32.dll:wtsapi32.dll wbem/wbemprox.dll:wbemprox.dll nvml.dll:nvml.dll; do
    dst=$w64/${f%%:*} src=$h/3dmark-helper-${f##*:}
    [[ -f $src ]] || continue
    if [[ -L $dst ]] || ! cmp -s "$src" "$dst"; then rm -f "$dst" && install -m644 "$src" "$dst"; fi
  done
fi
# PCMark 10 Productivity: keep the helper's rpcss.exe (forgets COM servers that were killed)
# while Proton's own rpcss.exe is the build it was made from; otherwise put Proton's back.
h=$(dirname "$0")
s32=${STEAM_COMPAT_DATA_PATH:+$STEAM_COMPAT_DATA_PATH/pfx/drive_c/windows/system32}
if [[ -n $s32 && -f $h/3dmark-helper-rpcss.exe && -f $h/3dmark-helper-rpcss.base.sha256 ]] &&
  grep -q 'rpcss.exe"=' "$STEAM_COMPAT_DATA_PATH/pfx/user.reg" 2>/dev/null; then
  for a in "$@"; do
    w=${a%/proton}/files/lib/wine/x86_64-windows/rpcss.exe
    [[ $a == */proton && -f $w ]] || continue
    if grep -q "^$(sha256sum "$w" | cut -d' ' -f1) " "$h/3dmark-helper-rpcss.base.sha256"; then
      cmp -s "$h/3dmark-helper-rpcss.exe" "$s32/rpcss.exe" || { rm -f "$s32/rpcss.exe" && install -m644 "$h/3dmark-helper-rpcss.exe" "$s32/rpcss.exe"; }
    elif cmp -s "$h/3dmark-helper-rpcss.exe" "$s32/rpcss.exe"; then
      rm -f "$s32/rpcss.exe" && ln -s "$w" "$s32/rpcss.exe"
    fi
  done
fi
# PCMark 10 Video Editing: keep the helper's Wine OpenCL next to Proton's DLLs (Proton
# updates replace opencl.so) and the native OpenCL.dll forwarder in the prefix.
s32=${STEAM_COMPAT_DATA_PATH:+$STEAM_COMPAT_DATA_PATH/pfx/drive_c/windows/system32}
if [[ -n $s32 && -f $s32/opencl_wine.dll && -f $h/3dmark-helper-opencl.so ]]; then
  for a in "$@"; do
    p=${a%/proton}/files/lib/wine
    [[ $a == */proton && -d $p/x86_64-unix ]] || continue
    cmp -s "$h/3dmark-helper-opencl.so" "$p/x86_64-unix/opencl.so" || install -m644 "$h/3dmark-helper-opencl.so" "$p/x86_64-unix/opencl.so"
    cmp -s "$h/3dmark-helper-opencl_wine.dll" "$p/x86_64-windows/opencl_wine.dll" ||
      install -m644 "$h/3dmark-helper-opencl_wine.dll" "$p/x86_64-windows/opencl_wine.dll"
    mkdir -p "$p/x86_64-unix/opencl-vendors"
    # the helper's prepared copy (vendor files + preload list), else the host's vendor files
    vend=$h/3dmark-helper-opencl-vendors
    [[ -d $vend ]] || vend=/etc/OpenCL/vendors
    for icd in "$vend"/*; do
      [[ -f $icd ]] && { cmp -s "$icd" "$p/x86_64-unix/opencl-vendors/${icd##*/}" || install -m644 "$icd" "$p/x86_64-unix/opencl-vendors/"; }
    done
  done
  if [[ -L $s32/opencl.dll ]] || ! cmp -s "$h/3dmark-helper-opencl.dll" "$s32/opencl.dll"; then
    rm -f "$s32/opencl.dll" && install -m644 "$h/3dmark-helper-opencl.dll" "$s32/opencl.dll"
  fi
fi
# PCMark 10 Video Conferencing: keep the Media Foundation wrappers in place (Proton re-links
# its own DLLs on prefix upgrades) and their copies of Proton's DLLs current.
s32=${STEAM_COMPAT_DATA_PATH:+$STEAM_COMPAT_DATA_PATH/pfx/drive_c/windows/system32}
for n in mfplat mf userenv cryptbase version; do
  [[ -n $s32 && -f $s32/${n}_wine.dll && -f "$(dirname "$0")/3dmark-helper-$n.dll" ]] || continue
  for a in "$@"; do
    w=${a%/proton}/files/lib/wine/x86_64-windows/$n.dll
    if [[ $a == */proton && -f $w ]] && ! cmp -s "$w" "$s32/${n}_wine.dll"; then
      install -m644 "$w" "$s32/${n}_wine.dll"
    fi
  done
  if [[ -L $s32/$n.dll ]] || ! cmp -s "$(dirname "$0")/3dmark-helper-$n.dll" "$s32/$n.dll"; then
    rm -f "$s32/$n.dll" && install -m644 "$(dirname "$0")/3dmark-helper-$n.dll" "$s32/$n.dll"
  fi
done
# ... and the AAC encoder MFT mf.dll loads from its folder (compat/aacenc)
aac=$(dirname "$0")/3dmark-helper-aacenc.dll
if [[ -n $s32 && -f $s32/mf_wine.dll && -f $aac ]] && ! cmp -s "$aac" "$s32/aacenc.dll"; then
  rm -f "$s32/aacenc.dll" && install -m644 "$aac" "$s32/aacenc.dll"
fi

# PCMark 10's prefix-local Wine Mono mirrors Proton's; drop it if Proton replaced that Wine
# Mono (Wine then uses Proton's own; `3dmark-helper.sh prefix pcmark10` rebuilds it)
m=${STEAM_COMPAT_DATA_PATH:+$STEAM_COMPAT_DATA_PATH/pfx/drive_c/windows/mono/mono-2.0}
if [[ -n $m && -f $m/.source && ! -d $(head -1 "$m/.source") ]]; then rm -rf "$m"; fi

# shellcheck disable=SC2086
${GAMESCOPE:-} "$@" &
child=$!
pattern=${APP_PROC:-}
prefix=${STEAM_COMPAT_DATA_PATH:+$STEAM_COMPAT_DATA_PATH/pfx}

if [[ -n $pattern && -n $prefix ]]; then
  # wait for the game exe to show up (launchers/EULA can take a while), then to exit
  for _ in $(seq 600); do
    pgrep -f "$pattern" >/dev/null && break
    kill -0 "$child" 2>/dev/null || break
    sleep 1
  done
  while pgrep -f "$pattern" >/dev/null; do sleep 2; done
  sleep 5
  for ws in $(pgrep -f '[w]ineserver'); do
    if tr '\0' '\n' <"/proc/$ws/environ" 2>/dev/null | grep -Fxq -e "WINEPREFIX=$prefix" -e "WINEPREFIX=$prefix/"; then
      WINEPREFIX="$prefix" "$(readlink -f "/proc/$ws/exe")" -k 2>/dev/null || true
    fi
  done
fi
wait "$child"
