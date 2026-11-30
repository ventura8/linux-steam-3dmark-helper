# Wine wbemprox (32-bit, patched) for UL SystemInfo

- **What:** Wine's WMI provider, `wbemprox.dll` (i386), from Proton Experimental's Wine
  ([ValveSoftware/wine](https://github.com/ValveSoftware/wine) branch `experimental_11.0`,
  commit `4c5e47d409a8012da3c678f09650acef4a7a27a1`) with
  [`wbemprox-physicalmemory.patch`](wbemprox-physicalmemory.patch) applied.
- **Why:** Wine's `Win32_PhysicalMemory` is a single fixed row ("Wine", total RAM). The patch
  lists one row per populated SMBIOS memory device (capacity, speed, form factor, type,
  locators, manufacturer, part number, serial, widths), as Windows does.
- **Where it is used:** only by UL SystemInfo's programs in the helper's prefixes (per-app DLL
  override); it is installed as `C:\windows\syswow64\wbem\wbemprox.dll`.
- **Rebuild:** `scripts/build-thirdparty.sh`.
- **License:** LGPL-2.1-or-later ([COPYING.LIB](COPYING.LIB)); the source is the Wine commit above
  plus the patch in this folder.

# Wine rpcss (64-bit, patched) for PCMark 10

- **What:** Wine's COM service, `rpcss.exe` (x86_64), from the same Wine commit with
  [`rpcss-dead-servers.patch`](rpcss-dead-servers.patch) applied.
- **Why:** PCMark 10 kills LibreOffice after each step. Wine's rpcss keeps a killed server's
  class registration, so the next start of LibreOffice through COM fails ("Failed to create
  LibreOffice ServiceManager"). Windows forgets the registrations of a process that exited; the
  patch does the same: it remembers the registering process and drops its entries once it exited.
- **Where it is used:** only in the PCMark 10 prefix, as `C:\windows\system32\rpcss.exe`, and
  only while Proton's own `rpcss.exe` is the build listed in [`rpcss.base.sha256`](rpcss.base.sha256)
  (the launch wrapper checks this at every start and otherwise puts Proton's back).
- **Rebuild:** `scripts/build-thirdparty.sh`.
- **License:** LGPL-2.1-or-later, as above.
