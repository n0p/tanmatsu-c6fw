/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "net.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_hosted.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "images.h"
#include "puff.h"
#include "sd.h"
#include "wifi_connection.h"
#include "wifi_remote.h"

static const char TAG[] = "net";

#define GH_REPO "Nicolai-Electronics/tanmatsu-radio"
#define GH_API_RELEASES "https://api.github.com/repos/" GH_REPO "/releases?per_page=15"
#define GH_DL "https://github.com/" GH_REPO "/releases/download"
#define OTA_HOST "https://ota.tanmatsu.cloud/radio-%s"

static volatile enum net_state s_state = NET_OFF;
static char s_status[96] = "Wi-Fi: starting...";
static volatile bool s_retry = true;
static bool s_stack_inited;

static void set_state(enum net_state st, const char *text)
{
    s_state = st;
    snprintf(s_status, sizeof s_status, "%s", text);
    ESP_LOGI(TAG, "net: %s", text);
}

enum net_state net_state_get(void) { return s_state; }
const char *net_status_text(void) { return s_status; }
bool net_wifi_ok(void) { return s_state == NET_CONNECTED; }

void net_retry_wifi(void)
{
    if (s_state != NET_CONNECTED) {
        set_state(NET_CONNECTING, "Wi-Fi: retrying...");
        s_retry = true;
    }
}

void net_prepare_flash(void)
{
    if (s_state == NET_CONNECTED || s_stack_inited) {
        wifi_connection_disconnect();
    }
    s_state = NET_OFF;
    snprintf(s_status, sizeof s_status, "%s", "Wi-Fi: stopped for flashing");
}

static void net_task(void *arg)
{
    (void)arg;
    (void)wifi_remote_initialize();
    for (;;) {
        if (!s_retry) {
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        s_retry = false;
        set_state(NET_CONNECTING, "Wi-Fi: connecting to the C6...");
        bool hosted_ok = false;
        for (int attempt = 0; attempt < 6 && !hosted_ok; attempt++) {
            if (esp_hosted_connect_to_slave() == 0) hosted_ok = true;
            else vTaskDelay(pdMS_TO_TICKS(300u << attempt));
        }
        if (!hosted_ok) {
            set_state(NET_NO_RADIO, "Wi-Fi: no esp-hosted firmware in the C6");
            continue;
        }
        if (!s_stack_inited) {
            esp_err_t e = wifi_connection_init_stack();
            if (e != ESP_OK) {
                set_state(NET_NO_RADIO, "Wi-Fi: C6 not running esp-hosted firmware");
                continue;
            }
            s_stack_inited = true;
        }
        set_state(NET_CONNECTING, "Wi-Fi: connecting to the network...");
        esp_err_t e = wifi_connect_try_all();
        if (e == ESP_OK && wifi_connection_is_connected()) {
            set_state(NET_CONNECTED, "Wi-Fi: connected");
        } else {
            set_state(NET_NO_WIFI, "Wi-Fi: no network (check launcher settings)");
        }
    }
}

void net_start(void)
{
    xTaskCreatePinnedToCore(net_task, "net", 8192, NULL, 4, NULL, 0);
}

/* ---- HTTP ---------------------------------------------------------------------------- */

struct dl_ctx {
    FILE *fd;
    uint8_t *buf;
    size_t len, cap, max;
    size_t got;
    long content_len;
    int status;
    bool error;
    c6_progress_fn cb;
    const char *msg;
    int last_pct;
};

static esp_err_t http_evt(esp_http_client_event_t *evt)
{
    struct dl_ctx *c = evt->user_data;
    switch (evt->event_id) {
    case HTTP_EVENT_ON_STATUS_CODE: {
        int st = evt->data ? *(const int *)evt->data : esp_http_client_get_status_code(evt->client);
        c->status = st;
        if (st >= 200 && st < 300) { /* new (final) response: reset byte counters after redirects */
            c->got = 0;
            c->content_len = -1;
        }
        break;
    }
    case HTTP_EVENT_ON_HEADER:
        if (evt->header_key && evt->header_value && !strcasecmp(evt->header_key, "Content-Length")) {
            c->content_len = strtol(evt->header_value, NULL, 10);
        }
        break;
    case HTTP_EVENT_ON_DATA:
        if (evt->data_len <= 0) break;
        if (c->fd) {
            if (fwrite(evt->data, 1, (size_t)evt->data_len, c->fd) != (size_t)evt->data_len) c->error = true;
        } else {
            if (c->len + (size_t)evt->data_len > c->max) {
                c->error = true;
                return ESP_FAIL;
            }
            if (c->len + (size_t)evt->data_len > c->cap) {
                size_t ncap = c->cap ? c->cap : 4096;
                while (ncap < c->len + (size_t)evt->data_len) ncap *= 2;
                if (ncap > c->max) ncap = c->max;
                uint8_t *nb = realloc(c->buf, ncap);
                if (!nb) {
                    c->error = true;
                    return ESP_FAIL;
                }
                c->buf = nb;
                c->cap = ncap;
            }
            memcpy(c->buf + c->len, evt->data, (size_t)evt->data_len);
            c->len += (size_t)evt->data_len;
        }
        c->got += (size_t)evt->data_len;
        if (c->cb && c->content_len > 0) {
            int pct = (int)(90 * (int64_t)c->got / c->content_len);
            if (pct > 90) pct = 90;
            if (pct != c->last_pct) {
                c->last_pct = pct;
                c->cb(c->msg, pct);
            }
        }
        break;
    default:
        break;
    }
    return ESP_OK;
}

static bool http_get(const char *url, struct dl_ctx *c, char *err, size_t errcap)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = http_evt,
        .user_data = c,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 20000,
        .buffer_size = 4096,
        .max_redirection_count = 10,
        .user_agent = "tanmatsu-c6fw/1.0",
    };
    esp_http_client_handle_t h = esp_http_client_init(&cfg);
    if (!h) {
        snprintf(err, errcap, "http init failed");
        return false;
    }
    esp_http_client_set_header(h, "Accept", "*/*");
    esp_err_t e = esp_http_client_perform(h);
    c->status = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    if (e != ESP_OK) {
        snprintf(err, errcap, "http: %s", esp_err_to_name(e));
        return false;
    }
    if (c->error) {
        snprintf(err, errcap, "download interrupted");
        return false;
    }
    if (c->status < 200 || c->status >= 300) {
        snprintf(err, errcap, "HTTP %d", c->status);
        return false;
    }
    if (c->content_len > 0 && c->got != (size_t)c->content_len) {
        snprintf(err, errcap, "incomplete download (%lu/%ld)", (unsigned long)c->got, c->content_len);
        return false;
    }
    return true;
}

