/*
 * wtsapi32.dll wrapper (32-bit) for UL SystemInfo under Proton (linux-steam-3dmark-helper).
 *
 * Wine builds the SMBIOS firmware table from /sys/class/dmi/id, which has no memory
 * devices. The real table (/sys/firmware/dmi/tables/DMI) is readable only by root; the
 * helper copies it once (with sudo) into the prefix as C:\windows\3dmark-helper-smbios.bin,
 * already in the RawSMBIOSData layout GetSystemFirmwareTable('RSMB') returns on Windows.
 * With it, the helper's Win32_PhysicalMemory fix in wbemprox reports the real modules.
 *
 * SystemInfo's scanner (FMSIScan.exe) imports WTSAPI32.dll, so this DLL loads into it.
 * In SystemInfo's programs only, kernelbase!GetSystemFirmwareTable is redirected: the
 * 'RSMB' table comes from that file, everything else is asked from Wine as before.
 * Every export is forwarded to Proton's own wtsapi32.dll, copied as wtsapi32_wine.dll.
 *
 * SPDX-License-Identifier: MIT
 */
#include <windows.h>

#define RSMB 0x52534D42 /* 'RSMB' */
#define SystemFirmwareTableInformation 76

typedef LONG(WINAPI *query_fn)(ULONG, void *, ULONG, ULONG *);
static query_fn nt_query;

/* SYSTEM_FIRMWARE_TABLE_INFORMATION */
struct fw_info
{
    ULONG provider;
    ULONG action; /* 1 = get */
    ULONG table_id;
    ULONG length;
    BYTE buffer[1];
};

static UINT WINAPI wine_firmware_table(DWORD provider, DWORD id, void *buffer, DWORD size)
{
    ULONG len = FIELD_OFFSET(struct fw_info, buffer) + size, ret = 0;
    struct fw_info *info = HeapAlloc(GetProcessHeap(), 0, len);
    LONG status;

    if (!info) { SetLastError(ERROR_OUTOFMEMORY); return 0; }
    info->provider = provider;
    info->action = 1;
    info->table_id = id;
    info->length = size;
    status = nt_query(SystemFirmwareTableInformation, info, len, &ret);
    if (status >= 0 || status == (LONG)0xC0000023 /* STATUS_BUFFER_TOO_SMALL */)
        ret = info->length;
    else
        ret = 0;
    if (status >= 0 && buffer) memcpy(buffer, info->buffer, min(size, info->length));
    HeapFree(GetProcessHeap(), 0, info);
    return ret;
}

static UINT WINAPI firmware_table(DWORD provider, DWORD id, void *buffer, DWORD size)
{
    WCHAR path[MAX_PATH];
    HANDLE file;
    DWORD len, got = 0;

    if (provider == RSMB && GetWindowsDirectoryW(path, MAX_PATH - 32))
    {
        lstrcatW(path, L"\\3dmark-helper-smbios.bin");
        file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (file != INVALID_HANDLE_VALUE)
        {
            len = GetFileSize(file, NULL);
            if (len != INVALID_FILE_SIZE && len > 8)
            {
                if (buffer && size >= len && (!ReadFile(file, buffer, len, &got, NULL) || got != len))
                {
                    CloseHandle(file);
                    return wine_firmware_table(provider, id, buffer, size); /* incomplete read */
                }
                CloseHandle(file);
                return len; /* the size needed (or copied), as on Windows */
            }
            CloseHandle(file);
        }
    }
    return wine_firmware_table(provider, id, buffer, size);
}

static void redirect(HMODULE module, const char *name, void *impl)
{
    /* mov eax, imm32; jmp eax */
    unsigned char jump[7] = { 0xb8, 0, 0, 0, 0, 0xff, 0xe0 };
    void *target = module ? (void *)GetProcAddress(module, name) : NULL;
    DWORD old;

    if (!target || !VirtualProtect(target, sizeof(jump), PAGE_EXECUTE_READWRITE, &old)) return;
    memcpy(jump + 1, &impl, sizeof(impl));
    memcpy(target, jump, sizeof(jump));
    VirtualProtect(target, sizeof(jump), old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, sizeof(jump));
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    WCHAR exe[MAX_PATH];

    (void)reserved;
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(instance);
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    /* SystemInfo's programs only (C:\Program Files (x86)\Futuremark\SystemInfo\...) */
    if (!wcsstr(exe, L"\\Futuremark\\SystemInfo\\")) return TRUE;
    nt_query = (query_fn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    if (nt_query) redirect(GetModuleHandleW(L"kernelbase.dll"), "GetSystemFirmwareTable", (void *)firmware_table);
    return TRUE;
}
