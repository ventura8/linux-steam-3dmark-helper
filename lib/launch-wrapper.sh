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
  for f in "$STEAM_COMPAT_DATA_PATH"/pfx/drive_c/users/steamuser/AppData/Local/UL/*/app-settings.json; do
    [[ -f $f ]] && sed -i -E 's/"(SCAN_SYSTEM_INFO|HARDWARE_MONITORING)":true/"\1":false/g' "$f"
  done
fi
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