static bool http_get_mem(const char *url, uint8_t **out, size_t *outlen, size_t max, c6_progress_fn cb,
                         const char *msg, char *err, size_t errcap)
{
    struct dl_ctx c = {0};
    c.max = max;
    c.cb = cb;
    c.msg = msg;
    c.last_pct = -1;
    const bool ok = http_get(url, &c, err, errcap);
    if (!ok) {
        free(c.buf);
        return false;
    }
    *out = c.buf;
    *outlen = c.len;
    return true;
}

static bool http_get_file(const char *url, const char *path, c6_progress_fn cb, const char *msg, char *err,
                          size_t errcap)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        snprintf(err, errcap, "cannot create %s", path);
        return false;
    }
    struct dl_ctx c = {0};
    c.fd = f;
    c.cb = cb;
    c.msg = msg;
    c.last_pct = -1;
    const bool ok = http_get(url, &c, err, errcap);
    fclose(f);
    if (!ok) unlink(path);
    return ok;
}

/* ---- ZIP (stored/deflated entries, puff inflate) -------------------------------------- */

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

static uint32_t crc32_le(uint32_t crc, const uint8_t *p, size_t n)
{
    crc = ~crc;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1u));
    }
    return ~crc;
}

static bool zip_extract(const uint8_t *zip, size_t zlen, const char *suffix, uint8_t **out, size_t *outlen,
                        char *err, size_t errcap)
{
    if (zlen < 22) {
        snprintf(err, errcap, "zip too short");
        return false;
    }
    size_t eocd = (size_t)-1;
    size_t minpos = zlen > 65557 ? zlen - 65557 : 0;
    for (size_t i = zlen - 22;; i--) {
        if (rd32(zip + i) == 0x06054b50u) { eocd = i; break; }
        if (i == minpos) break;
    }
    if (eocd == (size_t)-1) {
        snprintf(err, errcap, "zip without EOCD");
        return false;
    }
    uint32_t cd = rd32(zip + eocd + 16);
    const uint32_t count = rd16(zip + eocd + 10);
    const size_t slen = strlen(suffix);
    for (uint32_t i = 0; i < count; i++) {
        if ((size_t)cd + 46 > zlen || rd32(zip + cd) != 0x02014b50u) break;
        const uint8_t *e = zip + cd;
        const uint16_t method = rd16(e + 10);
        const uint32_t crc = rd32(e + 16);
        const uint32_t csize = rd32(e + 20);
        const uint32_t usize = rd32(e + 24);
        const uint16_t nlen = rd16(e + 28);
        const uint16_t elen = rd16(e + 30);
        const uint16_t clen = rd16(e + 32);
        const uint32_t lho = rd32(e + 42);
        if ((size_t)cd + 46 + nlen > zlen) break;
        if (nlen >= slen && !memcmp(e + 46 + nlen - slen, suffix, slen)) {
            if ((size_t)lho + 30 > zlen || rd32(zip + lho) != 0x04034b50u) break;
            const uint16_t lnlen = rd16(zip + lho + 26);
            const uint16_t lelen = rd16(zip + lho + 28);
            const size_t dofs = (size_t)lho + 30 + lnlen + lelen;
            if (dofs + csize > zlen || usize > 8 * 1024 * 1024) {
                snprintf(err, errcap, "corrupt zip entry");
                return false;
            }
            uint8_t *dst = heap_caps_malloc(usize ? usize : 1, MALLOC_CAP_8BIT);
            if (!dst) {
                snprintf(err, errcap, "out of memory for %s", suffix);
                return false;
            }
            if (method == 0) {
                if (csize != usize) { free(dst); snprintf(err, errcap, "odd stored size"); return false; }
                memcpy(dst, zip + dofs, usize);
            } else if (method == 8) {
                unsigned long dl = usize, sl = csize;
                int rc = puff(dst, &dl, zip + dofs, &sl);
                if (rc != 0 || dl != usize) {
                    free(dst);
                    snprintf(err, errcap, "inflate failed (%d) in %s", rc, suffix);
                    return false;
                }
            } else {
                free(dst);
                snprintf(err, errcap, "zip method %u unsupported", method);
                return false;
            }
            if (crc32_le(0, dst, usize) != crc) {
                free(dst);
                snprintf(err, errcap, "bad CRC in %s", suffix);
                return false;
            }
            *out = dst;
            *outlen = usize;
            return true;
        }
        cd += 46 + nlen + elen + clen;
    }
    snprintf(err, errcap, "%s not found in the zip", suffix);
    return false;
}

