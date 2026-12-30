/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Wi-Fi (ESP-Hosted over SDIO) and HTTPS downloads for C6 firmware images. */
#ifndef NET_H_
#define NET_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "c6_flash.h"

enum net_state {
    NET_OFF = 0,
    NET_CONNECTING,
    NET_CONNECTED,
    NET_NO_RADIO,
    NET_NO_WIFI,
    NET_ERROR,
};

void net_start(void);
void net_retry_wifi(void);
void net_prepare_flash(void);
enum net_state net_state_get(void);
const char *net_status_text(void);
bool net_wifi_ok(void);

/* GitHub releases of Nicolai-Electronics/tanmatsu-radio (newest first). */
bool net_list_releases(char tags[][16], int max, int *count, char *err, size_t errcap);

/* Download tanmatsu-ota.zip / ota.tanmatsu.cloud merged-binary.zz for a release and store it on SD
 * as /sd/c6-fw/tanmatsu-radio-<tag>.zz (+ sidecar json). */
bool net_pull_release(const char *tag, c6_progress_fn cb, char *err, size_t errcap);

#endif
