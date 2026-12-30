/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SD card mount for the Tanmatsu: same wiring/algorithm as tanmatsu-sdr's recorder. */
#include "sd.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "bsp/input.h"
#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sd_protocol_defs.h"
#include "sd_pwr_ctrl.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"

static const char TAG[] = "sd";
#define SD_MOUNT_PATH "/sd"
#define SD_LDO_CHAN 4

/* ESP-Hosted's constructor calls sdmmc_host_init() at boot and claims the only SDMMC host
 * controller on the P4 (slot 1 = C6 SDIO). On IDF v6 the legacy sdmmc_host_init() is not
 * idempotent, so the SD card must reuse the already-initialised controller: skip host init
 * and only configure slot 0 (same workaround as badge-bsp's bsp_storage for Tanmatsu). */
#if defined(CONFIG_ESP_HOSTED_SDIO_HOST_INTERFACE) && (ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0))
#define SDCARD_WORKAROUND_HOSTED_DOES_SDMMC_HOST_INIT 1
#endif

#ifdef SDCARD_WORKAROUND_HOSTED_DOES_SDMMC_HOST_INIT
static esp_err_t sdmmc_host_init_noop(void) { return ESP_OK; }

/* The SDMMC ISR services the slot of the last transaction (cur_slot_id). If slot 0 is removed
 * while it is still that slot, the next SDIO interrupt from ESP-Hosted would dereference the
 * removed slot and panic. Do a harmless CMD52 read on the ESP-Hosted slot first. */
static esp_err_t sdmmc_host_deinit_slot_hosted(int slot)
{
    if (slot != CONFIG_ESP_HOSTED_SDIO_SLOT) {
        sdmmc_command_t cmd = {
            .opcode = SD_IO_RW_DIRECT,
            .arg = 0,
            .flags = SCF_CMD_AC | SCF_RSP_R5,
            .timeout_ms = 1000,
        };
        esp_err_t res = sdmmc_host_do_transaction(CONFIG_ESP_HOSTED_SDIO_SLOT, &cmd);
        if (res != ESP_OK) ESP_LOGW(TAG, "Dummy transaction on ESP-Hosted slot failed (%s)", esp_err_to_name(res));
    }
    return sdmmc_host_deinit_slot(slot);
}
#endif

static sdmmc_card_t *s_card;
static sd_pwr_ctrl_handle_t s_pwr;
static uint8_t *s_dma;

static void sd_power_cycle(void)
{
    gpio_config_t cfg = {
        .pin_bit_mask = BIT64(GPIO_NUM_39) | BIT64(GPIO_NUM_40) | BIT64(GPIO_NUM_41) | BIT64(GPIO_NUM_42) |
                        BIT64(GPIO_NUM_43) | BIT64(GPIO_NUM_44),
        .mode = GPIO_MODE_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);
    for (int pin = GPIO_NUM_39; pin <= GPIO_NUM_44; pin++) gpio_set_level(pin, 0);
    if (s_pwr) sd_pwr_ctrl_set_io_voltage(s_pwr, 0);
    vTaskDelay(pdMS_TO_TICKS(150));
    cfg.mode = GPIO_MODE_INPUT;
    gpio_config(&cfg);
    if (s_pwr) sd_pwr_ctrl_set_io_voltage(s_pwr, 3300);
    vTaskDelay(pdMS_TO_TICKS(150));
}

bool sd_is_mounted(void) { return s_card != NULL; }

bool sd_mount_card(char *why, size_t why_len)
{
    if (s_card) return true;
    bool inserted = false;
    if (bsp_input_read_action(BSP_INPUT_ACTION_TYPE_SD_CARD, &inserted) == ESP_OK && !inserted) {
        snprintf(why, why_len, "no SD card");
        return false;
    }
    if (!s_pwr) {
        sd_pwr_ctrl_ldo_config_t ldo = {.ldo_chan_id = SD_LDO_CHAN};
        esp_err_t err = sd_pwr_ctrl_new_on_chip_ldo(&ldo, &s_pwr);
        if (err != ESP_OK) {
            s_pwr = NULL;
            snprintf(why, why_len, "SD power: %s", esp_err_to_name(err));
            return false;
        }
    }
    if (!s_dma) s_dma = heap_caps_malloc(512 * 4, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!s_dma) {
        snprintf(why, why_len, "SD: out of DMA memory");
        return false;
    }
    sd_power_cycle();

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
    host.pwr_ctrl_handle = s_pwr;
    host.dma_aligned_buffer = s_dma;
#ifdef SDCARD_WORKAROUND_HOSTED_DOES_SDMMC_HOST_INIT
    host.init = &sdmmc_host_init_noop;
    host.deinit_p = &sdmmc_host_deinit_slot_hosted;
#endif
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.clk = GPIO_NUM_43;
    slot.cmd = GPIO_NUM_44;
    slot.d0 = GPIO_NUM_39;
    slot.d1 = GPIO_NUM_40;
    slot.d2 = GPIO_NUM_41;
    slot.d3 = GPIO_NUM_42;
    slot.width = 4;
    const esp_vfs_fat_sdmmc_mount_config_t cfg = {
        .format_if_mount_failed = false,
        .max_files = 8,
        .allocation_unit_size = 16 * 1024,
    };
    esp_err_t err = esp_vfs_fat_sdmmc_mount(SD_MOUNT_PATH, &host, &slot, &cfg, &s_card);
    if (err != ESP_OK) {
        s_card = NULL;
        if (err == ESP_FAIL) snprintf(why, why_len, "SD without FAT (exFAT not supported)");
        else snprintf(why, why_len, "SD card does not respond (%s)", esp_err_to_name(err));
        ESP_LOGW(TAG, "mount failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

bool sd_ensure_dir(const char *path)
{
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (size_t i = 1; tmp[i]; i++) {
        if (tmp[i] != '/') continue;
        tmp[i] = 0;
        if (mkdir(tmp, 0777) != 0 && errno != EEXIST) return false;
        tmp[i] = '/';
    }
    if (mkdir(tmp, 0777) != 0 && errno != EEXIST) return false;
    return true;
}