static long json_long(const char *json, const char *key)
{
    char pat[32];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return -1;
    p = strchr(p + strlen(pat), ':');
    if (!p) return -1;
    return strtol(p + 1, NULL, 10);
}

/* ---- public API ---------------------------------------------------------------------- */

bool net_list_releases(char tags[][16], int max, int *count, char *err, size_t errcap)
{
    *count = 0;
    if (s_state != NET_CONNECTED) {
        snprintf(err, errcap, "Wi-Fi not connected");
        return false;
    }
    uint8_t *json = NULL;
    size_t len = 0;
    if (!http_get_mem(GH_API_RELEASES, &json, &len, 192 * 1024, NULL, NULL, err, errcap)) return false;
    char *text = malloc(len + 1);
    if (!text) {
        free(json);
        snprintf(err, errcap, "out of memory");
        return false;
    }
    memcpy(text, json, len);
    text[len] = 0;
    free(json);
    const char *p = text;
    while (*p && *count < max) {
        const char *t = strstr(p, "\"tag_name\"");
        if (!t) break;
        t = strchr(t, ':');
        if (!t) break;
        t = strchr(t, '"');
        if (!t) break;
        t++;
        const char *e = strchr(t, '"');
        if (!e) break;
        size_t n = (size_t)(e - t);
        if (n > 0 && n < 16) {
            memcpy(tags[*count], t, n);
            tags[*count][n] = 0;
            bool dup = false;
            for (int i = 0; i < *count; i++)
                if (!strcmp(tags[i], tags[*count])) dup = true;
            if (!dup) (*count)++;
        }
        p = e + 1;
    }
    free(text);
    if (*count == 0) {
        snprintf(err, errcap, "no releases found");
        return false;
    }
    return true;
}

