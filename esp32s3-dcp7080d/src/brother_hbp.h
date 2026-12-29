#pragma once
#include <Arduino.h>

/**
 * Brother DCP-7080D 使用 Host-Based Printing (HBP / GDI) 协议：
 *   - 电脑端 (Windows/macOS 官方驱动, Linux brlaser) 已完成 HBP 打包，ESP32 直接经 TCP 9100 透传。
 *   - 浏览器直打 (/api/print-hbp) 时，前端 JavaScript 将图片/文字转为 1-bit 黑白点阵并按 brlaser
 *     模式 1030 (PackBits RLE) 打包成标准 PJL+HBP 流，直接 POST 给 ESP32 写入 USB Bulk OUT。
 */
static inline String buildBrotherTestHeader(uint16_t dpi = 600, bool duplex = true, bool tonerSave = false) {
  String pjl;
  pjl.reserve(320);
  pjl += "\x1b%-12345X@PJL JOB NAME=\"S3Print\"\r\n";
  pjl += "@PJL SET RESOLUTION=" + String(dpi) + "\r\n";
  pjl += "@PJL SET PAPER=A4\r\n";
  pjl += "@PJL SET ECONOMODE=" + String(tonerSave ? "ON" : "OFF") + "\r\n";
  pjl += "@PJL SET DUPLEX=" + String(duplex ? "ON" : "OFF") + "\r\n";
  if (duplex) {
    pjl += "@PJL SET BINDING=LONGEDGE\r\n";
  }
  pjl += "@PJL ENTER LANGUAGE=HBP\r\n";
  return pjl;
}

static inline const char* getBrotherPjlFooter() {
  return "\x1b%-12345X@PJL EOJ\r\n\x1b%-12345X";
}
