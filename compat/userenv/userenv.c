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
 * In LibreOffice (PCMark's App Start-up and Productivity workloads; LibreOffice's sal3.dll
 * imports userenv.dll) it also revokes the COM class objects soffice registered when the
 * process exits. Windows' COM service forgets a dead server's registrations; Wine's keeps
 * them, so the next ObjCreate("com.sun.star.ServiceManager") connects to the dead process
 * and fails instead of starting a new soffice.
 *
 * SPDX-License-Identifier: MIT
 */
#define COBJMACROS
#include <windows.h>
#include <stdio.h>
#include <objbase.h>

HRESULT WINAPI DeriveAppContainerSidFromAppContainerName(const WCHAR *name, PSID *sid)
{
    (void)name;
    if (sid) *sid = NULL;
    return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
}

/* ---- soffice: revoke registered class objects at exit ---- */
typedef HRESULT (WINAPI *register_fn)(REFCLSID, IUnknown *, DWORD, DWORD, DWORD *);
typedef HRESULT (WINAPI *revoke_fn)(DWORD);

/* Proton's combase!CoRegisterClassObject starts with these 12 bytes (eight pushes):
 * relocatable, ending on an instruction boundary. Only patch if they match. */
static const unsigned char expected_prologue[12] =
    { 0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x57, 0x56, 0x53 };
static unsigned char *trampoline;
static revoke_fn revoke;
static DWORD cookies[64];
static LONG cookie_count;

static void revoke_class_objects(void);

/* PCMark kills soffice, so no DLL_PROCESS_DETACH runs, and COM revokes only on the
 * registering (STA) thread. That thread gets a message-only window; before the kill the
 * cryptbase wrapper sends it REVOKE_MSG and the registrations are revoked there. */
#define REVOKE_MSG (WM_APP + 0x3d)
static HWND revoke_window;

static LRESULT WINAPI revoke_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    static LRESULT (WINAPI *def)(HWND, UINT, WPARAM, LPARAM);

    if (msg == REVOKE_MSG) { revoke_class_objects(); return 1; }
    if (!def) def = (void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "DefWindowProcW");
    return def(hwnd, msg, wp, lp);
}

static void create_revoke_window(void)
{
    HMODULE user32 = LoadLibraryW(L"user32.dll");
    ATOM (WINAPI *reg)(const WNDCLASSW *) = (void *)GetProcAddress(user32, "RegisterClassW");
    HWND (WINAPI *create)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID)
        = (void *)GetProcAddress(user32, "CreateWindowExW");
    WNDCLASSW cls = { 0 };

    if (!reg || !create) return;
    cls.lpfnWndProc = revoke_proc;
    cls.hInstance = GetModuleHandleW(NULL);
    cls.lpszClassName = L"3dmark-helper-revoke";
    reg(&cls);
    revoke_window = create(0, cls.lpszClassName, NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, cls.hInstance, NULL);
}

static HRESULT WINAPI register_class_object(REFCLSID clsid, IUnknown *object, DWORD context, DWORD flags,
        DWORD *cookie)
{
    HRESULT hr = ((register_fn)trampoline)(clsid, object, context, flags, cookie);
    LONG i;

    if (SUCCEEDED(hr) && cookie && (context & CLSCTX_LOCAL_SERVER)
            && (i = InterlockedIncrement(&cookie_count) - 1) < (LONG)ARRAYSIZE(cookies))
    {
        cookies[i] = *cookie;
        if (!revoke_window) create_revoke_window();
    }
    return hr;
}

static void hook_class_registration(void)
{
    unsigned char jump[12] = { 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0 }; /* mov rax; jmp rax */
    WCHAR exe[MAX_PATH];
    HMODULE combase;
    unsigned char *target;
    void *addr;
    DWORD old;

    GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (!wcsstr(exe, L"soffice")) return;
    if (!(combase = GetModuleHandleW(L"combase.dll"))) return;
    target = (unsigned char *)GetProcAddress(combase, "CoRegisterClassObject");
    revoke = (revoke_fn)GetProcAddress(combase, "CoRevokeClassObject");
    if (!target || !revoke || memcmp(target, expected_prologue, sizeof(expected_prologue))) return;
    if (!(trampoline = VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE))) return;
    /* trampoline: the original 12 bytes, then jump to target + 12 */
    memcpy(trampoline, target, 12);
    addr = target + 12;
    memcpy(jump + 2, &addr, sizeof(addr));
    memcpy(trampoline + 12, jump, sizeof(jump));
    addr = (void *)register_class_object;
    memcpy(jump + 2, &addr, sizeof(addr));
    if (!VirtualProtect(target, sizeof(jump), PAGE_EXECUTE_READWRITE, &old)) return;
    memcpy(target, jump, sizeof(jump));
    VirtualProtect(target, sizeof(jump), old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, sizeof(jump));
}

static void revoke_class_objects(void)
{
    LONG i, n = cookie_count < (LONG)ARRAYSIZE(cookies) ? cookie_count : (LONG)ARRAYSIZE(cookies);
    char msg[80];

    for (i = 0; i < n; i++)
    {
        HRESULT hr = revoke(cookies[i]);
        snprintf(msg, sizeof(msg), "3dmark-helper: revoke %lx -> %lx\n", cookies[i], hr);
        OutputDebugStringA(msg);
    }
    cookie_count = 0;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(instance);
        hook_class_registration(); /* code patch only: no loader calls, safe here */
    }
    else if (reason == DLL_PROCESS_DETACH && trampoline && revoke)
        revoke_class_objects();
    (void)reserved;
    return TRUE;
}
