/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef SDCARD_H_
#define SDCARD_H_

#include <stdbool.h>
#include <stddef.h>

/* Mount the Tanmatsu microSD card (SDMMC slot 0, LDO 4) at /sd. */
bool sd_mount_card(char *why, size_t why_len);
bool sd_is_mounted(void);
/* mkdir -p for a path on the mounted SD card. */
bool sd_ensure_dir(const char *path);

#endif
