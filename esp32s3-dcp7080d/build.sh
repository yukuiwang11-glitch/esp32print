#!/usr/bin/env bash
set -euo pipefail
echo "=== S3Print 一键编译生成 ESP32-S3-N16R8 .bin ==="
if ! command -v pio >/dev/null 2>&1; then
  echo "未检测到 PlatformIO，正在安装..."
  python3 -m pip install --upgrade platformio esptool
fi
pio run -e esp32-s3-devkitc-1
BUILD_DIR=".pio/build/esp32-s3-devkitc-1"
mkdir -p dist
cp "$BUILD_DIR/bootloader.bin" "$BUILD_DIR/partitions.bin" "$BUILD_DIR/firmware.bin" dist/
python3 -m esptool --chip esp32s3 merge_bin \
  -o dist/firmware-merged.bin \
  --flash_mode qio \
  --flash_freq 80m \
  --flash_size 16MB \
  0x0 dist/bootloader.bin \
  0x8000 dist/partitions.bin \
  0x10000 dist/firmware.bin
echo "[完成] 已输出 dist/firmware-merged.bin（地址 0x0）与 dist/firmware.bin（地址 0x10000）。"
