#!/usr/bin/env bash
# Builds the app, runs the host tests and stages the files to copy to the
# device into build/device-test/ (does not touch any device).
set -euo pipefail
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT_DIR/build/device-test"

bash "$ROOT_DIR/tools/build.sh" >/dev/null
bash "$ROOT_DIR/tools/test-epub.sh" >/dev/null

rm -rf "$OUT"
mkdir -p "$OUT/applications" "$OUT/system/storyback"
cp "$ROOT_DIR/build/StoryBack.app" "$OUT/applications/"
cp "$ROOT_DIR/tools/config.example.txt" "$OUT/system/storyback/config.example.txt"

echo "Staged in $OUT:"
(cd "$OUT" && find . -type f -exec sha256sum {} \;)
echo "Copy applications/StoryBack.app to <device>/applications/ (and delete the old PocketBookRecap.app)."
echo "First time: copy system/storyback/config.example.txt to <device>/system/storyback/config.txt and set provider, model and api_key."
