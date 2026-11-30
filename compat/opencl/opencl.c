/*
 * OpenCL.dll for PCMark 10 under Proton (linux-steam-3dmark-helper).
 *
 * Proton disables Wine's OpenCL for every game (WINEDLLOVERRIDES opencl=n,d) and builds it
 * without an OpenCL library, so programs that link OpenCL.dll, such as PCMark 10's ffmpeg,
 * don't start (STATUS_DLL_NOT_FOUND). This native OpenCL.dll forwards every export to
 * opencl_wine.dll: Wine's OpenCL built against libOpenCL.so.1 (compat/wine-opencl), which
 * the helper installs next to Proton's own DLLs. The OpenCL loader then finds the GPU
 * drivers through OCL_ICD_VENDORS.
 *
 * SPDX-License-Identifier: MIT
 */
#include <windows.h>

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(instance);
    return TRUE;
}
