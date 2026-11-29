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
