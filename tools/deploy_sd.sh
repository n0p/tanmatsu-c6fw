#!/usr/bin/env bash
# Upload the C6 Firmware manager app to the Tanmatsu SD card (/sd/apps/com.github.n0p.c6fw/)
# and optionally seed /sd/c6-fw/ with images from $SEED_DIR.
# Does not write the P4 firmware or AppFS. Badge must be in BadgeLink (USB device) mode.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BL="${BADGELINK_TOOLS:-$ROOT/badgelink/tools}"
SLUG="com.github.n0p.c6fw"
APP="$ROOT/build/tanmatsu/application.bin"
SEED="${SEED_DIR:-$ROOT/seed}"
if [ ! -x "$BL/badgelink.sh" ]; then
    echo "falta $BL/badgelink.sh: ejecuta 'make badgelink' en $ROOT o define BADGELINK_TOOLS" >&2
    exit 1
fi
[ -f "$APP" ] || { echo "falta $APP (haz make build antes)" >&2; exit 1; }
cd "$BL"
./badgelink.sh fs list /sd >/dev/null
./badgelink.sh fs mkdir "/sd/apps/$SLUG" 2>/dev/null || true
./badgelink.sh fs upload "/sd/apps/$SLUG/application.bin" "$APP"
./badgelink.sh fs upload "/sd/apps/$SLUG/metadata.json" "$ROOT/metadata/metadata.json"
./badgelink.sh fs upload "/sd/apps/$SLUG/LICENSE" "$ROOT/LICENSE"
for n in 16 32 64; do
    ./badgelink.sh fs upload "/sd/apps/$SLUG/icon$n.png" "$ROOT/metadata/icon$n.png"
done
if [ "${SEED_IMAGES:-0}" = "1" ]; then
    if [ -d "$SEED" ]; then
        ./badgelink.sh fs mkdir /sd/c6-fw 2>/dev/null || true
        for f in "$SEED"/*.zz "$SEED"/*.bin "$SEED"/*.json; do
            [ -f "$f" ] || continue
            ./badgelink.sh fs upload "/sd/c6-fw/$(basename "$f")" "$f"
        done
    else
        echo "aviso: SEED_DIR=$SEED no existe; no se siembran imagenes" >&2
    fi
fi
echo "app subida a /sd/apps/$SLUG/"
