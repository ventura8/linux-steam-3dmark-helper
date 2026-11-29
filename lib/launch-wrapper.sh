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

# UL SystemInfo's scan hangs benchmarks ("Collecting System Info") and makes 3DMark
# block Time Spy under Proton, so keep it off unless `3dmark-helper.sh systeminfo on`
# set SI_SCAN=on. The app creates app-settings.json with the scan on at first start,
# so enforce it before every launch.
if [[ ${SI_SCAN:-off} != on && -n ${STEAM_COMPAT_DATA_PATH:-} ]]; then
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
