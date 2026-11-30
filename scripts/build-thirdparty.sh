#!/usr/bin/env bash
# Rebuild the third-party Wine DLLs that the helper gives UL SystemInfo (LGPL-2.1):
#   compat/wine/wbemprox.dll      32-bit Wine wbemprox (Proton Experimental's Wine) with
#                                 compat/wine/wbemprox-physicalmemory.patch applied:
#                                 Win32_PhysicalMemory lists the real SMBIOS memory devices
#   compat/wine/rpcss.exe         64-bit Wine rpcss with compat/wine/rpcss-dead-servers.patch:
#                                 COM forgets the registrations of killed servers (PCMark 10)
#   compat/wine-opencl/opencl_wine.dll, opencl.so
#                                 64-bit Wine OpenCL linked against libOpenCL.so.1 (PCMark 10)
#   compat/wine-nvml/nvml.dll     32-bit wine-nvml (PE side, Wine builtin)
#   compat/wine-nvml/nvml.so      32-bit wine-nvml (unix side, calls libnvidia-ml.so.1)
#   WORKDIR/ffmpeg-aac-mingw      static x86_64 FFmpeg with only its native AAC encoder
#                                 (LGPL-2.1-or-later); compat/build.sh links compat/aacenc with it
#
# usage: scripts/build-thirdparty.sh [WORKDIR]   (default: ~/src; ~1 GB, ~10 min)
# Needs: git, autoconf, flex, bison, gcc-multilib, gcc/g++-mingw-w64-i686 and -x86-64, curl,
#        ocl-icd-opencl-dev (OpenCL headers and libOpenCL), nasm.
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
work=${1:-$HOME/src}
WINE_REPO=https://github.com/ValveSoftware/wine.git
WINE_COMMIT=4c5e47d409a8012da3c678f09650acef4a7a27a1 # experimental_11.0, Proton Experimental Nov 2026
NVML_REPO=https://github.com/Saancreed/wine-nvml.git
NVML_TAG=v0.6
FFMPEG_VERSION=7.1.2
FFMPEG_SHA256=089bc60fb59d6aecc5d994ff530fd0dcb3ee39aa55867849a2bbc4e555f9c304
mkdir -p "$work"

# --- FFmpeg's AAC encoder, static, for compat/aacenc (LGPL build: no --enable-gpl/nonfree) ---
ff="$work/ffmpeg-$FFMPEG_VERSION"
if [[ ! -f $work/ffmpeg-aac-mingw/lib/libavcodec.a ]]; then
  curl -sSfL --proto "=https" --proto-redir "=https" -o "$ff.tar.xz" "https://ffmpeg.org/releases/ffmpeg-$FFMPEG_VERSION.tar.xz"
  echo "$FFMPEG_SHA256  $ff.tar.xz" | sha256sum -c --quiet
  tar -C "$work" -xf "$ff.tar.xz"
  mkdir -p "$ff-build"
  (cd "$ff-build" && "$ff/configure" --prefix="$work/ffmpeg-aac-mingw" --target-os=mingw32 --arch=x86_64 \
    --cross-prefix=x86_64-w64-mingw32- --enable-static --disable-shared --disable-everything \
    --enable-encoder=aac --disable-programs --disable-doc --disable-avdevice --disable-avformat \
    --disable-swscale --disable-postproc --disable-avfilter --disable-swresample --disable-network \
    --disable-autodetect --disable-debug --enable-w32threads >/dev/null &&
    make -j"$(nproc)" >/dev/null && make install >/dev/null)
fi
FFMPEG_AAC="$work/ffmpeg-aac-mingw" bash "$here/compat/build.sh" >/dev/null
sha256sum "$here/compat/aacenc/aacenc.dll"

# --- Wine: wbemprox ---
src="$work/wine-valve" obj="$work/wine-build"
if [[ ! -d $src/.git ]]; then
  git clone -q --filter=blob:none -b experimental_11.0 "$WINE_REPO" "$src"
fi
git -C "$src" checkout -q "$WINE_COMMIT"
git -C "$src" checkout -q -- dlls/wbemprox/builtin.c programs/rpcss/rpcss_main.c
git -C "$src" apply "$here/compat/wine/wbemprox-physicalmemory.patch"
git -C "$src" apply "$here/compat/wine/rpcss-dead-servers.patch"
if [[ ! -f $src/configure ]]; then
  (cd "$src" && tools/make_requests && tools/make_specfiles && autoreconf -fi)
  (cd "$src/dlls/winevulkan" && python3 ./make_vulkan -x vk.xml -X video.xml)
