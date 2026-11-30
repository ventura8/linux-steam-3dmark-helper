/*
 * version.dll wrapper for PCMark 10 under Proton (linux-steam-3dmark-helper).
 *
 * PCMark 10's Web Browsing workload starts its bundled Chromium with fixed arguments.
 * Chromium's default GPU path (ANGLE on Direct3D 11, i.e. DXVK) often never produces a
 * frame under Proton: the page loads but stays white, requestAnimationFrame never fires and
 * the workload times out. ANGLE's Vulkan backend renders reliably.
 *
 * chrome.exe imports version.dll, so this DLL is initialised before Chromium parses its
 * command line. For PCMark's Chromium browser process (path contains "pcm10-chromium", no
 * --type= switch) it makes GetCommandLineW return the command line plus --use-angle=vulkan;
 * Chromium passes the switch on to its GPU process. Every export is forwarded to Proton's own version.dll,
 * installed next to it as version_wine.dll.
 *
 * SPDX-License-Identifier: MIT
 */
#include <windows.h>

static const WCHAR extra[] = L" --use-angle=vulkan";
static WCHAR *new_cmdline;

static LPWSTR WINAPI get_command_line(void)
{
    return new_cmdline;
}

/* Wine's kernelbase returns a pointer cached at start-up, so redirect GetCommandLineW */
static void redirect_get_command_line(void)
{
    unsigned char jump[12] = { 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0 }; /* mov rax; jmp rax */
    HMODULE kernelbase = GetModuleHandleW(L"kernelbase.dll");
    void *target = kernelbase ? (void *)GetProcAddress(kernelbase, "GetCommandLineW") : NULL;
    void *impl = (void *)get_command_line;
    DWORD old;

    if (!target || !VirtualProtect(target, sizeof(jump), PAGE_EXECUTE_READWRITE, &old)) return;
    memcpy(jump + 2, &impl, sizeof(impl));
    memcpy(target, jump, sizeof(jump));
    VirtualProtect(target, sizeof(jump), old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, sizeof(jump));
}

static void add_chromium_switch(void)
{
    const WCHAR *cmd = GetCommandLineW();
    size_t len;

    /* only PCMark's bundled Chromium, browser process, not already set */
    if (!cmd || !wcsstr(cmd, L"pcm10-chromium") || wcsstr(cmd, L"--type=") || wcsstr(cmd, L"--use-angle"))
        return;
    len = lstrlenW(cmd);
    if (!(new_cmdline = HeapAlloc(GetProcessHeap(), 0, (len + ARRAYSIZE(extra)) * sizeof(WCHAR)))) return;
    memcpy(new_cmdline, cmd, len * sizeof(WCHAR));
    memcpy(new_cmdline + len, extra, sizeof(extra));
    redirect_get_command_line();
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(instance);
        add_chromium_switch(); /* GetModuleHandle/GetProcAddress only: safe here */
    }
    return TRUE;
}
