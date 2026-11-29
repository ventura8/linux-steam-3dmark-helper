#!/usr/bin/env bash
# Build the PCMark 10 Media Foundation wrappers (x86_64, MinGW):
#   compat/mfplat/mfplat.dll  forwards to mfplat_wine.dll (Proton's mfplat)
#   compat/mf/mf.dll          forwards to mf_wine.dll     (Proton's mf)
#   compat/userenv/userenv.dll forwards to userenv_wine.dll (Proton's userenv)
#   compat/cryptbase/cryptbase.dll forwards to cryptbase_wine.dll (Proton's cryptbase)
#   compat/version/version.dll forwards to version_wine.dll (Proton's version)
# The DLLs are committed so users need no cross compiler; CI rebuilds them from source.
# exports.txt in each folder lists what is forwarded (regenerate with lib/peexports.py).
set -euo pipefail
cd "$(dirname "$0")"
CC=${CC:-x86_64-w64-mingw32-gcc}
DLLTOOL=${DLLTOOL:-x86_64-w64-mingw32-dlltool}

build() { # name, own exports, functions the wrapper imports from <name>_wine.dll
  local name=$1 own=$2 imports=$3 b="$1/build"
  mkdir -p "$b"
  {
    echo "LIBRARY $name.dll"
    echo "EXPORTS"
    for f in $own; do echo "  $f"; done
    while read -r f; do echo "  $f=${name}_wine.$f"; done <"$name/exports.txt"
  } >"$b/$name.def"
  {
    echo "LIBRARY ${name}_wine.dll"
    echo "EXPORTS"
    for f in $imports; do echo "  wine_$f == $f"; done
  } >"$b/${name}_wine.def"
  "$DLLTOOL" -d "$b/${name}_wine.def" -l "$b/lib${name}_wine.a"
  "$CC" -O2 -shared -s -Wl,--no-insert-timestamp -Wl,--enable-stdcall-fixup \
    -o "$name/$name.dll" "$name"/*.c "$b/$name.def" "$b/lib${name}_wine.a" -luuid -lmfuuid -lole32 -lntdll
  sha256sum "$name/$name.dll"
}

build mfplat "MFCreateVideoMediaTypeFromBitMapInfoHeaderEx MFCreateEventQueue" \
  "MFCreateVideoMediaTypeFromSubtype MFGetStrideForBitmapInfoHeader MFCalculateImageSize MFCreateEventQueue MFCreateMediaEvent"
build mf "MFCreateTopoLoader MFGetService MFCreateMediaSession" "MFCreateTopoLoader MFCreateTopologyNode MFGetTopoNodeCurrentType MFGetService MFCreateMediaSession"
build userenv "DeriveAppContainerSidFromAppContainerName" ""
build cryptbase "" ""
build version "" ""
