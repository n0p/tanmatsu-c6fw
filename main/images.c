/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "images.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_log.h"

static const char TAG[] = "images";

static const char *find_key(const char *json, const char *key)
{
    char pat[48];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return NULL;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != ':') return NULL;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return p;
}

static bool json_str(const char *json, const char *key, char *out, size_t cap)
{
    const char *p = find_key(json, key);
    if (!p || *p != '"') return false;
    p++;
    size_t n = 0;
    while (*p && *p != '"' && n + 1 < cap) {
        if (*p == '\\' && p[1]) p++;
        out[n++] = *p++;
    }
    out[n] = 0;
    return true;
}

static bool json_u32(const char *json, const char *key, uint32_t *out)
{
    const char *p = find_key(json, key);
    if (!p || !isdigit((unsigned char)*p)) return false;
    *out = (uint32_t)strtoul(p, NULL, 10);
    return true;
}

static void sidecar_path(const char *fw_path, char *out, size_t cap)
{
    snprintf(out, cap, "%s", fw_path);
    char *dot = strrchr(out, '.');
    if (dot) strcpy(dot, ".json");
    else snprintf(out + strlen(out), cap - strlen(out), ".json");
}

void images_path(const struct c6_image *img, char *out, size_t cap)
{
    snprintf(out, cap, "%s/%s", C6_FW_DIR, img->file);
}

bool images_sidecar_write(const char *fw_path, const char *name, const char *version, uint32_t usize,
                          const char *source)
{
    char sc[160];
    sidecar_path(fw_path, sc, sizeof sc);
    FILE *f = fopen(sc, "wb");
    if (!f) return false;
    fprintf(f,
            "{\"name\": \"%s\", \"version\": \"%s\", \"usize\": %lu, \"source\": \"%s\"}\n",
            name ? name : "", version ? version : "", (unsigned long)usize, source ? source : "");
    fclose(f);
    return true;
}

bool images_sidecar_remove(const char *fw_path)
{
    char sc[160];
    sidecar_path(fw_path, sc, sizeof sc);
    return unlink(sc) == 0;
}

bool images_remove(const char *fw_path)
{
    (void)images_sidecar_remove(fw_path);
    return unlink(fw_path) == 0;
}

static int cmp_images(const void *a, const void *b)
{
    const struct c6_image *ia = a, *ib = b;
    int r = strcasecmp(ia->name, ib->name);
    if (r) return r;
    return strcasecmp(ia->version, ib->version);
}

int images_scan(struct c6_image *out, int max)
{
    DIR *d = opendir(C6_FW_DIR);
    if (!d) return 0;
    int n = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && n < max) {
        const char *fn = de->d_name;
        const size_t l = strlen(fn);
        if (l < 4) continue;
        const bool zz = !strcasecmp(fn + l - 3, ".zz");
        const bool bin = !strcasecmp(fn + l - 4, ".bin");
        if (!zz && !bin) continue;
        char path[256];
        snprintf(path, sizeof path, "%s/%s", C6_FW_DIR, fn);
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        struct c6_image *im = &out[n];
        memset(im, 0, sizeof *im);
        snprintf(im->file, sizeof im->file, "%s", fn);
        snprintf(im->name, sizeof im->name, "%s", fn);
        char *dot = strrchr(im->name, '.');
        if (dot) *dot = 0;
        snprintf(im->version, sizeof im->version, "-");
        im->size = (uint32_t)st.st_size;
        im->zlib = zz;
        char sc[256];
        sidecar_path(path, sc, sizeof sc);
        FILE *f = fopen(sc, "rb");
        if (f) {
            char jb[512];
            size_t r = fread(jb, 1, sizeof jb - 1, f);
            fclose(f);
            jb[r] = 0;
            json_str(jb, "name", im->name, sizeof im->name);
            json_str(jb, "version", im->version, sizeof im->version);
            json_str(jb, "source", im->source, sizeof im->source);
            json_u32(jb, "usize", &im->usize);
        }
        n++;
    }
    closedir(d);
    qsort(out, (size_t)n, sizeof out[0], cmp_images);
    ESP_LOGI(TAG, "%d image(s) in %s", n, C6_FW_DIR);
    return n;
}
