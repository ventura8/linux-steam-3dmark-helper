/*
 * cryptbase.dll wrapper for PCMark 10 under Proton (linux-steam-3dmark-helper).
 *
 * Wine's GetProcessMitigationPolicy is a stub that returns TRUE without writing the result.
 * Firefox (PCMark 10's App Start-up workload) reads ProcessSystemCallDisablePolicy into an
 * uninitialised struct, so it sees stack garbage, concludes win32k is locked down and turns
 * off native event processing: its windows never answer sent messages, and AutoIt (and any
 * other program moving the window) blocks forever.
 *
 * Firefox's mozglue.dll (loaded first by firefox.exe) imports CRYPTBASE.dll, so this DLL
 * initialises before any Firefox code asks. On load
 * it redirects kernelbase!GetProcessMitigationPolicy to a version that reports "no
 * mitigations" (zeroed policy), which is what an unrestricted Windows process gets. Every
 * export is forwarded to Proton's own cryptbase.dll, installed next to it as cryptbase_wine.dll.
 *
 * SPDX-License-Identifier: MIT
 */
#include <windows.h>

static BOOL WINAPI mitigation_policy(HANDLE process, PROCESS_MITIGATION_POLICY policy, void *buffer,
        SIZE_T length)
{
    (void)process;
    (void)policy;
    if (!buffer) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    ZeroMemory(buffer, length);
    return TRUE;
}

static void fix_mitigation_policy(void)
{
    /* mov rax, imm64; jmp rax */
    unsigned char jump[12] = { 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0 };
    HMODULE kernelbase = GetModuleHandleW(L"kernelbase.dll");
    void *target = kernelbase ? (void *)GetProcAddress(kernelbase, "GetProcessMitigationPolicy") : NULL;
    void *impl = (void *)mitigation_policy;
    DWORD old;

    if (!target || !VirtualProtect(target, sizeof(jump), PAGE_EXECUTE_READWRITE, &old)) return;
    memcpy(jump + 2, &impl, sizeof(impl));
    memcpy(target, jump, sizeof(jump));
    VirtualProtect(target, sizeof(jump), old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, sizeof(jump));
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(instance);
        fix_mitigation_policy(); /* only patches code: no loader calls, safe here */
    }
    return TRUE;
}
