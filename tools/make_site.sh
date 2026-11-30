#!/usr/bin/env bash
# Builds the web page with its installer into _site/: the product page as
# index.html, and in firmware/ the Fire's firmware in its four pieces
# (bootloader, partition table, boot selector, app) with the manifest ESP Web
# Tools reads. Also there, for the GitHub release: the whole image merged
# into one file, to write at 0 with esptool (it wipes the settings), and
# SHA256SUMS for it and the app. Used by .github/workflows/site.yml, and by
# hand to try the installer locally:
#
#   tools/make_site.sh && python3 -m http.server -d _site 8000
#
# then http://localhost:8000 in Chrome or Edge (Web Serial needs https or
# localhost). The version shown by the installer is the first argument, or
# the commit. The sticker on the page shows the first argument, or the
# latest v* tag.
set -euo pipefail
cd "$(dirname "$0")/.."

version="${1:-$(git describe --tags --always --dirty)}"
release="${1:-$(git describe --tags --abbrev=0 --match 'v*' 2>/dev/null || true)}"
build=.pio/build/fire
out=_site

pio run -e fire

pkgs="${PLATFORMIO_CORE_DIR:-$HOME/.platformio}/packages"
boot_app0="$pkgs/framework-arduinoespressif32/tools/partitions/boot_app0.bin"

rm -rf "$out"
mkdir -p "$out/firmware"
cp mockups/product-page.html "$out/index.html"

# The sticker: "v 1.0" in the mock-up, the release's version here ("v1.0.1"
# becomes "v 1.0.1", smaller, since three numbers do not fit at full size).
if [[ "$release" =~ ^v[0-9]+(\.[0-9]+)*$ ]]; then
  label="v ${release#v}"
  class="sticker"
  [[ "$release" =~ ^v[0-9]+\.[0-9]+\.[0-9]+ ]] && class="sticker long"
  sed -i.bak "s|<div class=\"sticker\" aria-hidden=\"true\">[^<]*</div>|<div class=\"$class\" aria-hidden=\"true\">$label</div>|" "$out/index.html"
  rm "$out/index.html.bak"
fi

# The offsets and flash settings PlatformIO uses for the Fire (board
# m5stack-fire: dio, 40 MHz, 16 MB; partitions default_16MB.csv).
pio pkg exec -p tool-esptoolpy -- esptool.py --chip esp32 merge_bin -o "$out/firmware/sketchbox-fire.bin" \
  --flash_mode dio --flash_freq 40m --flash_size 16MB \
  0x1000 "$build/bootloader.bin" \
  0x8000 "$build/partitions.bin" \
  0xe000 "$boot_app0" \
  0x10000 "$build/firmware.bin"

cp "$build/firmware.bin" "$out/firmware/sketchbox-fire-app.bin"
(cd "$out/firmware" && shasum -a 256 sketchbox-fire.bin sketchbox-fire-app.bin > SHA256SUMS)

# The installer writes the pieces one by one, not the merged image: that one
# also covers the gap between them, where the settings are kept (NVS,
# 0x9000-0xE000: Wi-Fi, the Dropbox link, SETUP), and wipes them. Only the
# installer's erase question should do that.
cp "$build/bootloader.bin" "$out/firmware/bootloader.bin"
cp "$build/partitions.bin" "$out/firmware/partitions.bin"
cp "$boot_app0" "$out/firmware/boot_app0.bin"

cat > "$out/firmware/manifest.json" <<EOF
{
  "name": "Sketchbox",
  "version": "$version",
  "new_install_prompt_erase": true,
  "builds": [
    {
      "chipFamily": "ESP32",
      "parts": [
        { "path": "bootloader.bin", "offset": 4096 },
        { "path": "partitions.bin", "offset": 32768 },
        { "path": "boot_app0.bin", "offset": 57344 },
        { "path": "sketchbox-fire-app.bin", "offset": 65536 }
      ]
    }
  ]
}
EOF

echo "Built $out/ ($version)"
