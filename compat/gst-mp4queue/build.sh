#!/usr/bin/env bash
# Build libgsthelpermp4mux.so (committed; rebuild after changing mp4queue.c).
# Needs GStreamer and GLib headers: GST_ROOT is a folder with usr/include (and
# usr/lib/<arch>/glib-2.0/include/glibconfig.h) from libgstreamer1.0-dev and, on
# Ubuntu 26.10, libgio-2.0-dev (Debian 12: libglib2.0-dev), unpacked with apt-get download +
# dpkg-deb -x (no install needed). Links by soname only; it runs in Steam's runtime, whose
# GStreamer is Proton's (1.22): the plugin declares 1.16 and uses no newer API.
set -euo pipefail
cd "$(dirname "$0")"
r=${GST_ROOT:-$HOME/src/gst-dev/root}
inc=(-I"$r/usr/include/gstreamer-1.0" -I"$r/usr/include/glib-2.0" -I"$r/usr/lib/x86_64-linux-gnu/glib-2.0/include")
stub=$(mktemp -d)
trap 'rm -rf "$stub"' EXIT
# link against empty stand-ins: the runtime provides the real libraries
for l in gstreamer-1.0 gobject-2.0 glib-2.0; do
  gcc -shared -o "$stub/lib$l.so.0" -Wl,-soname,"lib$l.so.0" -x c /dev/null
done
gcc -O2 -Wall -fPIC -shared -o libgsthelpermp4mux.so mp4queue.c "${inc[@]}" \
  -Wl,--unresolved-symbols=ignore-all -Wl,--no-as-needed -L"$stub" -l:libgstreamer-1.0.so.0 -l:libgobject-2.0.so.0 -l:libglib-2.0.so.0
strip libgsthelpermp4mux.so
sha256sum libgsthelpermp4mux.so
