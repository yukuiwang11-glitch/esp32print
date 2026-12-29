#pragma once
#include <stdint.h>

// ===== 基础网络与服务配置 =====
#define S3P_HOSTNAME          "dcp7080d"
#define S3P_AP_SSID           "S3Print-Setup"
#define S3P_AP_PASS           "printserver"
#define S3P_TCP_PRINT_PORT    9100
#define S3P_LPD_PORT          515

#define S3P_ENABLE_LPD_515    0
#define S3P_ENABLE_MDNS       1
#define S3P_ENABLE_WEB_UI     1
#define S3P_ENABLE_HBP_PRINT  1
#define S3P_DEFAULT_DUPLEX    1

// ===== Brother DCP-7080D USB 标识 =====
#define BROTHER_VID           0x04F9
#define BROTHER_DCP7080D_PID  0x0367
#define S3P_STRICT_VID_PID    0

// ===== ESP32-S3-N16R8 内存与硬件 =====
// 使用 Octal PSRAM 分配环形缓冲，隔离 Wi-Fi TCP 与 USB Full-Speed Bulk OUT 速度差
#define S3P_PSRAM_BUF_BYTES   (2UL * 1024UL * 1024UL)  // 2097152 bytes
#define S3P_USB_CHUNK_BYTES   4096U
#define S3P_TCP_CHUNK_BYTES   2048U

#define S3P_STATUS_LED_PIN    48   // -1 表示禁用
#define S3P_USB_PWR_EN_PIN    -1  // -1 表示常供电 / 外部 Hub 供电
#define S3P_UART_LOG          1

#if S3P_UART_LOG
  #define S3P_LOGF(fmt, ...) Serial.printf("[S3Print] " fmt "\n", ##__VA_ARGS__)
#else
  #define S3P_LOGF(fmt, ...) ((void)0)
#endif
