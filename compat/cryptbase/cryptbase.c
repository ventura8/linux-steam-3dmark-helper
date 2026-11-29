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

ULONG WINAPI RtlNtStatusToDosError(LONG status);

static BOOL WINAPI mitigation_policy(HANDLE process, PROCESS_MITIGATION_POLICY policy, void *buffer,
        SIZE_T length)
{
    (void)process;
    (void)policy;
    if (!buffer) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    ZeroMemory(buffer, length);
    return TRUE;
}

/* Wine Mono's Process.CloseMainWindow() is a stub that terminates the process (the
 * helper's prefix-local Wine Mono makes it exit code 0, see lib/monopatch.py). On Windows
 * it posts WM_CLOSE and the program shuts down cleanly. PCMark's App Start-up closes
 * LibreOffice that way; killed, soffice leaves a stale COM registration and the next start
 * fails ("failed to create a ServiceManager"). In .NET processes, TerminateProcess(other
 * process, 0) therefore first asks the process's top-level windows to close and waits;
 * only if it is still running after that is it terminated. */
static LONG (WINAPI *nt_terminate)(HANDLE, LONG);

struct close_ctx
{
    DWORD pid;
    int posted;
};

/* user32 is resolved when needed: this DLL loads very early in every process */
static DWORD (WINAPI *p_GetWindowThreadProcessId)(HWND, DWORD *);
static BOOL (WINAPI *p_IsWindowVisible)(HWND);
static HWND (WINAPI *p_GetWindow)(HWND, UINT);
static BOOL (WINAPI *p_PostMessageW)(HWND, UINT, WPARAM, LPARAM);
static BOOL (WINAPI *p_EnumWindows)(WNDENUMPROC, LPARAM);
static HWND (WINAPI *p_FindWindowExW)(HWND, HWND, LPCWSTR, LPCWSTR);
static LRESULT (WINAPI *p_SendMessageTimeoutW)(HWND, UINT, WPARAM, LPARAM, UINT, UINT, PDWORD_PTR);

static BOOL load_user32(void)
{
    HMODULE user32 = LoadLibraryW(L"user32.dll");

    if (!user32) return FALSE;
    p_GetWindowThreadProcessId = (void *)GetProcAddress(user32, "GetWindowThreadProcessId");
    p_IsWindowVisible = (void *)GetProcAddress(user32, "IsWindowVisible");
    p_GetWindow = (void *)GetProcAddress(user32, "GetWindow");
    p_PostMessageW = (void *)GetProcAddress(user32, "PostMessageW");
    p_EnumWindows = (void *)GetProcAddress(user32, "EnumWindows");
    p_FindWindowExW = (void *)GetProcAddress(user32, "FindWindowExW");
    p_SendMessageTimeoutW = (void *)GetProcAddress(user32, "SendMessageTimeoutW");
    return p_FindWindowExW && p_SendMessageTimeoutW && p_GetWindowThreadProcessId && p_IsWindowVisible && p_GetWindow && p_PostMessageW && p_EnumWindows;
}

static BOOL CALLBACK close_window(HWND hwnd, LPARAM param)
{
    struct close_ctx *ctx = (struct close_ctx *)param;
    DWORD pid = 0;

    p_GetWindowThreadProcessId(hwnd, &pid);
    if (pid == ctx->pid && p_IsWindowVisible(hwnd) && !p_GetWindow(hwnd, GW_OWNER))
    {
        p_PostMessageW(hwnd, WM_CLOSE, 0, 0);
        ctx->posted++;
    }
    return TRUE;
}

/* PCMark kills LibreOffice (exit code 1) after each start-up; it gets a WM_CLOSE first */
static BOOL is_soffice(HANDLE process)
{
    WCHAR path[MAX_PATH];
    DWORD len = MAX_PATH;

    return QueryFullProcessImageNameW(process, 0, path, &len) && wcsstr(path, L"soffice");
}

/* ask the userenv wrapper in the target (soffice) to revoke its COM class objects */
static void revoke_remote_classes(DWORD pid)
{
    HWND hwnd = NULL;
    DWORD owner;
    DWORD_PTR result;

    while ((hwnd = p_FindWindowExW(HWND_MESSAGE, hwnd, L"3dmark-helper-revoke", NULL)))
    {
        owner = 0;
        p_GetWindowThreadProcessId(hwnd, &owner);
        if (owner == pid) p_SendMessageTimeoutW(hwnd, WM_APP + 0x3d, 0, 0, SMTO_ABORTIFHUNG, 3000, &result);
    }
}

static BOOL WINAPI terminate_process(HANDLE process, UINT code)
{
    LONG status;

    if (process && GetModuleHandleW(L"mscoree.dll") && (!code || is_soffice(process)))
    {
        struct close_ctx ctx = { GetProcessId(process), 0 };
        HANDLE wait;

        if (ctx.pid && ctx.pid != GetCurrentProcessId() && load_user32())
        {
            if (is_soffice(process)) revoke_remote_classes(ctx.pid);
            p_EnumWindows(close_window, (LPARAM)&ctx);
            if (ctx.posted && (wait = OpenProcess(SYNCHRONIZE, FALSE, ctx.pid)))
            {
                DWORD r = WaitForSingleObject(wait, 8000);
                CloseHandle(wait);
                if (r == WAIT_OBJECT_0) return TRUE;
            }
        }
    }
    if ((status = nt_terminate(process, (LONG)code)) < 0)
    {
        SetLastError(RtlNtStatusToDosError(status));
        return FALSE;
    }
    return TRUE;
}

static void redirect(HMODULE module, const char *name, void *impl)
{
    /* mov rax, imm64; jmp rax */
    unsigned char jump[12] = { 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0 };
    void *target = module ? (void *)GetProcAddress(module, name) : NULL;
    DWORD old;

    if (!target || !VirtualProtect(target, sizeof(jump), PAGE_EXECUTE_READWRITE, &old)) return;
    memcpy(jump + 2, &impl, sizeof(impl));
    memcpy(target, jump, sizeof(jump));
    VirtualProtect(target, sizeof(jump), old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, sizeof(jump));
}

static void install_fixes(void)
{
    HMODULE kernelbase = GetModuleHandleW(L"kernelbase.dll");

    redirect(kernelbase, "GetProcessMitigationPolicy", (void *)mitigation_policy);
    nt_terminate = (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtTerminateProcess");
    if (nt_terminate) redirect(kernelbase, "TerminateProcess", (void *)terminate_process);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(instance);
        install_fixes(); /* only patches code: no loader calls, safe here */
    }
    return TRUE;
}
