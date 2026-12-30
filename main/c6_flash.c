/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "c6_flash.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsp/power.h"
#include "driver/uart.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esptoolsquared.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char TAG[] = "c6flash";

#define C6_UART_PORT 0
#define C6_UART_TX 53
#define C6_UART_RX 54

static void step(c6_progress_fn cb, const char *msg, int pct)
{
    ESP_LOGI(TAG, "%s (%d%%)", msg, pct);
    if (cb) cb(msg, pct);
}

static bool uart_boot_begin(void)
{
    const uart_config_t cfg = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    if (uart_driver_install(C6_UART_PORT, 512, 512, 0, NULL, 0) != ESP_OK) return false;
    if (uart_param_config(C6_UART_PORT, &cfg) != ESP_OK) return false;
    if (uart_set_pin(C6_UART_PORT, C6_UART_TX, C6_UART_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) return false;
    uart_flush_input(C6_UART_PORT);
    return true;
}

static void uart_boot_end(void) { uart_driver_delete(C6_UART_PORT); }

bool c6_enter_bootloader(c6_progress_fn cb, char *err, size_t errcap)
{
    step(cb, "Preparando UART del C6...", 2);
    if (!uart_boot_begin()) {
        snprintf(err, errcap, "no se pudo instalar UART0 en GPIO53/54");
        return false;
    }
    (void)bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);
    vTaskDelay(pdMS_TO_TICKS(60));
    step(cb, "C6 a modo bootloader...", 5);
    (void)bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_BOOTLOADER);
    vTaskDelay(pdMS_TO_TICKS(1000));

    et2_setif_uart(C6_UART_PORT);
    step(cb, "Sincronizando con el ROM del C6...", 8);
    esp_err_t res = et2_sync();
    if (res != ESP_OK) {
        snprintf(err, errcap, "et2_sync fallo (%s)", esp_err_to_name(res));
        return false;
    }
    uint32_t chip_id = 0;
    step(cb, "Detectando chip...", 10);
    res = et2_detect(&chip_id);
    if (res != ESP_OK) {
        snprintf(err, errcap, "et2_detect fallo (%s)", esp_err_to_name(res));
        return false;
    }
    step(cb, "Cargando stub de flasheo...", 12);
    res = et2_run_stub();
    if (res != ESP_OK) {
        snprintf(err, errcap, "et2_run_stub fallo (%s)", esp_err_to_name(res));
        return false;
    }
    return true;
}

void c6_leave_bootloader(void)
{
    uart_boot_end();
    step(NULL, "Reiniciando el C6...", 99);
    (void)bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);
    vTaskDelay(pdMS_TO_TICKS(150));
    (void)bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_APPLICATION);
    vTaskDelay(pdMS_TO_TICKS(400));
}

