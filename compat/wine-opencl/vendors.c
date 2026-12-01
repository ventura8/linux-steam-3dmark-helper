/*
 * Linked into the helper's build of Wine's opencl unix library (opencl_wine.so).
 * Under Steam's runtime container the OpenCL loader (ocl-icd) finds no vendor files and
 * Wine processes don't inherit OCL_ICD_VENDORS. The helper installs the host's vendor
 * files in an "opencl-vendors" folder next to this library; when the loader isn't
 * configured already, point it there (OCL_ICD_VENDORS) before its first call.
 *
 * Inside the container the host's /usr is at /run/host/usr: a driver given by absolute
 * path (e.g. Intel's libigdrcl.so) is mapped there. Such a driver can dlopen() further
 * host libraries by name (Intel: its kernel compiler libigc.so.2), which the container
 * can't resolve: the helper lists them in opencl-vendors/preload and they are loaded
 * here first (the container's own copy when it has one, else the host's).
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_LIBS 64

/* a host path as this process sees it: under /run/host when only the host has it */
static void host_path(const char *path, char *out, size_t size)
{
    if (path[0] == '/' && access(path, F_OK) && !access("/run/host", F_OK))
        snprintf(out, size, "/run/host%s", path);
    else
        snprintf(out, size, "%s", path);
}

static void preload(const char *dir)
{
    char file[PATH_MAX], line[PATH_MAX], path[PATH_MAX];
    char *libs[MAX_LIBS];
    int n = 0, left, progress, i;
    FILE *f;

    if (snprintf(file, sizeof(file), "%s/preload", dir) >= (int)sizeof(file)) return;
    if (!(f = fopen(file, "r"))) return;
    while (n < MAX_LIBS && fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '/') libs[n++] = strdup(line);
    }
    fclose(f);
    /* load order unknown: retry until nothing more loads (a library whose own
     * dependencies aren't loaded yet fails and comes back in the next round) */
    for (left = n, progress = 1; left && progress;)
    {
        progress = 0;
        for (i = 0; i < n; i++)
        {
            const char *name;
            if (!libs[i]) continue;
            name = strrchr(libs[i], '/') + 1;
            host_path(libs[i], path, sizeof(path));
            if (dlopen(name, RTLD_NOW | RTLD_GLOBAL) || dlopen(path, RTLD_NOW | RTLD_GLOBAL))
            {
                free(libs[i]);
                libs[i] = NULL;
                left--;
                progress = 1;
            }
        }
    }
    for (i = 0; i < n; i++) free(libs[i]);
}

/* point the loader at the vendor files; when a driver path must be mapped to /run/host,
 * at mapped copies of them in a new temporary folder */
static void set_vendors(const char *dir)
{
    char file[PATH_MAX], line[PATH_MAX], path[PATH_MAX], tmp[] = "/tmp/opencl-vendors-XXXXXX";
    const char *use = dir;
    struct dirent *de;
    size_t len;
    DIR *d;
    FILE *f, *o;
    int pass;

    for (pass = 0; pass < 2; pass++)
    {
        if (!(d = opendir(dir))) return;
        while ((de = readdir(d)))
        {
            len = strlen(de->d_name);
            if (len < 5 || strcmp(de->d_name + len - 4, ".icd")) continue;
            if (snprintf(file, sizeof(file), "%s/%s", dir, de->d_name) >= (int)sizeof(file)) continue;
            if (!(f = fopen(file, "r"))) continue;
            line[0] = 0;
            if (fgets(line, sizeof(line), f)) line[strcspn(line, "\r\n")] = 0;
            fclose(f);
            host_path(line, path, sizeof(path));
            if (!pass)
            {
                if (strcmp(line, path)) break; /* needs mapping */
                continue;
            }
            if (snprintf(file, sizeof(file), "%s/%s", tmp, de->d_name) >= (int)sizeof(file)) continue;
            if ((o = fopen(file, "w")))
            {
                fprintf(o, "%s\n", path);
                fclose(o);
            }
        }
        closedir(d);
        if (!pass)
        {
            if (!de || !mkdtemp(tmp)) break;
            use = tmp;
        }
    }
    setenv("OCL_ICD_VENDORS", use, 0);
}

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
    preload(dir);
    set_vendors(dir);
}
