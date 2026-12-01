# Wine OpenCL (64-bit) with an OpenCL library, for PCMark 10

- **What:** Wine's `opencl.dll` (x86_64, PE side) and `opencl.so` (unix side) from Proton
  Experimental's Wine (same commit as `compat/wine`), the unix side linked against
  `libOpenCL.so.1` and with [`vendors.c`](vendors.c) added. Installed next to Proton's own
  DLLs as `opencl_wine.dll` / `opencl.so`; the PCMark 10 prefix gets the helper's native
  `OpenCL.dll` (`compat/opencl`), which forwards to `opencl_wine.dll`.
- **Why:** Proton builds Wine's OpenCL without an OpenCL library and disables it for all games
  (`opencl=n,d`). PCMark 10's Video Editing runs an ffmpeg that links `OpenCL.dll`; without it
  ffmpeg doesn't start (STATUS_DLL_NOT_FOUND) and the workload fails. With it, ffmpeg's OpenCL
  filters run on the GPU, as on Windows.
- **Drivers:** inside Steam's runtime container the OpenCL loader has no vendor list and Wine
  processes don't inherit `OCL_ICD_VENDORS`. `vendors.c` points it at `opencl-vendors/` next
  to the library, where the helper copies the host's `/etc/OpenCL/vendors/*.icd`.
  - NVIDIA's driver is named by soname, and the container imports it.
  - A driver given by absolute path (Intel's `libigdrcl.so`) is mapped to `/run/host`, using
    mapped copies of the vendor files in a temporary folder.
  - Intel's driver loads its kernel compiler (`libigc.so.2`, `libigdfcl.so.2`) by name, which
    the container can't resolve. The helper lists those host libraries and their dependencies
    in `opencl-vendors/preload`, and `vendors.c` loads them first: the container's copy of a
    library when it has one, else the host's.
  - `deps` installs the GPU's OpenCL driver: `intel-opencl-icd`, `mesa-opencl-icd` (AMD), or
    `libnvidia-compute-<ver>`.
- **Rebuild:** `scripts/build-thirdparty.sh`.
- **License:** LGPL-2.1-or-later ([../wine/COPYING.LIB](../wine/COPYING.LIB)); source: the Wine commit
  plus `vendors.c`.