static esp_err_t retry_deflate_begin(uint32_t usize, uint32_t csize)
{
    esp_err_t res = ESP_FAIL;
    for (int i = 0; i < 20; i++) {
        res = et2_cmd_deflate_begin(usize, csize, 0);
        if (res == ESP_OK) break;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return res;
}

static esp_err_t retry_deflate_data(const uint8_t *buf, uint32_t len, uint32_t seq)
{
    esp_err_t res = ESP_FAIL;
    for (int i = 0; i < 20; i++) {
        res = et2_cmd_deflate_data(buf, len, seq);
        if (res == ESP_OK) break;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return res;
}

static esp_err_t retry_flash_data(const uint8_t *buf, uint32_t len, uint32_t seq)
{
    esp_err_t res = ESP_FAIL;
    for (int i = 0; i < 20; i++) {
        res = et2_cmd_flash_data(buf, len, seq);
        if (res == ESP_OK) break;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return res;
}

bool c6_flash_image(const char *path, bool zlib, uint32_t usize, c6_progress_fn cb, char *err, size_t errcap)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, errcap, "no se puede abrir %s", path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fsize <= 0 || fsize > 8 * 1024 * 1024) {
        fclose(f);
        snprintf(err, errcap, "tamano de imagen invalido (%ld)", fsize);
        return false;
    }
    if (zlib && (usize == 0 || usize > 8 * 1024 * 1024)) {
        fclose(f);
        snprintf(err, errcap, "falta usize valido para la imagen .zz");
        return false;
    }
    const uint32_t csize = (uint32_t)fsize;

    if (!c6_enter_bootloader(cb, err, errcap)) {
        uart_boot_end();
        (void)bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);
        fclose(f);
        return false;
    }
    step(cb, "Borrando flash del C6...", 15);
    esp_err_t res = et2_cmd_erase_flash();
    if (res != ESP_OK) ESP_LOGW(TAG, "erase_flash: %s (continuando)", esp_err_to_name(res));

    uint8_t *buf = malloc(0x4000);
    if (!buf) {
        fclose(f);
        uart_boot_end();
        snprintf(err, errcap, "sin memoria");
        return false;
    }

    if (zlib) {
        step(cb, "Preparando escritura comprimida...", 18);
        res = retry_deflate_begin(usize, csize);
        if (res != ESP_OK) {
            snprintf(err, errcap, "deflate_begin fallo (%s)", esp_err_to_name(res));
            goto fail;
        }
        uint32_t seq = 0;
        uint32_t sent = 0;
        while (sent < csize) {
            uint32_t len = csize - sent > 4096u ? 4096u : csize - sent;
            if (fread(buf, 1, len, f) != len) {
                snprintf(err, errcap, "lectura incompleta de %s", path);
                goto fail;
            }
            res = retry_deflate_data(buf, len, seq);
            if (res != ESP_OK) {
                snprintf(err, errcap, "deflate_data fallo en bloque %lu (%s)", (unsigned long)seq, esp_err_to_name(res));
                goto fail;
            }
            sent += len;
            seq++;
            int pct = 20 + (int)(75ull * sent / csize);
            char msg[48];
            snprintf(msg, sizeof msg, "Escribiendo %lu/%lu KB...", (unsigned long)(sent / 1024), (unsigned long)(csize / 1024));
            step(cb, msg, pct > 95 ? 95 : pct);
        }
        for (int i = 0; i < 20; i++) {
            res = et2_cmd_deflate_finish(false);
            if (res == ESP_OK) break;
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        if (res != ESP_OK) {
            snprintf(err, errcap, "deflate_finish fallo (%s)", esp_err_to_name(res));
            goto fail;
        }
    } else {
        step(cb, "Preparando escritura...", 18);
        res = et2_cmd_flash_begin(csize, 0);
        if (res != ESP_OK) {
            snprintf(err, errcap, "flash_begin fallo (%s)", esp_err_to_name(res));
            goto fail;
        }
        uint32_t seq = 0;
        uint32_t sent = 0;
        while (sent < csize) {
            uint32_t len = csize - sent > 0x4000u ? 0x4000u : csize - sent;
            if (fread(buf, 1, len, f) != len) {
                snprintf(err, errcap, "lectura incompleta de %s", path);
                goto fail;
            }
            res = retry_flash_data(buf, len, seq);
            if (res != ESP_OK) {
                snprintf(err, errcap, "flash_data fallo en bloque %lu (%s)", (unsigned long)seq, esp_err_to_name(res));
                goto fail;
            }
            sent += len;
            seq++;
            int pct = 20 + (int)(75ull * sent / csize);
            char msg[48];
            snprintf(msg, sizeof msg, "Escribiendo %lu/%lu KB...", (unsigned long)(sent / 1024), (unsigned long)(csize / 1024));
            step(cb, msg, pct > 95 ? 95 : pct);
        }
        for (int i = 0; i < 20; i++) {
            res = et2_cmd_flash_finish(false);
            if (res == ESP_OK) break;
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        if (res != ESP_OK) {
            snprintf(err, errcap, "flash_finish fallo (%s)", esp_err_to_name(res));
            goto fail;
        }
    }

    free(buf);
    fclose(f);
    c6_leave_bootloader();
    step(cb, "Firmware escrito", 100);
    return true;

fail:
    free(buf);
    fclose(f);
    uart_boot_end();
    (void)bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);
    return false;
}
