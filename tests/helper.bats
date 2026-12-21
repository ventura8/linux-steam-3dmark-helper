#!/usr/bin/env bats
setup() {
  export HELPER_TELEMETRY=0 # Fixture commands must never enter production analytics.
  ROOT="$BATS_TEST_DIRNAME/.."
  TMP="$BATS_TEST_TMPDIR"
  cp "$ROOT"/tests/fixtures/*.vdf "$TMP/"
  VDF="python3 $ROOT/lib/vdfedit.py"
}

@test "compat mapping is created and readable" {
  $VDF compat "$TMP/config.vdf" 223850 proton_10
  run $VDF get "$TMP/config.vdf" InstallConfigStore/Software/Valve/Steam/CompatToolMapping/223850/name
  [ "$output" = proton_10 ]
  [ -f "$TMP/config.vdf.3dmark-helper.bak" ]
}

@test "existing keys are preserved" {
  $VDF compat "$TMP/config.vdf" 205270 proton_experimental
  run $VDF get "$TMP/config.vdf" InstallConfigStore/Software/Valve/Steam/AutoUpdateWindowEnabled
  [ "$output" = 0 ]
}

@test "launch options set case-insensitively under existing app" {
  $VDF launch "$TMP/localconfig.vdf" 223850 'VKD3D_CONFIG=dxr,dxr11 %command%'
  run $VDF get "$TMP/localconfig.vdf" UserLocalConfigStore/Software/Valve/Steam/apps/223850/LaunchOptions
  [ "$output" = 'VKD3D_CONFIG=dxr,dxr11 %command%' ]
  run $VDF get "$TMP/localconfig.vdf" UserLocalConfigStore/Software/Valve/Steam/apps/223850/Playtime
  [ "$output" = 10 ]
  [ "$(grep -ci '"valve"' "$TMP/localconfig.vdf")" = 1 ]
}

@test "launch options with quotes are escaped" {
  $VDF launch "$TMP/localconfig.vdf" 205270 'FOO="a b" %command%'
  run $VDF get "$TMP/localconfig.vdf" UserLocalConfigStore/Software/Valve/Steam/apps/205270/LaunchOptions
  [ "$output" = 'FOO=\"a b\" %command%' ]
}

@test "launch-options: NVIDIA hybrid gets PRIME offload" {
  source "$ROOT/3dmark-helper.sh"
  detect_gpus() { GPU_VENDORS="8086 10de"; }
  run launch_options 223850
  [[ $output == *__NV_PRIME_RENDER_OFFLOAD=1* ]]
  [[ $output == *VKD3D_CONFIG=dxr,dxr11* ]]
}

@test "launch-options: AMD only has no NVIDIA vars" {
  source "$ROOT/3dmark-helper.sh"
  detect_gpus() { GPU_VENDORS="1002"; }
  run launch_options 205270
  [ "$output" = "%command%" ]
}

@test "Experimental is preferred, Proton 10 is the fallback, PROTON_TOOL overrides" {
  source "$ROOT/3dmark-helper.sh"
  app_installed() { [[ $1 == 1493710 ]]; }
  run proton_tool
  [ "$output" = proton_experimental ]
  app_installed() { return 1; }
  run proton_tool
  [ "$output" = proton_10 ]
  PROTON_TOOL=proton_10 run proton_tool
  [ "$output" = proton_10 ]
}

@test "app table: key locations come from Steam appinfo" {
  source "$ROOT/3dmark-helper.sh"
  run app_keyreg 205270
  [ "$output" = 'HKEY_CURRENT_USER\Software\Futuremark\3DMark11' ]
  run app_keyreg 524390
  [ -z "$output" ]
  run app_id pcmark10
  [ "$output" = 524390 ]
}

@test "systeminfo toggle edits app-settings.json" {
  printf '[{"SCAN_SYSTEM_INFO":true,"mutable":true},{"HARDWARE_MONITORING":true}]' >"$TMP/s.json"
  python3 "$ROOT/lib/appsettings.py" "$TMP/s.json" off
  run python3 -c 'import json,sys;d=json.load(open(sys.argv[1]));print(d[0]["SCAN_SYSTEM_INFO"],d[1]["HARDWARE_MONITORING"])' "$TMP/s.json"
  [ "$output" = "False False" ]
  python3 "$ROOT/lib/appsettings.py" "$TMP/s.json" on
  run python3 -c 'import json,sys;d=json.load(open(sys.argv[1]));print(d[0]["SCAN_SYSTEM_INFO"],d[1]["HARDWARE_MONITORING"])' "$TMP/s.json"
  [ "$output" = "True False" ] # monitoring never stops under Proton
}

@test "winereg: set into existing section, create new section, read back" {
  printf 'WINE REGISTRY Version 2\n\n[Software\\\\Wine\\\\DllOverrides] 1700000000\n#time=1\n"*d3d9"="native"\n\n' >"$TMP/u.reg"
  python3 "$ROOT/lib/winereg.py" set "$TMP/u.reg" 'Software\Wine\DllOverrides' '*d3dcompiler_47' 'native,builtin'
  WINEREG_VALUE='3DM-ICF-AAAAA-BBBBB-CCCCC-DDDDD' python3 "$ROOT/lib/winereg.py" set "$TMP/u.reg" 'Software\Futuremark\3DMark11' KeyCode -
  run python3 "$ROOT/lib/winereg.py" get "$TMP/u.reg" 'Software\Wine\DllOverrides' '*d3dcompiler_47'
  [ "$output" = native,builtin ]
  run python3 "$ROOT/lib/winereg.py" get "$TMP/u.reg" 'Software\Wine\DllOverrides' '*d3d9'
  [ "$output" = native ]
  run python3 "$ROOT/lib/winereg.py" get "$TMP/u.reg" 'Software\Futuremark\3DMark11' KeyCode
  [ "$output" = 3DM-ICF-AAAAA-BBBBB-CCCCC-DDDDD ]
  grep -q '^\[Software\\\\Futuremark\\\\3DMark11\] ' "$TMP/u.reg"
}

@test "titlebar: KDE KWin rule is added once and keeps existing rules" {
  printf '[General]\ncount=1\nrules=abc\n\n[abc]\nDescription=mine\n' >"$TMP/kwinrulesrc"
  run python3 "$ROOT/lib/titlebar.py" kde "$TMP/kwinrulesrc"
  [ "$output" = changed ]
  run python3 "$ROOT/lib/titlebar.py" kde "$TMP/kwinrulesrc"
  [ "$output" = unchanged ]
  grep -q '^rules=abc,3dmark-helper-titlebar$' "$TMP/kwinrulesrc"
  grep -q '^count=2$' "$TMP/kwinrulesrc"
  grep -q '^noborderrule=2$' "$TMP/kwinrulesrc"
  grep -q '^Description=mine$' "$TMP/kwinrulesrc"
}

@test "titlebar: Openbox (LXQt) application rule in existing namespaced rc.xml" {
  printf '<?xml version="1.0"?>\n<openbox_config xmlns="http://openbox.org/3.4/rc"><theme><name>Clearlooks</name></theme><applications/></openbox_config>\n' >"$TMP/lxqt-rc.xml"
  run python3 "$ROOT/lib/titlebar.py" openbox "$TMP/lxqt-rc.xml"
  [ "$output" = changed ]
  run python3 "$ROOT/lib/titlebar.py" openbox "$TMP/lxqt-rc.xml"
  [ "$output" = unchanged ]
  python3 -c 'import xml.etree.ElementTree as E,sys; r=E.parse(sys.argv[1]).getroot(); n="{http://openbox.org/3.4/rc}"; a=r.find(n+"applications/"+n+"application"); assert a.get("class")=="steam_app_*" and a.find(n+"decor").text=="yes"; assert r.find(n+"theme/"+n+"name").text=="Clearlooks"' "$TMP/lxqt-rc.xml"
}

@test "titlebar: labwc window rule created from scratch" {
  run python3 "$ROOT/lib/titlebar.py" labwc "$TMP/labwc/rc.xml"
  [ "$output" = changed ]
  grep -q 'identifier="steam_app_\*"' "$TMP/labwc/rc.xml"
  grep -q 'serverDecoration="yes"' "$TMP/labwc/rc.xml"
}

@test "detect_desktop maps XDG_CURRENT_DESKTOP" {
  source "$ROOT/3dmark-helper.sh"
  import_session_env() { :; }
  pgrep() { return 1; }
  XDG_CURRENT_DESKTOP=KDE run detect_desktop
  [ "$output" = kde ]
  XDG_CURRENT_DESKTOP=LXQt XDG_SESSION_TYPE=x11 run detect_desktop
  [ "$output" = lxqt-openbox ]
  XDG_CURRENT_DESKTOP=LXQt XDG_SESSION_TYPE=wayland run detect_desktop
  [ "$output" = lxqt-labwc ]
  XDG_CURRENT_DESKTOP=ubuntu:GNOME run detect_desktop
  [ "$output" = gnome ]
  XDG_CURRENT_DESKTOP=XFCE run detect_desktop
  [ "$output" = xfce ]
}

@test "APP_PROC matches the Wine process, not the Linux launch command" {
  pat=$(grep -o "'^\[A-Za-z\]:\[^/\]\*bin.x64.3DMark\[.\]exe'" "$ROOT/3dmark-helper.sh" | head -1 | tr -d "'")
  [ -n "$pat" ]
  echo 'S:\steamapps\common\3DMark\bin\x64\3DMark.exe' | grep -Eq "$pat"
  ! echo '/bin/bash /x/Steam/3dmark-helper-launch.sh /x/common/3DMark/bin/x64/3DMark.exe' | grep -Eq "$pat"
  ! echo 'c:\windows\system32\steam.exe /x/common/3DMark/bin/x64/3DMark.exe' | grep -Eq "$pat"
}

@test "launch wrapper turns the SystemInfo scan off before launch" {
  d="$TMP/compat/pfx/drive_c/users/steamuser/AppData/Local/UL/3DMark"
  mkdir -p "$d"
  echo '[{"SCAN_SYSTEM_INFO":true},{"HARDWARE_MONITORING":true}]' >"$d/app-settings.json"
  SI_SCAN=off STEAM_COMPAT_DATA_PATH="$TMP/compat" bash "$ROOT/lib/launch-wrapper.sh" true
  run cat "$d/app-settings.json"
  [ "$output" = '[{"SCAN_SYSTEM_INFO":false},{"HARDWARE_MONITORING":false}]' ]
}

@test "launch wrapper writes scan-off settings into PCMark's empty settings file" {
  d="$TMP/compat/pfx/drive_c/users/steamuser/AppData/Local/UL/PCMark 10"
  mkdir -p "$d"
  : >"$d/app-settings-v2.3.2912 s64.json"
  SI_SCAN=off STEAM_COMPAT_DATA_PATH="$TMP/compat" bash "$ROOT/lib/launch-wrapper.sh" true
  run python3 -c 'import json,sys; s=json.load(open(sys.argv[1])); print(s[0]["SCAN_SYSTEM_INFO"], s[1]["HARDWARE_MONITORING"])' "$d/app-settings-v2.3.2912 s64.json"
  [ "$output" = "False False" ]
}

@test "PCMark Media Foundation wrappers forward every listed export" {
  for n in mfplat mf userenv cryptbase version; do
    run python3 -I "$ROOT/lib/peexports.py" "$ROOT/compat/$n/$n.dll"
    [ "$status" -eq 0 ]
    while read -r e; do [[ $output == *"$e"* ]]; done <"$ROOT/compat/$n/exports.txt"
  done
}

@test "Wine Mono patch: CloseMainWindow's TerminateProcess(-2) becomes 0, Kill's -1 stays" {
  run python3 -I -c '
import sys; sys.path.insert(0, sys.argv[1]); import monopatch
tok = b"\x84\x05\x00\x06"
il = b"\x00" * 8 + b"\x15\x28" + tok + b"\x00" * 8 + b"\x06\x1f\xfe\x28" + tok + b"\x00"
out = monopatch.patch_system_dll(il)
assert b"\x15\x28" + tok in out          # Kill untouched
assert b"\x16\x00\x28" + tok in out      # CloseMainWindow fixed
assert b"\x1f\xfe\x28" + tok not in out
print("ok")' "$ROOT/lib"
  [ "$output" = ok ]
}

@test "3DMark launcher patches: CPU check always passes, splash not shown, idempotent" {
  jar="$BATS_TEST_TMPDIR/choros.jar"
  python3 -I - "$jar" <<'PY'
import sys, zipfile
cls = b"\xca\xfe\xba\xbe" + b"\x00" * 16 + b"\x15\x04\x9a\x00\x4a\xb2\x01\x02" + b"\x00" * 8
with zipfile.ZipFile(sys.argv[1], "w") as z:
    z.writestr("META-INF/MANIFEST.MF", "Manifest-Version: 1.0\n")
    z.writestr("com/futuremark/choros/service/ProductStateServiceImpl.class", cls)
    z.writestr("com/futuremark/choros/util/SplashScreen.class", b"\xca\xfe\xba\xbe" + b"\x00" * 8 + b"\x04\xb6\x00\x27\x00")
PY
  run python3 -I "$ROOT/lib/chorospatch.py" --check <"$jar"
  [ "$status" -eq 3 ]
  python3 -I "$ROOT/lib/chorospatch.py" <"$jar" >"$jar.new"
  mv "$jar.new" "$jar"
  run python3 -I "$ROOT/lib/chorospatch.py" --check <"$jar"
  [ "$status" -eq 0 ]
  run python3 -I "$ROOT/lib/chorospatch.py" <"$jar"
  [ "$status" -eq 4 ] # already patched: nothing written
  [ -z "$output" ]
  run python3 -I -c 'import sys, zipfile; d = zipfile.ZipFile(sys.argv[1]).read("com/futuremark/choros/service/ProductStateServiceImpl.class"); print(d[20:28].hex())' "$jar"
  [ "$output" = 04009a004ab20102 ]
  run python3 -I -c 'import sys, zipfile; d = zipfile.ZipFile(sys.argv[1]).read("com/futuremark/choros/util/SplashScreen.class"); print(d[12:16].hex())' "$jar"
  [ "$output" = 03b60027 ] # splash created but not shown
}

@test "launch wrapper leaves the SystemInfo scan setting alone by default" {
  d="$TMP/compat/pfx/drive_c/users/steamuser/AppData/Local/UL/3DMark"
  mkdir -p "$d"
  echo '[{"SCAN_SYSTEM_INFO":true}]' >"$d/app-settings.json"
  STEAM_COMPAT_DATA_PATH="$TMP/compat" bash "$ROOT/lib/launch-wrapper.sh" true
  run cat "$d/app-settings.json"
  [ "$output" = '[{"SCAN_SYSTEM_INFO":true}]' ]
}

@test "launch wrapper keeps the patched rpcss only with the Proton build it was made for" {
  s="$TMP/steam" pr="$TMP/proton" s32="$TMP/compat/pfx/drive_c/windows/system32"
  mkdir -p "$s" "$pr/files/lib/wine/x86_64-windows" "$s32"
  cp "$ROOT/lib/launch-wrapper.sh" "$s/launch.sh"
  printf 'patched' >"$s/3dmark-helper-rpcss.exe"
  printf 'proton-a' >"$pr/files/lib/wine/x86_64-windows/rpcss.exe"
  echo "$(sha256sum <"$pr/files/lib/wine/x86_64-windows/rpcss.exe" | cut -d' ' -f1)  test" >"$s/3dmark-helper-rpcss.base.sha256"
  printf '"rpcss.exe"="native,builtin"\n' >"$TMP/compat/pfx/user.reg"
  ln -s "$pr/files/lib/wine/x86_64-windows/rpcss.exe" "$s32/rpcss.exe"
  STEAM_COMPAT_DATA_PATH="$TMP/compat" bash "$s/launch.sh" "$pr/proton" 2>/dev/null || true
  [ ! -L "$s32/rpcss.exe" ] && [ "$(cat "$s32/rpcss.exe")" = patched ]
  printf 'proton-b' >"$pr/files/lib/wine/x86_64-windows/rpcss.exe" # Proton updated
  STEAM_COMPAT_DATA_PATH="$TMP/compat" bash "$s/launch.sh" "$pr/proton" 2>/dev/null || true
  [ -L "$s32/rpcss.exe" ] && [ "$(cat "$s32/rpcss.exe")" = proton-b ]
}

@test "launch wrapper restores the helper's OpenCL after a Proton update" {
  s="$TMP/steam" pr="$TMP/proton" s32="$TMP/compat/pfx/drive_c/windows/system32"
  mkdir -p "$s" "$pr/files/lib/wine/x86_64-unix" "$pr/files/lib/wine/x86_64-windows" "$s32"
  cp "$ROOT/lib/launch-wrapper.sh" "$s/launch.sh"
  printf 'wrapper' >"$s/3dmark-helper-opencl.dll"
  printf 'pe' >"$s/3dmark-helper-opencl_wine.dll"
  printf 'unix' >"$s/3dmark-helper-opencl.so"
  printf 'pe' >"$s32/opencl_wine.dll"
  printf 'proton-stub' >"$pr/files/lib/wine/x86_64-unix/opencl.so" # as after a Proton update
  ln -s "$pr/files/lib/wine/x86_64-windows/opencl.dll" "$s32/opencl.dll"
  STEAM_COMPAT_DATA_PATH="$TMP/compat" bash "$s/launch.sh" "$pr/proton" 2>/dev/null || true
  [ "$(cat "$pr/files/lib/wine/x86_64-unix/opencl.so")" = unix ]
  [ "$(cat "$pr/files/lib/wine/x86_64-windows/opencl_wine.dll")" = pe ]
  [ ! -L "$s32/opencl.dll" ] && [ "$(cat "$s32/opencl.dll")" = wrapper ]
  [ -d "$pr/files/lib/wine/x86_64-unix/opencl-vendors" ]
}

@test "every prebuilt compat binary the helper installs is tracked in git" {
  cd "$BATS_TEST_DIRNAME/.."
  git rev-parse --git-dir >/dev/null 2>&1 || skip "not a git checkout"
  local f n missing=()
  while read -r f; do
    if [[ $f == *'$n'* ]]; then
      for n in mfplat mf userenv cryptbase version; do
        git ls-files --error-unmatch "${f//\$n/$n}" >/dev/null 2>&1 || missing+=("${f//\$n/$n}")
      done
    else
      git ls-files --error-unmatch "$f" >/dev/null 2>&1 || missing+=("$f")
    fi
  done < <(grep -o 'HERE/compat/[^ "]*\.\(so\|dll\|exe\)' 3dmark-helper.sh | sed 's|^HERE/||' | sort -u)
  [ ${#missing[@]} -eq 0 ] || {
    printf 'untracked: %s\n' "${missing[@]}"
    false
  }
}
