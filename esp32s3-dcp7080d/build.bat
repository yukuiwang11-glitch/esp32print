@echo off
chcp 65001 >nul
echo === S3Print 一键编译生成 ESP32-S3-N16R8 .bin ===
where pio >nul 2>nul || (
  echo 未检测到 PlatformIO，正在通过 pip 安装...
  python -m pip install --upgrade platformio esptool
)
pio run -e esp32-s3-devkitc-1 || exit /b 1
if not exist dist mkdir dist
copy /y ".pio\build\esp32-s3-devkitc-1\bootloader.bin" dist\ >nul
copy /y ".pio\build\esp32-s3-devkitc-1\partitions.bin" dist\ >nul
copy /y ".pio\build\esp32-s3-devkitc-1\firmware.bin" dist\ >nul
python -m esptool --chip esp32s3 merge_bin -o dist\firmware-merged.bin --flash_mode qio --flash_freq 80m --flash_size 16MB 0x0 dist\bootloader.bin 0x8000 dist\partitions.bin 0x10000 dist\firmware.bin
echo.
echo [完成] 已输出 dist\firmware-merged.bin（从地址 0x0 直接烧录）与 dist\firmware.bin（地址 0x10000）。
pause
