# S3Print — ESP32-S3-N16R8 × Brother DCP-7080D 无线打印服务器

## 1. 关键硬件接线（必读）
- **开发板双 Type-C 接口区分**：
  - `UART / COM` 口：连接电脑烧录固件与查看 `115200` 调试日志。
  - `USB / OTG` 口（直连 GPIO19 D- / GPIO20 D+）：通过 **Type-C OTG 转接头 + USB-B 打印机线** 连接兄弟 **DCP-7080D**。
- **VBUS 5V 供电避坑**：DCP-7080D 虽然自身有 220V 电源，但仍需检测到 USB 5V VBUS 才会启动枚举。请确保短接板载 OTG 供电焊盘（由 UART 口供电）或使用独立供电 USB Hub。

## 2. 如何生成 .bin 烧录固件（三种方式任选其一）

### 方式 A：GitHub Actions 云端自动编译（免装环境）
1. 在 GitHub 新建一个仓库（Public/Private 均可），将解压后的全部文件（**含 `.github/workflows/build-esp32s3.yml`**）推送到仓库。
2. 打开仓库顶部的 **Actions** 页面，等待自动编译完成（约 2–3 分钟）。
3. 点击运行记录底部的 **Artifacts → `esp32s3-dcp7080d-bin`** 下载，里面包含：
   - `firmware-merged.bin`（**推荐：合包文件，直接从 `0x0` 烧录**）
   - `bootloader.bin`（`0x0`）、`partitions.bin`（`0x8000`）、`firmware.bin`（`0x10000`）

### 方式 B：一键脚本生成 .bin（Windows / macOS / Linux）
- Windows：双击运行 `build.bat`
- macOS / Linux：运行 `chmod +x build.sh && ./build.sh`
- 完成后会在 `dist/` 目录生成 `firmware-merged.bin` 与 `firmware.bin`。

### 方式 C：VS Code + PlatformIO 直接烧录
1. 安装 VS Code + PlatformIO IDE 插件并打开本项目文件夹。
2. 将数据线插入开发板的 `UART / COM` 接口，执行：
   ```bash
   pio run -t upload && pio device monitor
   ```
3. 说明：`platformio.ini` 已配置 `qio_opi` 与 `ARDUINO_USB_MODE=0`，确保 8MB PSRAM 可用且原生 USB 留作 Host。

## 3. 刷写 .bin 地址对照（esptool / 乐鑫官方烧录工具）
- 使用合包 `firmware-merged.bin`：起始地址 **`0x0`**
- 或分文件刷写：`bootloader.bin → 0x0`、`partitions.bin → 0x8000`、`firmware.bin → 0x10000`

## 4. 首次配网
- 首次启动会自动建立热点：**`S3Print-Setup`**（密码：`printserver`）
- 手机连接后访问 `http://192.168.4.1` 输入家里 2.4GHz Wi-Fi 信息并保存重启。
- 重启后访问 `http://dcp7080d.local/` 查看打印机识别状态。

## 5. 各终端连接方式
- **Windows / macOS**：添加标准 TCP/IP 打印机，端口 `9100`（RAW / AppSocket），安装兄弟官方 **DCP-7080D** 驱动（原生支持双面打印）。
- **Linux**：CUPS 添加 `socket://dcp7080d.local:9100`，驱动选择开源 **`brlaser`**（DCP-7080D）。
- **Android 手机**：
  - 方案 1（最佳）：安装 **NokoPrint**，添加 Wi-Fi/TCP `9100` 打印机并选择 Brother DCP-7080D 驱动。
  - 方案 2（免装 App）：使用 S3Print 工作台的「光栅测试」页面生成 `.prn` 文件，上传至 `http://dcp7080d.local/` 直接打印。
