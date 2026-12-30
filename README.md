# Tanmatsu C6 Firmware Manager

App for the [Tanmatsu](https://docs.tanmatsu.cloud) badge (ESP32-P4) to keep several
ESP32-C6 radio ("modem") firmware images on the SD card and flash any of them from the
device, or pull new `tanmatsu-radio` releases from GitHub to the SD card. The P4
firmware (launcher) is never touched.

- App slug: `com.github.n0p.c6fw`
- App title: C6 Firmware

## What it does

- Lists `/sd/c6-fw/*.zz` (zlib-compressed merged images, flashed with the stub's
  `DEFL_*` commands) and `/sd/c6-fw/*.bin` (raw merged images, flashed with
  `FLASH_*`). Each image can have a sidecar `<name>.json` with `name`, `version`,
  `usize` (uncompressed size, required for `.zz`) and `source`.
- Flashes the selected image into the C6 through its ROM serial bootloader over the
  P4<->C6 UART (GPIO53/54, 115200, `esptoolsquared`), putting the C6 in bootloader
  mode with the coprocessor (`bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_BOOTLOADER)`).
- Pulls [Nicolai-Electronics/tanmatsu-radio](https://github.com/Nicolai-Electronics/tanmatsu-radio)
  releases over Wi-Fi (ESP-Hosted on the C6) to `/sd/c6-fw/`:
  - lists release tags through the GitHub API and lets you pick one,
  - downloads `instructions.json` + `merged-binary.zz` from `ota.tanmatsu.cloud` when
    that tag is hosted there, otherwise downloads the release `tanmatsu-ota.zip` from
    GitHub and extracts it on-device (`puff` inflate in `components/puff`),
  - writes `tanmatsu-radio-<tag>.zz` plus its sidecar JSON.
- Wi-Fi requires the C6 to run the esp-hosted firmware (tanmatsu-radio). With an
  ESP-SDR or other image in the C6, Wi-Fi is unavailable; local SD images can still
  be flashed. After flashing an esp-hosted image the app retries the Wi-Fi connection
  (`W` retries manually).

No firmware or image binaries are bundled in this repository; images are either
downloaded on the device or copied to `/sd/c6-fw/` by the user.

## Images on the SD card

Examples of what `/sd/c6-fw/` can hold at once:

- `tanmatsu-radio-v3.6.0.zz` (official radio firmware, latest)
- `tanmatsu-radio-v3.4.0.zz` (older official release)
- `dect-sdr-esp-sdr.zz` (ESP-SDR C6 receive-only image for the related DECT scanner app)

A `.zz` file is a zlib stream whose decompressed content is the raw merged image
(bootloader @0x0, partition table @0x8000, app @0x10000), i.e. the contents of the
`merged-binary.zz` file from the official `tanmatsu-ota.zip` releases. Sidecar
example:

```json
{"name": "tanmatsu-radio", "version": "v3.6.0", "usize": 1861824, "source": "github:Nicolai-Electronics/tanmatsu-radio"}
```

Raw `.bin` files are merged images (such as the `merged-binary.bin` inside the
official `tanmatsu.zip`) and need no sidecar, though one can be added for the display
name/version.

## Keys

- `UP/DOWN` (or `k/j`): select image
- `ENTER` / `RETURN`: flash the selected image (confirmation with ENTER/ESC)
- `P`: download a release from GitHub to the SD card (tag picker)
- `W`: retry Wi-Fi
- `R`: rescan `/sd/c6-fw` (and retry mounting the SD card)
- `F4` (or `d`): delete the selected image and its sidecar
- `F1`: exit to the launcher

## Build

Requires ESP-IDF v6.0.2 (the `Makefile` can fetch it with `make prepare`) and the
Tanmatsu components declared in `main/idf_component.yml` (`badge-bsp 1.1.0`,
`tanmatsu-wifi 1.3.1`, `tanmatsu-lora`, `pax-gfx 2.2.2`, plus the ESP-Hosted port).
The ESP-IDF component manager fetches them into `managed_components/` during the
build; `managed_components/` and `badgelink/` are not committed.

```sh
make prepare      # optional: clones ESP-IDF v6.0.2 and installs the toolchain
IDF_PATH=$PWD/esp-idf IDF_TOOLS_PATH=$PWD/esp-idf-tools \
  IDF_SOURCE=$PWD/esp-idf/export.sh make build
# -> build/tanmatsu/application.bin
```

If the component registry is unreachable, copy `managed_components/` and
`dependencies.lock` from another Tanmatsu app checkout before building.

Vendored components: `components/esptool` (badgeteam esptoolsquared, MIT) and
`components/puff` (Mark Adler's puff inflate, zlib licence).

## Deploy to the SD card (no firmware flashing)

With the badge in BadgeLink (USB device) mode and the SD card inserted:

```sh
make badgelink                     # once: clones the BadgeLink tools
tools/deploy_sd.sh                 # uploads the app to /sd/apps/com.github.n0p.c6fw/
SEED_IMAGES=1 SEED_DIR=./seed tools/deploy_sd.sh
```

The script writes the app, `metadata.json`, `LICENSE` and icons to
`/sd/apps/com.github.n0p.c6fw/` and, with `SEED_IMAGES=1`, copies the images found in
`$SEED_DIR` to `/sd/c6-fw/`. It does not write the P4 firmware or AppFS (the launcher
may cache the SD app to AppFS on first launch, as it does for any SD app).

## Store submission

`tools/prepare_store_pr.sh` builds the folder
`build/store/com.github.n0p.c6fw/` with the binary, `metadata.json`, icons and
`LICENSE`, ready to copy into a fork of
[Nicolai-Electronics/app-repository](https://github.com/Nicolai-Electronics/app-repository)
for a pull request.

## Notes

- Flashing the C6 replaces tanmatsu-radio until an esp-hosted image is flashed back;
  Wi-Fi/BLE are unavailable in between. The original radio firmware can be restored
  from the app (flash `tanmatsu-radio-v3.6.0.zz`), over the C6 USB port with the
  official `tanmatsu.zip` (bootloader 0x0, partition table 0x8000, app 0x10000), or
  with https://recovery.tanmatsu.cloud.
- HTTPS uses the ESP-IDF certificate bundle (Let's Encrypt covers GitHub and
  ota.tanmatsu.cloud).

## Licence

AGPL-3.0-or-later. See `LICENSE`.
