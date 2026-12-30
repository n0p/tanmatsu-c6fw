/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* C6 firmware images on the SD card (directory C6_FW_DIR): .zz files are zlib-compressed merged
 * images flashed with DEFL_*; .bin files are raw merged images flashed with FLASH_*. Optional
 * sidecar JSON with metadata. */
#ifndef IMAGES_H_
#define IMAGES_H_

#include <stdbool.h>
#include <stdint.h>

#define C6_FW_DIR "/sd/c6-fw"
#define C6_MAX_IMAGES 32

struct c6_image {
    char name[48];      /* display name (sidecar "name" or file stem) */
    char file[64];      /* file name inside C6_FW_DIR */
    char version[32];   /* sidecar "version" or "-" */
    char source[64];    /* sidecar "source" or "" */
    uint32_t size;      /* file size on SD */
    uint32_t usize;     /* uncompressed size (for .zz; 0 if unknown) */
    bool zlib;          /* true for .zz */
};

int images_scan(struct c6_image *out, int max);
void images_path(const struct c6_image *img, char *out, size_t cap);
bool images_sidecar_write(const char *fw_path, const char *name, const char *version, uint32_t usize,
                          const char *source);
bool images_sidecar_remove(const char *fw_path);
bool images_remove(const char *fw_path);

#endif