static bool save_zz_from_mem(const uint8_t *data, size_t len, const char *tag, uint32_t usize, c6_progress_fn cb,
                             char *err, size_t errcap)
{
    char final[160], tmp[170];
    snprintf(final, sizeof final, "%s/tanmatsu-radio-%s.zz", C6_FW_DIR, tag);
    snprintf(tmp, sizeof tmp, "%s.part", final);
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        snprintf(err, errcap, "cannot write to SD");
        return false;
    }
    if (fwrite(data, 1, len, f) != len) {
        fclose(f);
        unlink(tmp);
        snprintf(err, errcap, "incomplete SD write");
        return false;
    }
    fclose(f);
    unlink(final);
    if (rename(tmp, final) != 0) {
        snprintf(err, errcap, "rename failed on SD");
        return false;
    }
    images_sidecar_write(final, "tanmatsu-radio", tag, usize, GH_REPO);
    if (cb) cb("Saved to the SD card", 100);
    return true;
}

bool net_pull_release(const char *tag, c6_progress_fn cb, char *err, size_t errcap)
{
    if (s_state != NET_CONNECTED) {
        snprintf(err, errcap, "Wi-Fi not connected");
        return false;
    }
    if (!sd_is_mounted()) {
        snprintf(err, errcap, "SD not mounted");
        return false;
    }
    sd_ensure_dir(C6_FW_DIR);
    if (cb) cb("Querying ota.tanmatsu.cloud...", 1);

    /* 1) Try the official OTA host (small zlib image + instructions.json). */
    char url[256], url2[256];
    snprintf(url, sizeof url, OTA_HOST "/instructions.json", tag);
    uint8_t *ins = NULL;
    size_t ins_len = 0;
    if (http_get_mem(url, &ins, &ins_len, 4096, NULL, NULL, err, errcap)) {
        char text[512];
        size_t n = ins_len < sizeof text - 1 ? ins_len : sizeof text - 1;
        memcpy(text, ins, n);
        text[n] = 0;
        free(ins);
        long sz = json_long(text, "size");
        if (sz > 0) {
            snprintf(url2, sizeof url2, OTA_HOST "/merged-binary.zz", tag);
            char final[160], tmp[170];
            snprintf(final, sizeof final, "%s/tanmatsu-radio-%s.zz", C6_FW_DIR, tag);
            snprintf(tmp, sizeof tmp, "%s.part", final);
            char msg[64];
            snprintf(msg, sizeof msg, "Downloading %s...", tag);
            if (http_get_file(url2, tmp, cb, msg, err, errcap)) {
                unlink(final);
                if (rename(tmp, final) == 0) {
                    images_sidecar_write(final, "tanmatsu-radio", tag, (uint32_t)sz, GH_REPO);
                    if (cb) cb("Saved to the SD card", 100);
                    return true;
                }
                snprintf(err, errcap, "rename failed on SD");
            }
            unlink(tmp);
        }
    }

    /* 2) Fallback: GitHub release tanmatsu-ota.zip, extract merged-binary.zz + instructions.json. */
    if (cb) cb("Downloading tanmatsu-ota.zip from GitHub...", 3);
    snprintf(url, sizeof url, GH_DL "/%s/tanmatsu-ota.zip", tag);
    uint8_t *zip = NULL;
    size_t zlen = 0;
    if (!http_get_mem(url, &zip, &zlen, 4 * 1024 * 1024, cb, "Downloading OTA zip...", err, errcap)) return false;
    if (cb) cb("Extracting image...", 92);
    uint8_t *zz = NULL, *ins2 = NULL;
    size_t zzlen = 0, inslen = 0;
    bool ok = zip_extract(zip, zlen, "instructions.json", &ins2, &inslen, err, errcap);
    if (ok) {
        char text[512];
        size_t n = inslen < sizeof text - 1 ? inslen : sizeof text - 1;
        memcpy(text, ins2, n);
        text[n] = 0;
        free(ins2);
        long sz = json_long(text, "size");
        if (sz <= 0) {
            snprintf(err, errcap, "instructions.json without size");
            ok = false;
        } else {
            ok = zip_extract(zip, zlen, "merged-binary.zz", &zz, &zzlen, err, errcap);
            if (ok) ok = save_zz_from_mem(zz, zzlen, tag, (uint32_t)sz, cb, err, errcap);
        }
    }
    if (zz) free(zz);
    free(zip);
    return ok;
}
