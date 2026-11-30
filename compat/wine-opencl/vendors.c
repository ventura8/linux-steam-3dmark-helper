/*
 * Linked into the helper's build of Wine's opencl unix library (opencl_wine.so).
 * Under Steam's runtime container the OpenCL loader (ocl-icd) finds no vendor files and
 * Wine processes don't inherit OCL_ICD_VENDORS. When it is unset, point it at the
 * "opencl-vendors" folder the helper installs next to this library; the loader reads it
 * on its first call.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

__attribute__((constructor)) static void opencl_vendors_init(void)
{
    char dir[PATH_MAX];
    Dl_info info;
    char *slash;

    if (getenv("OCL_ICD_VENDORS") || getenv("OCL_ICD_FILENAMES")) return;
    if (!dladdr((void *)opencl_vendors_init, &info) || !info.dli_fname) return;
    if (snprintf(dir, sizeof(dir), "%s", info.dli_fname) >= (int)sizeof(dir)) return;
    if (!(slash = strrchr(dir, '/'))) return;
    if ((size_t)(slash - dir) + sizeof("/opencl-vendors") > sizeof(dir)) return;
    strcpy(slash, "/opencl-vendors");
    setenv("OCL_ICD_VENDORS", dir, 0);
}
