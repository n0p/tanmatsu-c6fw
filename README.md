# Tanmatsu C6 Firmware Manager

App for the [Tanmatsu](https://docs.tanmatsu.cloud) badge (ESP32-P4) to keep several
ESP32-C6 ("modem") firmware images on the SD card and flash any of them from the
device. The P4 firmware (launcher) is never touched.

## What it does

- Lists `/sd/c6-fw/*.zz` (zlib-compressed merged images, flashed with the stub's
  `DEFL_*` commands) and `/sd/c6-fw/*.bin` (raw merged images, flashed with
  `FLASH_*`). Optional sidecar JSON (`<name>.json`) holds `name`, `version`,
  `usize` (uncompressed size for `.zz`) and `source`.
- Flashes the selected image into the C6 through the ROM serial bootloader over the
  P4<->C6 UART (GPIO53/54, 115200, `esptoolsquared`), switching the C6 to bootloader
  with the coprocessor (`bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_BOOTLOADER)`).
- Pulls releases of [Nicolai-Electronics/tanmatsu-radio](https://github.com/Nicolai-Electronics/tanmatsu-radio)
  from GitHub over Wi-Fi (ESP-Hosted on the C6) to `/sd/c6-fw/`:
  - lists release tags via the GitHub API and lets you pick one,
  - downloads `merged-binary.zz` + `instructions.json` from `ota.tanmatsu.cloud`
    when available, else the release `tanmatsu-ota.zip` (extracted on-device with
    `puff` inflate),
  - writes `tanmatsu-radio-<tag>.zz` and its sidecar JSON.
- Wi-Fi needs the C6 running the esp-hosted firmware (tanmatsu-radio). With an
  ESP-SDR or other image in the C6 Wi-Fi is unavailable; local images can still be
  flashed. After flashing an esp-hosted image the app retries the Wi-Fi connection
  (`W` retries manually).

## Images on the SD card

`/sd/c6-fw/` can contain several versions at once, for example:

- `tanmatsu-radio-v3.6.0.zz` (official radio firmware, latest)
- `tanmatsu-radio-v3.4.0.zz` (older official version)
- `dect-sdr-esp-sdr.zz` (ESP-SDR C6 receive-only image for the DECT scanner app)

Each `.zz` needs `"usize"` (the uncompressed merged size) in its sidecar
`<name>.json`; raw `.bin` files need no sidecar. Example sidecar:

```json
{"name": "tanmatsu-radio", "version": "v3.6.0", "usize": 1861824, "source": "github:Nicolai-Electronics/tanmatsu-radio"}
```

## Keys

- `UP/DOWN` (or `k/j`): select image
- `ENTER` / `RETURN`: flash the selected image (confirmation with ENTER/ESC)
- `P`: download a release from GitHub to the SD card (picker of tags)
- `W`: retry Wi-Fi
- `R`: rescan `/sd/c6-fw` (and retry mounting the SD)
- `F4` (or `d`): delete the selected image + sidecar
- `F1`: exit to the launcher

## Build

Needs ESP-IDF v6.0.2 and the Tanmatsu components (badge-bsp 1.1.0, pax-gfx 2.2.2,
tanmatsu-wifi 1.3.1, esp-hosted-tanmatsu, esptool). The managed components and
`dependencies.lock` are vendored so the build works offline:

```sh
cd ~/src/tanmatsu/tanmatsu-c6fw
IDF_PATH=$HOME/src/tanmatsu/esp-idf IDF_TOOLS_PATH=$HOME/.espressif \
  IDF_SOURCE=$HOME/src/tanmatsu/esp-idf/export.sh make build
# -> build/tanmatsu/application.bin
```

## Deploy (SD only, no firmware flashing)

With the badge in BadgeLink (USB device) mode and the SD card inserted:

```sh
SEED_IMAGES=1 tools/deploy_sd.sh
```

Uploads the app to `/sd/apps/nl.tanmatsu.c6fw/` and, with `SEED_IMAGES=1`, copies
the sample images from `$SEED_DIR` (default
`~/.hermes/cache/scratch/seed-c6fw`) to `/sd/c6-fw/`. It does not write the P4
firmware or AppFS (the launcher may cache the SD app to AppFS on first launch).

## Notes

- Flashing the C6 replaces tanmatsu-radio until an esp-hosted image is flashed back;
  Wi-Fi/BLE are unavailable in between. Recovery is also possible over the C6 USB
  port with the official `tanmatsu.zip` (bootloader 0x0, partition table 0x8000,
  app 0x10000), or https://recovery.tanmatsu.cloud.
- HTTPS uses the ESP-IDF certificate bundle (Let's Encrypt covers GitHub and
  ota.tanmatsu.cloud).
- `components/esptool` is badgeteam's esptoolsquared (MIT); `components/puff` is
  Mark Adler's puff inflate (zlib licence).

## Licence

AGPL-3.0-or-later.
