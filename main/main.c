/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Tanmatsu C6 firmware manager: list/select/flash ESP32-C6 images stored on the SD card and pull
 * tanmatsu-radio releases from GitHub to the SD card. The P4 firmware is never touched. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsp/device.h"
#include "bsp/input.h"
#include "c6_flash.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "images.h"
#include "net.h"
#include "nvs_flash.h"
#include "sd.h"
#include "ui.h"

static const char TAG[] = "c6fw";

static QueueHandle_t s_input;
static struct c6_image s_imgs[C6_MAX_IMAGES];
static int s_nimg;
static int s_sel;
static bool s_sd_ok;
static char s_sd_err[96];

static void rescan(void)
{
    if (!s_sd_ok) {
        char why[96] = "";
        if (sd_mount_card(why, sizeof why)) {
            s_sd_ok = true;
            s_sd_err[0] = 0;
            sd_ensure_dir(C6_FW_DIR);
        } else {
            snprintf(s_sd_err, sizeof s_sd_err, "%s", why);
        }
    }
    if (s_sd_ok) s_nimg = images_scan(s_imgs, C6_MAX_IMAGES);
    else s_nimg = 0;
    if (s_sel >= s_nimg) s_sel = s_nimg > 0 ? s_nimg - 1 : 0;
    if (s_sel < 0) s_sel = 0;
}

static void wait_key(void)
{
    for (;;) {
        bsp_input_event_t ev;
        if (xQueueReceive(s_input, &ev, pdMS_TO_TICKS(250)) != pdTRUE) continue;
        if (ev.type == INPUT_EVENT_TYPE_KEYBOARD) {
            char c = ev.args_keyboard.ascii;
            if (c == '\r' || c == '\n' || c == ' ') return;
        } else if (ev.type == INPUT_EVENT_TYPE_NAVIGATION && ev.args_navigation.state) {
            if (ev.args_navigation.key == BSP_INPUT_NAVIGATION_KEY_RETURN ||
                ev.args_navigation.key == BSP_INPUT_NAVIGATION_KEY_F1)
                return;
        }
    }
}

/* 1 = yes (ENTER), 0 = no (ESC/F1). */
static int ask_confirm(const char *title, const char *l1, const char *l2, const char *l3, const char *keys)
{
    ui_draw_message(title, l1, l2, l3, keys);
    for (;;) {
        bsp_input_event_t ev;
        if (xQueueReceive(s_input, &ev, pdMS_TO_TICKS(250)) != pdTRUE) continue;
        if (ev.type == INPUT_EVENT_TYPE_KEYBOARD) {
            char c = ev.args_keyboard.ascii;
            if (c == '\r' || c == '\n') return 1;
            if (c == 0x1b) return 0;
        } else if (ev.type == INPUT_EVENT_TYPE_NAVIGATION && ev.args_navigation.state) {
            int k = (int)ev.args_navigation.key;
            if (k == BSP_INPUT_NAVIGATION_KEY_RETURN) return 1;
            if (k == BSP_INPUT_NAVIGATION_KEY_ESC || k == BSP_INPUT_NAVIGATION_KEY_F1) return 0;
        }
    }
}

static void progress_cb(const char *msg, int pct) { ui_draw_progress("FLASHEANDO C6", msg, pct); }

static void do_flash(void)
{
    if (s_nimg == 0) return;
    struct c6_image im = s_imgs[s_sel];
    char path[256];
    images_path(&im, path, sizeof path);
    char l1[128];
    snprintf(l1, sizeof l1, "Imagen: %s  (%s, %lu KB)", im.file, im.version, (unsigned long)((im.size + 1023) / 1024));
    if (!ask_confirm("FLASHEAR C6", l1,
                     "Se reemplaza el firmware del ESP32-C6; el P4 (launcher) no se toca.",
                     "Si la imagen no es esp-hosted se pierde Wi-Fi/BLE hasta cargar otra.",
                     "ENTER = flashear    ESC = cancelar"))
        return;
    net_prepare_flash();
    ui_draw_progress("FLASHEANDO C6", "Preparando...", 0);
    char err[96] = "";
    const bool ok = c6_flash_image(path, im.zlib, im.usize, progress_cb, err, sizeof err);
    if (ok) {
        ui_draw_message("FIRMWARE CARGADO", "El C6 arranca con la imagen nueva.",
                        "Reintentando WiFi con el C6...", "", "ENTER continuar");
        net_retry_wifi();
        wait_key();
    } else {
        ui_draw_message("FALLO AL FLASHEAR", err, "El C6 puede quedar sin firmware valido en flash.",
                        "Puedes reintentar con otra imagen o recuperar por USB (esptool / recovery.tanmatsu.cloud).",
                        "ENTER continuar");
        wait_key();
        net_retry_wifi();
    }
}

static void do_delete(void)
{
    if (s_nimg == 0) return;
    char path[256], l1[128];
    images_path(&s_imgs[s_sel], path, sizeof path);
    snprintf(l1, sizeof l1, "Borrar %s de la SD?", s_imgs[s_sel].file);
    if (!ask_confirm("BORRAR IMAGEN", l1, "Solo se borra el archivo de la SD (y su .json).", "",
                     "ENTER = borrar    ESC = cancelar"))
        return;
    images_remove(path);
    rescan();
}

static void pull_progress(const char *msg, int pct) { ui_draw_progress("DESCARGANDO", msg, pct); }

