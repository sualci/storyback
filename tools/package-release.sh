#!/usr/bin/env bash
# Builds the app, runs the host tests and stages the file every GitHub release
# must carry, in build/release/:
#   StoryBack-vX.Y.Z.app.zip   contains StoryBack.app
# Users unzip it and copy StoryBack.app into the reader's applications folder;
# Menu > Check for updates downloads the same ZIP, checks it against the SHA-256 that
# GitHub computes for every release asset ("digest" in the API) and extracts
# the app. No separate checksum file is needed. Does not create the release
# or the tag.
set -euo pipefail
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT_DIR/build/release"

VERSION="$(sed -n 's/^#define STORYBACK_VERSION "\(.*\)"$/\1/p' "$ROOT_DIR/src/common/pbr_version.h")"
if [[ -z "$VERSION" ]]; then
  echo "[release] ERROR: STORYBACK_VERSION not found in src/common/pbr_version.h" >&2
  exit 1
fi
# The three places a release updates must agree (see CLAUDE.md, Release).
grep -q "^Version $VERSION " "$ROOT_DIR/README.md" ||
  { echo "[release] ERROR: README.md does not say 'Version $VERSION'" >&2; exit 1; }
grep -q "^## \[$VERSION\]" "$ROOT_DIR/CHANGELOG.md" ||
  { echo "[release] ERROR: CHANGELOG.md has no '## [$VERSION]' section" >&2; exit 1; }

bash "$ROOT_DIR/tools/build.sh" >/dev/null
bash "$ROOT_DIR/tools/test-epub.sh" >/dev/null

ZIP="StoryBack-v$VERSION.app.zip"
rm -rf "$OUT"
mkdir -p "$OUT"
python3 -I - "$ROOT_DIR/build/StoryBack.app" "$OUT/$ZIP" <<'EOF'
import sys, zipfile
app, out = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    info = zipfile.ZipInfo("StoryBack.app", date_time=(2026, 1, 1, 0, 0, 0))
    info.external_attr = 0o100755 << 16  # regular file, rwxr-xr-x
    info.compress_type = zipfile.ZIP_DEFLATED
    with open(app, "rb") as f:
        z.writestr(info, f.read())
EOF

echo "Release v$VERSION staged in $OUT:"
ls -l "$OUT"
(cd "$OUT" && sha256sum "$ZIP")
echo
echo "Next: tag v$VERSION, create the GitHub release (not a draft or pre-release: the app"
echo "only sees the latest full release) and attach $ZIP. GitHub shows the same SHA-256"
echo "next to the asset; the app checks the download against it."
