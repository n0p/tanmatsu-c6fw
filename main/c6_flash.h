/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* C6 image loader: ROM bootloader over the P4<->C6 UART (GPIO53/54, 115200) with esptoolsquared.
 * Supports raw merged images (*.bin, FLASH_*) and zlib-compressed merged images (*.zz, DEFL_*). */
#ifndef C6_FLASH_H_
#define C6_FLASH_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef void (*c6_progress_fn)(const char *msg, int pct);

/* Flash a file from the SD card. zlib: DEFL_* commands, usize must be the uncompressed size. */
bool c6_flash_image(const char *path, bool zlib, uint32_t usize, c6_progress_fn cb, char *err, size_t errcap);

/* Put the C6 in bootloader mode and initialize the esptool stub (exposed for tests/diagnostics). */
bool c6_enter_bootloader(c6_progress_fn cb, char *err, size_t errcap);
void c6_leave_bootloader(void);

#endif
