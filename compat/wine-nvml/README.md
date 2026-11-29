# wine-nvml (32-bit) for UL SystemInfo

- **What:** [wine-nvml](https://github.com/Saancreed/wine-nvml) `v0.6`, unmodified, built for
  32-bit Windows programs: `nvml.dll` (PE, Wine builtin) and `nvml.so` (unix side, calls the
  driver's 32-bit `libnvidia-ml.so.1`). Upstream ships 64-bit builds only.
- **Why:** UL SystemInfo is 32-bit. With NVML, Proton's NVAPI (dxvk-nvapi) reports the real GPU
  core count, subsystem (board vendor) and sensors to it.
- **Where it is used:** copied into Proton's `files/lib/wine/i386-{windows,unix}` and the
  prefix's `C:\windows\syswow64` (NVIDIA only).
- **Rebuild:** `scripts/build-thirdparty.sh`.
- **License:** LGPL-2.1 ([LICENSE](LICENSE)); source: the upstream tag above.
