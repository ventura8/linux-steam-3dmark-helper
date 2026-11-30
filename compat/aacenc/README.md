# AAC encoder MFT for PCMark 10 (aacenc.dll, x86_64)

- **What:** a synchronous Media Foundation transform with the Windows AAC encoder's interface:
  16-bit PCM in (`MFAudioFormat_PCM`, 1 or 2 channels), raw AAC-LC out (`MFAudioFormat_AAC`,
  `MF_MT_AAC_PAYLOAD_TYPE` 0, profile level 0x29, `MF_MT_USER_DATA` = `HEAACWAVEINFO` tail +
  AudioSpecificConfig). Output types: 44100/48000 Hz × 1/2 channels × 12000/16000/20000/24000
  bytes/s. Drain and flush are supported; output time stamps count 1024-sample frames from the
  first input sample.
- **Why:** Wine has no AAC encoder, so PCMark 10 Video Editing's transcodes had no audio track.
- **How it is found:** `compat/mf` (mf.dll) loads `aacenc.dll` from its own folder and registers
  its class factory with `MFTRegisterLocal` (category `MFT_CATEGORY_AUDIO_ENCODER`) when
  `MFTEnumEx` finds no AAC encoder. Installed only into PCMark 10's prefix (`system32`).
- **Encoder:** FFmpeg's native `aac` encoder, FFmpeg 7.1.2 (release tarball, SHA-256 pinned in
  `scripts/build-thirdparty.sh`), configured `--disable-everything --enable-encoder=aac`, no
  GPL or nonfree parts, linked statically (libavcodec + libavutil). fdk-aac is not used.
- **Rebuild:** `scripts/build-thirdparty.sh` (builds the static FFmpeg into `~/src/ffmpeg-aac-mingw`,
  then runs `compat/build.sh`). `compat/build.sh` alone rebuilds the DLL when that FFmpeg exists.
- **License:** the DLL contains FFmpeg code under LGPL-2.1-or-later ([COPYING.LGPLv2.1](COPYING.LGPLv2.1));
  FFmpeg's source is the release tarball above. `aacenc.c` is MIT. To relink with a modified
  FFmpeg, build FFmpeg with the same options and run `compat/build.sh` with `FFMPEG_AAC` pointing
  at it.
