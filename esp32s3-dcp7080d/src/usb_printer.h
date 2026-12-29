#pragma once
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include "usb/usb_host.h"
#include "usb/usb_types_ch9.h"
#include "config.h"

struct UsbPrinterState {
  volatile bool connected = false;
  volatile bool busy = false;
  uint16_t vid = 0;
  uint16_t pid = 0;
  uint8_t iface_num = 0;
  uint8_t ep_out = 0;
  uint8_t ep_in = 0;
  uint16_t ep_out_mps = 64;
  uint32_t bytes_sent = 0;
  uint32_t jobs_count = 0;
  uint32_t last_error = 0;
  char model_hint[48] = "未连接打印机";
};

class PsramRingBuffer {
public:
  bool begin(size_t capacity) {
    _buf = (uint8_t*)heap_caps_malloc(capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!_buf) {
      // 降级到内部 RAM（如未开启 OPI PSRAM）
      _buf = (uint8_t*)malloc(64 * 1024);
      _cap = _buf ? 64 * 1024 : 0;
    } else {
      _cap = capacity;
    }
    _mux = xSemaphoreCreateMutex();
    return _buf != nullptr && _mux != nullptr;
  }

  size_t capacity() const { return _cap; }

  size_t available() {
    xSemaphoreTake(_mux, portMAX_DELAY);
    size_t n = _count;
    xSemaphoreGive(_mux);
    return n;
  }

  size_t freeSpace() {
    xSemaphoreTake(_mux, portMAX_DELAY);
    size_t n = _cap - _count;
    xSemaphoreGive(_mux);
    return n;
  }

  size_t write(const uint8_t* data, size_t len) {
    if (!data || len == 0 || !_buf) return 0;
    xSemaphoreTake(_mux, portMAX_DELAY);
    size_t toWrite = min(len, _cap - _count);
    size_t first = min(toWrite, _cap - _head);
    memcpy(_buf + _head, data, first);
    if (toWrite > first) {
      memcpy(_buf, data + first, toWrite - first);
    }
    _head = (_head + toWrite) % _cap;
    _count += toWrite;
    xSemaphoreGive(_mux);
    return toWrite;
  }

  size_t read(uint8_t* out, size_t maxLen) {
    if (!out || maxLen == 0 || !_buf) return 0;
    xSemaphoreTake(_mux, portMAX_DELAY);
    size_t toRead = min(maxLen, _count);
    size_t first = min(toRead, _cap - _tail);
    memcpy(out, _buf + _tail, first);
    if (toRead > first) {
      memcpy(out + first, _buf, toRead - first);
    }
    _tail = (_tail + toRead) % _cap;
    _count -= toRead;
    xSemaphoreGive(_mux);
    return toRead;
  }

  void clear() {
    xSemaphoreTake(_mux, portMAX_DELAY);
    _head = _tail = _count = 0;
    xSemaphoreGive(_mux);
  }

private:
  uint8_t* _buf = nullptr;
  size_t _cap = 0;
  size_t _head = 0;
  size_t _tail = 0;
  size_t _count = 0;
  SemaphoreHandle_t _mux = nullptr;
};

class UsbPrinterHost {
public:
  UsbPrinterState state;
  PsramRingBuffer ring;

  bool begin() {
    if (!ring.begin(S3P_PSRAM_BUF_BYTES)) {
      S3P_LOGF("PSRAM 缓冲分配失败");
      return false;
    }
    S3P_LOGF("环形缓冲已就绪: %u bytes", (unsigned)ring.capacity());

    _txDoneSem = xSemaphoreCreateBinary();
    if (!_txDoneSem) return false;

    usb_host_config_t host_cfg = {};
    host_cfg.skip_phy_setup = false;
    host_cfg.intr_flags = ESP_INTR_FLAG_LEVEL1;
    esp_err_t err = usb_host_install(&host_cfg);
    if (err != ESP_OK) {
      S3P_LOGF("usb_host_install 失败: %d", (int)err);
      return false;
    }

    xTaskCreatePinnedToCore(daemonTask, "usb_daemon", 4096, this, 20, nullptr, 0);
    xTaskCreatePinnedToCore(clientTask, "usb_client", 6144, this, 18, nullptr, 0);
    xTaskCreatePinnedToCore(writerTask, "usb_writer", 4096, this, 12, nullptr, 1);
    return true;
  }

