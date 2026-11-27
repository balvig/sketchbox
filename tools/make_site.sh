#!/usr/bin/env bash
# Builds the web page with its installer into _site/: the product page as
# index.html, and in firmware/ the Fire's firmware as one image (bootloader,
# partition table, boot selector and app at their offsets) with the manifest
# ESP Web Tools reads. Also there, for the GitHub release: the app alone
# (what an update over the air would write into the spare slot) and
# SHA256SUMS for both. Used by .github/workflows/site.yml, and by hand to try
# the installer locally:
#
#   tools/make_site.sh && python3 -m http.server -d _site 8000
#
# then http://localhost:8000 in Chrome or Edge (Web Serial needs https or
# localhost). The version shown by the installer is the first argument, or
# the commit.
set -euo pipefail
cd "$(dirname "$0")/.."

version="${1:-$(git describe --tags --always --dirty)}"
build=.pio/build/fire
out=_site

pio run -e fire

pkgs="${PLATFORMIO_CORE_DIR:-$HOME/.platformio}/packages"
boot_app0="$pkgs/framework-arduinoespressif32/tools/partitions/boot_app0.bin"

rm -rf "$out"
mkdir -p "$out/firmware"
cp mockups/product-page.html "$out/index.html"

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

cat > "$out/firmware/manifest.json" <<EOF
{
  "name": "Sketchbox",
  "version": "$version",
  "new_install_prompt_erase": true,
  "builds": [
    {
      "chipFamily": "ESP32",
      "parts": [{ "path": "sketchbox-fire.bin", "offset": 0 }]
    }
  ]
}
EOF

echo "Built $out/ ($version)"