static void do_pull(void)
{
    if (!net_wifi_ok()) {
        ui_draw_message("DESCARGAR RELEASE", net_status_text(),
                        "La descarga necesita WiFi (C6 con firmware esp-hosted).",
                        "Pulsa W para reintentar WiFi o vuelve cuando conecte.",
                        "ENTER volver");
        wait_key();
        return;
    }
    char tags[12][16];
    int n = 0;
    char err[96] = "";
    ui_draw_progress("DESCARGAR RELEASE", "Consultando GitHub...", 0);
    if (!net_list_releases(tags, 12, &n, err, sizeof err)) {
        ui_draw_message("DESCARGAR RELEASE", err, net_status_text(), "", "ENTER volver");
        wait_key();
        return;
    }
    int sel = 0;
    for (;;) {
        ui_draw_picker("DESCARGAR RELEASE", "Nicolai-Electronics/tanmatsu-radio", tags, n, sel);
        bsp_input_event_t ev;
        if (xQueueReceive(s_input, &ev, pdMS_TO_TICKS(250)) != pdTRUE) continue;
        bool done = false, cancel = false;
        if (ev.type == INPUT_EVENT_TYPE_NAVIGATION && ev.args_navigation.state) {
            int k = (int)ev.args_navigation.key;
            if (k == BSP_INPUT_NAVIGATION_KEY_UP && sel > 0) sel--;
            else if (k == BSP_INPUT_NAVIGATION_KEY_DOWN && sel + 1 < n) sel++;
            else if (k == BSP_INPUT_NAVIGATION_KEY_RETURN) done = true;
            else if (k == BSP_INPUT_NAVIGATION_KEY_ESC) cancel = true;
        } else if (ev.type == INPUT_EVENT_TYPE_KEYBOARD) {
            char c = ev.args_keyboard.ascii;
            if (c == '\r' || c == '\n') done = true;
            if (c == 0x1b) cancel = true;
            if ((c == 'k' || c == 'K') && sel > 0) sel--;
            if ((c == 'j' || c == 'J') && sel + 1 < n) sel++;
        }
        if (cancel) return;
        if (done) break;
    }
    char tag[16];
    snprintf(tag, sizeof tag, "%s", tags[sel]);
    ui_draw_progress("DESCARGANDO", "Iniciando...", 0);
    if (net_pull_release(tag, pull_progress, err, sizeof err)) {
        rescan();
        ui_draw_message("RELEASE DESCARGADA", "Guardada en /sd/c6-fw/", tag, "", "ENTER continuar");
        wait_key();
    } else {
        ui_draw_message("FALLO LA DESCARGA", err, net_status_text(), "", "ENTER volver");
        wait_key();
    }
}

void app_main(void)
{
    gpio_install_isr_service(0);
    esp_err_t res = nvs_flash_init();
    if (res == ESP_ERR_NVS_NO_FREE_PAGES || res == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        res = nvs_flash_init();
    }
    ESP_ERROR_CHECK(res);

    const bsp_configuration_t bsp_configuration = {
        .display = {.requested_color_format = BSP_DISPLAY_COLOR_FORMAT_24_888RGB, .num_fbs = 1},
    };
    if (bsp_device_initialize(&bsp_configuration) != ESP_OK) {
        ESP_LOGE(TAG, "BSP init failed");
        return;
    }
    if (bsp_input_get_queue(&s_input) != ESP_OK) ESP_LOGE(TAG, "no input queue");
    if (!ui_init()) {
        ESP_LOGE(TAG, "display init failed");
        return;
    }
    rescan();
    net_start();
    ui_draw_message("C6 FIRMWARE MANAGER", "Leyendo imagenes de la SD y conectando WiFi...",
                    "Imagenes en /sd/c6-fw (.zz comprimidas o .bin en bruto).", "", "");
    vTaskDelay(pdMS_TO_TICKS(400));

    int64_t last_draw = 0;
    bool dirty = true;
    for (;;) {
        bsp_input_event_t ev;
        if (xQueueReceive(s_input, &ev, pdMS_TO_TICKS(200)) == pdTRUE) {
            dirty = true;
            if (ev.type == INPUT_EVENT_TYPE_NAVIGATION && ev.args_navigation.state) {
                const int k = (int)ev.args_navigation.key;
                switch (k) {
                case BSP_INPUT_NAVIGATION_KEY_F1:
                    bsp_device_restart_to_launcher();
                    break;
                case BSP_INPUT_NAVIGATION_KEY_UP:
                    if (s_sel > 0) s_sel--;
                    break;
                case BSP_INPUT_NAVIGATION_KEY_DOWN:
                    if (s_sel + 1 < s_nimg) s_sel++;
                    break;
                case BSP_INPUT_NAVIGATION_KEY_RETURN:
                    do_flash();
                    dirty = true;
                    break;
                case BSP_INPUT_NAVIGATION_KEY_F4:
                    do_delete();
                    dirty = true;
                    break;
                case BSP_INPUT_NAVIGATION_KEY_ESC:
                    break;
                default:
                    break;
                }
            } else if (ev.type == INPUT_EVENT_TYPE_KEYBOARD) {
                const char c = ev.args_keyboard.ascii;
                if (c == '\r' || c == '\n') { do_flash(); dirty = true; }
                else if (c == 'p' || c == 'P') { do_pull(); rescan(); dirty = true; }
                else if (c == 'w' || c == 'W') { net_retry_wifi(); dirty = true; }
                else if (c == 'r' || c == 'R') { rescan(); dirty = true; }
                else if (c == 'd' || c == 'D') { do_delete(); dirty = true; }
                else if (c == 'k' || c == 'K') { if (s_sel > 0) s_sel--; }
                else if (c == 'j' || c == 'J') { if (s_sel + 1 < s_nimg) s_sel++; }
            }
        }
        const int64_t now = esp_timer_get_time();
        if (dirty || now - last_draw >= 250000) {
            dirty = false;
            last_draw = now;
            ui_draw_manager(s_imgs, s_nimg, s_sel, s_sd_ok, s_sd_err);
        }
    }
}