  size_t enqueueBlocking(const uint8_t* data, size_t len, uint32_t timeoutMs = 15000) {
    size_t written = 0;
    uint32_t start = millis();
    while (written < len) {
      if (!state.connected) break;
      size_t n = ring.write(data + written, len - written);
      written += n;
      if (written < len) {
        if (millis() - start > timeoutMs) break;
        vTaskDelay(pdMS_TO_TICKS(5));
      } else {
        start = millis();
      }
    }
    return written;
  }

  void requestResetQueue() {
    ring.clear();
  }

private:
  usb_host_client_handle_t _client = nullptr;
  usb_device_handle_t _dev = nullptr;
  SemaphoreHandle_t _txDoneSem = nullptr;
  volatile esp_err_t _lastTxStatus = ESP_OK;

  static void daemonTask(void* arg) {
    (void)arg;
    while (true) {
      uint32_t flags = 0;
      usb_host_lib_handle_events(portMAX_DELAY, &flags);
    }
  }

  static void clientEventCb(const usb_host_client_event_msg_t* msg, void* arg) {
    auto* self = static_cast<UsbPrinterHost*>(arg);
    if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
      self->handleNewDevice(msg->new_dev.address);
    } else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {
      self->handleDeviceGone(msg->dev_gone.dev_hdl);
    }
  }

  static void transferCb(usb_transfer_t* transfer) {
    auto* self = static_cast<UsbPrinterHost*>(transfer->context);
    self->_lastTxStatus = (transfer->status == USB_TRANSFER_STATUS_COMPLETED) ? ESP_OK : ESP_FAIL;
    xSemaphoreGive(self->_txDoneSem);
  }

  void handleNewDevice(uint8_t devAddr) {
    if (_dev != nullptr) return;

    usb_device_handle_t dev = nullptr;
    if (usb_host_device_open(_client, devAddr, &dev) != ESP_OK) return;

    const usb_device_desc_t* devDesc = nullptr;
    if (usb_host_get_device_descriptor(dev, &devDesc) != ESP_OK) {
      usb_host_device_close(_client, dev);
      return;
    }

    uint16_t vid = devDesc->idVendor;
    uint16_t pid = devDesc->idProduct;
    S3P_LOGF("发现 USB 设备: VID=0x%04X PID=0x%04X", vid, pid);

#if S3P_STRICT_VID_PID
    if (vid != BROTHER_VID || pid != BROTHER_DCP7080D_PID) {
      S3P_LOGF("严格模式跳过非 DCP-7080D 设备");
      usb_host_device_close(_client, dev);
      return;
    }
#endif

    const usb_config_desc_t* cfgDesc = nullptr;
    if (usb_host_get_active_config_descriptor(dev, &cfgDesc) != ESP_OK) {
      usb_host_device_close(_client, dev);
      return;
    }

    // 扫描 USB 打印机类接口 (bInterfaceClass = 0x07, bInterfaceSubClass = 0x01)
    int offset = 0;
    bool inPrinterIf = false;
    uint8_t foundIf = 0xFF, epOut = 0, epIn = 0;
    uint16_t epOutMps = 64;

    while (offset < cfgDesc->wTotalLength) {
      const uint8_t* p = reinterpret_cast<const uint8_t*>(cfgDesc) + offset;
      uint8_t len = p[0];
      uint8_t dtype = p[1];
      if (len == 0) break;

      if (dtype == USB_B_DESCRIPTOR_TYPE_INTERFACE && len >= 9) {
        const auto* intf = reinterpret_cast<const usb_intf_desc_t*>(p);
        inPrinterIf = (intf->bInterfaceClass == 0x07 && intf->bInterfaceSubClass == 0x01);
        if (inPrinterIf && foundIf == 0xFF) {
          foundIf = intf->bInterfaceNumber;
        }
      } else if (dtype == USB_B_DESCRIPTOR_TYPE_ENDPOINT && inPrinterIf && len >= 7) {
        const auto* ep = reinterpret_cast<const usb_ep_desc_t*>(p);
        if ((ep->bmAttributes & 0x03) == 0x02) { // Bulk endpoint
          if ((ep->bEndpointAddress & 0x80) == 0) {
            epOut = ep->bEndpointAddress;
            epOutMps = ep->wMaxPacketSize;
          } else {
            epIn = ep->bEndpointAddress;
          }
        }
      }
      offset += len;
    }

    if (foundIf == 0xFF || epOut == 0) {
      S3P_LOGF("未找到 USB Printer Class Bulk OUT 端点");
      usb_host_device_close(_client, dev);
      return;
    }

    if (usb_host_interface_claim(_client, dev, foundIf, 0) != ESP_OK) {
      S3P_LOGF("声明打印机接口 %u 失败", foundIf);
      usb_host_device_close(_client, dev);
      return;
    }

    _dev = dev;
    state.vid = vid;
    state.pid = pid;
    state.iface_num = foundIf;
    state.ep_out = epOut;
    state.ep_in = epIn;
    state.ep_out_mps = epOutMps;
    state.connected = true;
    state.last_error = 0;

    if (vid == BROTHER_VID && pid == BROTHER_DCP7080D_PID) {
      strlcpy(state.model_hint, "Brother DCP-7080D (已就绪)", sizeof(state.model_hint));
    } else {
      snprintf(state.model_hint, sizeof(state.model_hint), "USB 打印机 %04X:%04X", vid, pid);
    }

    S3P_LOGF("已连接 %s | IF=%u EP_OUT=0x%02X MPS=%u", state.model_hint, foundIf, epOut, epOutMps);
  }

  void handleDeviceGone(usb_device_handle_t dev) {
    if (dev != _dev) return;
    S3P_LOGF("USB 打印机已断开");
    state.connected = false;
    state.busy = false;
    ring.clear();
    usb_host_interface_release(_client, _dev, state.iface_num);
    usb_host_device_close(_client, _dev);
    _dev = nullptr;
    strlcpy(state.model_hint, "未连接打印机", sizeof(state.model_hint));
  }

  static void clientTask(void* arg) {
    auto* self = static_cast<UsbPrinterHost*>(arg);
    usb_host_client_config_t cfg = {};
    cfg.is_synchronous = false;
    cfg.max_num_event_msg = 5;
    cfg.async.client_event_callback = clientEventCb;
    cfg.async.callback_arg = self;

    if (usb_host_client_register(&cfg, &self->_client) != ESP_OK) {
      S3P_LOGF("usb_host_client_register 失败");
      vTaskDelete(nullptr);
      return;
    }

    while (true) {
      usb_host_client_handle_events(self->_client, portMAX_DELAY);
    }
  }

  static void writerTask(void* arg) {
    auto* self = static_cast<UsbPrinterHost*>(arg);
    usb_transfer_t* xfer = nullptr;
    if (usb_host_transfer_alloc(S3P_USB_CHUNK_BYTES, 0, &xfer) != ESP_OK) {
      S3P_LOGF("USB 传输缓冲分配失败");
      vTaskDelete(nullptr);
      return;
    }

    while (true) {
      if (!self->state.connected || !self->_dev) {
        self->state.busy = false;
        vTaskDelay(pdMS_TO_TICKS(50));
        continue;
      }

      size_t n = self->ring.read(xfer->data_buffer, S3P_USB_CHUNK_BYTES);
      if (n == 0) {
        self->state.busy = false;
        vTaskDelay(pdMS_TO_TICKS(10));
        continue;
      }

      self->state.busy = true;
      xfer->device_handle = self->_dev;
      xfer->bEndpointAddress = self->state.ep_out;
      xfer->num_bytes = n;
      xfer->callback = transferCb;
      xfer->context = self;
      xfer->timeout_ms = 5000;

      // 清空历史信号量
      xSemaphoreTake(self->_txDoneSem, 0);
      esp_err_t err = usb_host_transfer_submit(xfer);
      if (err != ESP_OK) {
        self->state.last_error = (uint32_t)err;
        vTaskDelay(pdMS_TO_TICKS(20));
        continue;
      }

      if (xSemaphoreTake(self->_txDoneSem, pdMS_TO_TICKS(5500)) == pdTRUE) {
        if (self->_lastTxStatus == ESP_OK) {
          self->state.bytes_sent += n;
        } else {
          self->state.last_error = 1;
        }
      } else {
        self->state.last_error = 2; // timeout
      }
    }
  }
};
