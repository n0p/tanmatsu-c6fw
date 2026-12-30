#!/usr/bin/env bash
# Upload the C6 firmware manager app to the Tanmatsu SD card (/sd/apps/nl.tanmatsu.c6fw/)
# and seed /sd/c6-fw/ with sample images if that directory is empty.
# Does not write the P4 firmware or AppFS. Badge must be in BadgeLink (USB device) mode.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BL="${BADGELINK_TOOLS:-$HOME/src/tanmatsu/tanmatsu-sdr/badgelink/tools}"
SLUG="nl.tanmatsu.c6fw"
APP="$ROOT/build/tanmatsu/application.bin"
SEED="${SEED_DIR:-$HOME/.hermes/cache/scratch/seed-c6fw}"
[ -f "$APP" ] || { echo "falta $APP (haz make build antes)"; exit 1; }
cd "$BL"
./badgelink.sh fs list /sd >/dev/null
./badgelink.sh fs mkdir "/sd/apps/$SLUG" 2>/dev/null || true
./badgelink.sh fs mkdir "/sd/apps/$SLUG/metadata" 2>/dev/null || true
./badgelink.sh fs upload "/sd/apps/$SLUG/application.bin" "$APP"
./badgelink.sh fs upload "/sd/apps/$SLUG/metadata.json" "$ROOT/metadata/metadata.json"
for n in 16 32 64; do
    ./badgelink.sh fs upload "/sd/apps/$SLUG/icon$n.png" "$ROOT/metadata/icon$n.png"
done
# Seed firmware images (only if /sd/c6-fw exists and is empty or -seed is passed).
if [ "${SEED_IMAGES:-0}" = "1" ] && [ -d "$SEED" ]; then
    ./badgelink.sh fs mkdir /sd/c6-fw 2>/dev/null || true
    for f in "$SEED"/*.zz "$SEED"/*.json; do
        [ -f "$f" ] || continue
        ./badgelink.sh fs upload "/sd/c6-fw/$(basename "$f")" "$f"
    done
fi
echo "app subida a /sd/apps/$SLUG/"