fi
mkdir -p "$obj"
if [[ ! -f $obj/Makefile ]]; then
  (cd "$obj" && "$src/configure" --enable-archs=i386,x86_64 --without-x --without-freetype \
    --without-gstreamer --without-vulkan --without-opengl --without-wayland --without-pulse \
    --without-alsa --without-cups --without-dbus --without-sane --without-gphoto --without-v4l2 \
    --without-usb --without-pcap --without-krb5 --without-gssapi --without-netapi --without-oss \
    --without-udev --without-capi --without-sdl --without-inotify --without-unwind \
    --without-gnutls --without-fontconfig --without-xinerama >configure.log)
fi
make -C "$obj" -j"$(nproc)" dlls/wbemprox/i386-windows/wbemprox.dll \
  programs/rpcss/x86_64-windows/rpcss.exe dlls/opencl/x86_64-windows/opencl.dll \
  dlls/opencl/unix_thunks.o dlls/opencl/unix_wrappers.o dlls/ntdll/ntdll.so tools/wrc/wrc >/dev/null
# OpenCL: configure finds no OpenCL library here, so link the unix side by hand
gcc -m64 -O2 -fPIC -c "$here/compat/wine-opencl/vendors.c" -o "$obj/opencl-vendors.o"
gcc -m64 -o "$here/compat/wine-opencl/opencl.so" -shared -Wl,-Bsymbolic -Wl,-soname,opencl.so -Wl,-z,defs \
  "$obj/dlls/opencl/unix_thunks.o" "$obj/dlls/opencl/unix_wrappers.o" "$obj/opencl-vendors.o" \
  "$obj/dlls/ntdll/ntdll.so" -lOpenCL
strip "$here/compat/wine-opencl/opencl.so"
cp "$obj/dlls/opencl/x86_64-windows/opencl.dll" "$here/compat/wine-opencl/opencl_wine.dll"
# loaded as native modules from the prefix (no unix part): drop Wine's builtin marker
unmark() { # in, out
  python3 -I - "$1" "$2" <<'PY'
import sys
d = bytearray(open(sys.argv[1], "rb").read())
i = d.find(b"Wine builtin DLL")
if i >= 0:
    d[i:i + 16] = bytes(16)
open(sys.argv[2], "wb").write(d)
PY
}
unmark "$obj/dlls/wbemprox/i386-windows/wbemprox.dll" "$here/compat/wine/wbemprox.dll"
x86_64-w64-mingw32-strip -o "$obj/rpcss-stripped.exe" "$obj/programs/rpcss/x86_64-windows/rpcss.exe"
unmark "$obj/rpcss-stripped.exe" "$here/compat/wine/rpcss.exe"

# --- wine-nvml, 32-bit ---
nv="$work/wine-nvml"
[[ -d $nv/.git ]] || git clone -q --depth 1 -b "$NVML_TAG" "$NVML_REPO" "$nv"
git -C "$nv" fetch -q --depth 1 origin tag "$NVML_TAG"
git -C "$nv" checkout -q -f "$NVML_TAG"
(cd "$nv/src" && ./make_nvml >/dev/null)
gcc -m32 -shared -fPIC -O2 -DWINE_UNIX_LIB -I"$nv/src" -I"$obj/include" -I"$src/include" \
  "$nv/src/nvml_unixlib.c" -o "$here/compat/wine-nvml/nvml.so" -ldl
L="$obj/dlls"
"$obj/tools/winegcc/winegcc" --wine-objdir="$obj" -b i686-w64-mingw32 -m32 -shared -O2 -nostdinc \
  -isystem "$(i686-w64-mingw32-gcc -print-file-name=include)" -I"$nv/src" -I"$obj/include" \
  -I"$src/include" -I"$src/include/msvcrt" "$nv/src/nvml.c" "$nv/src/nvml.spec" \
  -o "$here/compat/wine-nvml/nvml.dll" -Wl,--wine-builtin \
  "$L/winecrt0/i386-windows/libwinecrt0.a" "$L/ntdll/i386-windows/libntdll.a" \
  "$L/kernel32/i386-windows/libkernel32.a" "$L/ucrtbase/i386-windows/libucrtbase.a"
strip "$here/compat/wine-nvml/nvml.so"
sha256sum "$here/compat/wine/wbemprox.dll" "$here/compat/wine/rpcss.exe" "$here/compat/wine-opencl/"*.{dll,so} "$here/compat/wine-nvml/nvml.dll" "$here/compat/wine-nvml/nvml.so"
