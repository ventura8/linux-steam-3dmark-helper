# gst-mp4queue: mp4mux with queued inputs

`libgsthelpermp4mux.so` registers the GStreamer element `helpermp4mux`: a bin holding
GStreamer's `mp4mux` with a `queue` in front of each input. It ranks above `mp4mux`, so Wine's
MPEG-4 media sink picks it.

- **Why:** Wine's sink (winegstreamer `wg_muxer`) pushes every stream into the muxer from one
  thread while holding the sink's lock. mp4mux's inputs hold one buffer each, and it only takes
  buffers while every input holds one (then from one input per 250 ms chunk). With audio and
  video, a push into an input that still holds a buffer blocks, and the other stream can
  never be pushed. The queues accept every buffer at once, so both streams reach the file:
  PCMark 10 Video Editing's output gets its audio track.
- **Where:** the helper's GStreamer folder (`$STEAM_ROOT/3dmark-helper-gst`, on
  `GST_PLUGIN_PATH_1_0` through the launch wrapper's env file).
- **Build:** `./build.sh`. It needs only GStreamer and GLib headers (see the script) and
  links by soname. It runs on Proton's GStreamer 1.22 and declares 1.16.
- **License:** LGPL-2.1-or-later.
