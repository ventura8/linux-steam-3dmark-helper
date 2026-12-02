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
#include <errno.h>
#include <signal.h>
#include <dlfcn.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_LIBS 64
#define TMP_PREFIX "opencl-vendors-"

static char tmp_dir[64]; /* this process's mapped vendor folder, removed at exit */

/* remove a folder of vendor files (flat: .icd files only) */
static void remove_dir(const char *path)
{
    char file[PATH_MAX];
    struct dirent *de;
    DIR *d;

    if (!(d = opendir(path))) return;
    while ((de = readdir(d)))
    {
        if (de->d_name[0] == '.') continue;
        if (snprintf(file, sizeof(file), "%s/%s", path, de->d_name) < (int)sizeof(file)) unlink(file);
    }
    closedir(d);
    rmdir(path);
}

static void remove_tmp_dir(void)
{
    if (tmp_dir[0]) remove_dir(tmp_dir);
}

/* folders are named opencl-vendors-<pid>-XXXXXX: remove those of processes that are
 * gone (killed before their exit handler ran) */
static void sweep_stale(void)
{
    char path[PATH_MAX];
    struct dirent *de;
    long pid;
    char *end;
    DIR *d;

    if (!(d = opendir("/tmp"))) return;
    while ((de = readdir(d)))
    {
        if (strncmp(de->d_name, TMP_PREFIX, sizeof(TMP_PREFIX) - 1)) continue;
        pid = strtol(de->d_name + sizeof(TMP_PREFIX) - 1, &end, 10);
        if (end == de->d_name + sizeof(TMP_PREFIX) - 1 || *end != '-' || pid <= 0) continue;
        if (kill((pid_t)pid, 0) == 0 || errno != ESRCH) continue;
        if (snprintf(path, sizeof(path), "/tmp/%s", de->d_name) < (int)sizeof(path)) remove_dir(path);
    }
    closedir(d);
}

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
    char file[PATH_MAX], line[PATH_MAX], path[PATH_MAX], tmp[64];
    const char *use = dir;
    struct dirent *de;
    size_t len;
    DIR *d;
    FILE *f, *o;
    int pass;

    snprintf(tmp, sizeof(tmp), "/tmp/" TMP_PREFIX "%ld-XXXXXX", (long)getpid());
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
            strcpy(tmp_dir, tmp);
            atexit(remove_tmp_dir);
        }
    }
    setenv("OCL_ICD_VENDORS", use, 0);
}

__attribute__((constructor)) static void opencl_vendors_init(void)
{
    char dir[PATH_MAX];
    Dl_info info;
    char *slash;
    const char *vendors = getenv("OCL_ICD_VENDORS");

    /* a folder inherited from a parent process goes away when the parent exits: make our own */
    if (vendors && !strncmp(vendors, "/tmp/" TMP_PREFIX, sizeof("/tmp/" TMP_PREFIX) - 1))
    {
        unsetenv("OCL_ICD_VENDORS");
        vendors = NULL;
    }
    if (vendors || getenv("OCL_ICD_FILENAMES")) return;
    sweep_stale();
    if (!dladdr((void *)opencl_vendors_init, &info) || !info.dli_fname) return;
    if (snprintf(dir, sizeof(dir), "%s", info.dli_fname) >= (int)sizeof(dir)) return;
    if (!(slash = strrchr(dir, '/'))) return;
    if ((size_t)(slash - dir) + sizeof("/opencl-vendors") > sizeof(dir)) return;
    strcpy(slash, "/opencl-vendors");
    preload(dir);
    set_vendors(dir);
}
