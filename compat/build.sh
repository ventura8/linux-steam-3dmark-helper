#!/usr/bin/env bash
# Build the PCMark 10 Media Foundation wrappers (x86_64, MinGW):
#   compat/mfplat/mfplat.dll  forwards to mfplat_wine.dll (Proton's mfplat)
#   compat/mf/mf.dll          forwards to mf_wine.dll     (Proton's mf)
#   compat/userenv/userenv.dll forwards to userenv_wine.dll (Proton's userenv)
#   compat/cryptbase/cryptbase.dll forwards to cryptbase_wine.dll (Proton's cryptbase)
#   compat/version/version.dll forwards to version_wine.dll (Proton's version)
#   compat/opencl/opencl.dll   native OpenCL.dll, forwards to opencl_wine.dll (compat/wine-opencl)
#   compat/wtsapi32/wtsapi32.dll (32-bit) forwards to wtsapi32_wine.dll; gives UL SystemInfo the real SMBIOS table
#   compat/aacenc/aacenc.dll   AAC encoder MFT (FFmpeg's aac encoder, static); built only when the
#                              static FFmpeg from scripts/build-thirdparty.sh is in $FFMPEG_AAC
# The DLLs are committed so users need no cross compiler; CI rebuilds them from source.
# exports.txt in each folder lists what is forwarded (regenerate with lib/peexports.py).
set -euo pipefail
cd "$(dirname "$0")"
CC=${CC:-x86_64-w64-mingw32-gcc}
DLLTOOL=${DLLTOOL:-x86_64-w64-mingw32-dlltool}

build() { # name, own exports, functions the wrapper imports from <name>_wine.dll
  # ARCH=i686 builds a 32-bit wrapper (for 32-bit programs such as UL SystemInfo)
  local name=$1 own=$2 imports=$3 b="$1/build" cc=$CC dlltool=$DLLTOOL
  if [[ ${ARCH:-} == i686 ]]; then cc=i686-w64-mingw32-gcc dlltool=i686-w64-mingw32-dlltool; fi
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
  "$dlltool" -d "$b/${name}_wine.def" -l "$b/lib${name}_wine.a"
  "$cc" -O2 -shared -s -Wl,--no-insert-timestamp -Wl,--enable-stdcall-fixup \
    -o "$name/$name.dll" "$name"/*.c "$b/$name.def" "$b/lib${name}_wine.a" -luuid -lmfuuid -lole32 -lntdll -lmfplat -lshlwapi
  sha256sum "$name/$name.dll"
}

build mfplat "MFCreateVideoMediaTypeFromBitMapInfoHeaderEx MFCreateEventQueue" \
  "MFCreateVideoMediaTypeFromSubtype MFGetStrideForBitmapInfoHeader MFCalculateImageSize MFCreateEventQueue MFCreateMediaEvent"
build opencl "" ""
build mf "MFCreateTopoLoader MFGetService MFCreateMediaSession MFCreateTranscodeProfile MFCreateTranscodeTopology MFTranscodeGetAudioOutputAvailableTypes" \
  "MFCreateTopoLoader MFCreateTopologyNode MFGetTopoNodeCurrentType MFGetService MFCreateMediaSession MFCreateTopology MFCreateMPEG4MediaSink MFTranscodeGetAudioOutputAvailableTypes MFCreateSampleGrabberSinkActivate"
build userenv "DeriveAppContainerSidFromAppContainerName" ""
build cryptbase "" ""
build version "" ""
ARCH=i686 build wtsapi32 "" ""

# AAC encoder MFT: links FFmpeg's native AAC encoder statically (LGPL-2.1-or-later, see
# compat/aacenc/README.md); the static FFmpeg comes from scripts/build-thirdparty.sh
FFMPEG_AAC=${FFMPEG_AAC:-$HOME/src/ffmpeg-aac-mingw}
if [[ -f $FFMPEG_AAC/lib/libavcodec.a ]]; then
  "$CC" -O2 -shared -s -Wl,--no-insert-timestamp -I"$FFMPEG_AAC/include" -o aacenc/aacenc.dll \
    aacenc/aacenc.c aacenc/aacenc.def -L"$FFMPEG_AAC/lib" -lavcodec -lavutil \
    -lmfplat -lmfuuid -luuid -lole32 -lbcrypt -static-libgcc -Wl,-Bstatic -lpthread -Wl,-Bdynamic
  sha256sum aacenc/aacenc.dll
else
  echo "aacenc: no static FFmpeg in $FFMPEG_AAC (scripts/build-thirdparty.sh), keeping the committed DLL"
fi
