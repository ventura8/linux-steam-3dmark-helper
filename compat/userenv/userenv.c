/*
 * userenv.dll wrapper for PCMark 10 under Proton (linux-steam-3dmark-helper).
 *
 * PCMark 10's Web Browsing workload starts its bundled Chromium, which delay-loads
 * userenv!DeriveAppContainerSidFromAppContainerName for its sandbox. Wine has no
 * AppContainer support and no such export, so Chromium dies at start-up with a
 * delay-load exception (0xC06D007F). Reporting "not supported", as Windows versions
 * without AppContainers do, lets Chromium run without one. Every other export is
 * forwarded to Proton's own userenv.dll, installed next to it as userenv_wine.dll.
 *
 * SPDX-License-Identifier: MIT
 */
#include <windows.h>

HRESULT WINAPI DeriveAppContainerSidFromAppContainerName(const WCHAR *name, PSID *sid)
{
    (void)name;
    if (sid) *sid = NULL;
    return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
}
