#!/usr/bin/env bash
# Populate build/store/com.github.n0p.c6fw/ with everything needed for a pull request to
# https://github.com/Nicolai-Electronics/app-repository (copy the folder into a fork and open a PR).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SLUG="com.github.n0p.c6fw"
APP="$ROOT/build/tanmatsu/application.bin"
OUT="$ROOT/build/store/$SLUG"
if [ ! -f "$APP" ]; then
    echo "falta $APP: ejecuta 'make build' antes" >&2
    exit 1
fi
rm -rf "$OUT"
mkdir -p "$OUT"
cp "$APP" "$OUT/application.bin"
cp "$ROOT/metadata/metadata.json" "$OUT/metadata.json"
cp "$ROOT/metadata/icon16.png" "$ROOT/metadata/icon32.png" "$ROOT/metadata/icon64.png" "$OUT/"
cp "$ROOT/LICENSE" "$OUT/LICENSE"
echo "Listo: $OUT"
echo "Para la PR de la store:"
echo "  git clone https://github.com/<tu-usuario>/app-repository  # fork de Nicolai-Electronics/app-repository"
echo "  cp -r $OUT app-repository/$SLUG"
echo "  cd app-repository && git checkout -b add-$SLUG && git add $SLUG && git commit -m 'Add $SLUG' && git push"
echo "  abre la PR contra Nicolai-Electronics/app-repository:main"
