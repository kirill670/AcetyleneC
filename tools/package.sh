#!/bin/sh
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
TAG="${AC_BUILD_TAG:-dev}"
OUT="${1:-$ROOT/build/dist}"
STAGE="$ROOT/build/stage"

mkdir -p "$OUT"
rm -rf "$STAGE"
mkdir -p "$STAGE/build/bin" "$STAGE/plugins" "$STAGE/docs"

for tool in AcetyleneC acetylene-cc acetylene-ld acetylene-sis acetylene-makekeys acetylene-cxx acetylene-pe acetylene-mcp-stdio; do
    cp "$ROOT/build/bin/$tool.exe" "$STAGE/build/bin/"
done

for p in autocomplete imageviewer jsonlint mcp; do
    mkdir -p "$STAGE/plugins/$p"
    cp -f "$ROOT/plugins/$p/plugin.json" "$ROOT/plugins/$p/$p.dll" "$STAGE/plugins/$p/"
done

cp -f "$ROOT/LICENSE" "$ROOT/README.md" "$ROOT/THIRD_PARTY.md" "$STAGE/"
cp -f "$ROOT"/docs/*.md "$STAGE/docs/"
mkdir -p "$STAGE/examples" "$STAGE/sdk/targets"
(cd "$ROOT/examples" && tar --exclude=build --exclude='*.key' --exclude='*.cer' -cf - .) | (cd "$STAGE/examples" && tar -xf -)
cp -r "$ROOT/sdk/include" "$ROOT/sdk/runtime" "$STAGE/sdk/"
for target in s60v30 s60v31 s60v32 s60v5; do
    dest="$STAGE/sdk/targets/$target"
    mkdir -p "$dest"
    cp -r "$ROOT/sdk/targets/$target/imports" "$ROOT/sdk/targets/$target/include" "$ROOT/sdk/targets/$target/target.ini" "$dest/"
done
for target in s60v1 s60v2 s80 uiq21; do
    cp -r "$ROOT/sdk/targets/$target" "$STAGE/sdk/targets/"
done

ZIP="AcetyleneC-$TAG-win32.zip"
rm -f "$OUT/$ZIP"
if command -v zip >/dev/null 2>&1; then
    (cd "$STAGE" && zip -qr "$OUT/$ZIP" .)
elif command -v 7z >/dev/null 2>&1; then
    (cd "$STAGE" && 7z a -tzip -mx=6 "$OUT/$ZIP" . >/dev/null)
elif command -v powershell >/dev/null 2>&1; then
    powershell -NoProfile -Command "Compress-Archive -Path '$STAGE/*' -DestinationPath '$OUT/$ZIP' -CompressionLevel Optimal"
else
    echo "no zip tool found: install zip, 7z or run on a host with PowerShell" >&2
    exit 1
fi
(
    cd "$OUT"
    sha256sum "$ZIP" > SHA256SUMS.txt
)
ls -l "$OUT/$ZIP"
