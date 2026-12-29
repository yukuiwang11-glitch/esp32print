#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <ESPmDNS.h>
#include "config.h"
#include "usb_printer.h"
#include "brother_hbp.h"

UsbPrinterHost printer;
WiFiServer rawServer(S3P_TCP_PRINT_PORT);
#if S3P_ENABLE_LPD_515
WiFiServer lpdServer(S3P_LPD_PORT);
#endif
#if S3P_ENABLE_WEB_UI
WebServer webServer(80);
#endif
Preferences prefs;

static uint8_t tcpBuf[S3P_TCP_CHUNK_BYTES];
static bool apModeActive = false;

static void setLed(bool on) {
#if S3P_STATUS_LED_PIN >= 0
  digitalWrite(S3P_STATUS_LED_PIN, on ? HIGH : LOW);
#else
  (void)on;
#endif
}

static void connectWiFi() {
  prefs.begin("s3print", true);
  String ssid = prefs.getString("ssid", "");
  String pass = prefs.getString("pass", "");
  prefs.end();

  WiFi.mode(WIFI_STA);
  WiFi.setHostname(S3P_HOSTNAME);
  WiFi.setSleep(false); // 关闭 Wi-Fi 省电，大幅降低打印传输抖动

  if (ssid.length() > 0) {
    S3P_LOGF("正在连接 Wi-Fi: %s", ssid.c_str());
    WiFi.begin(ssid.c_str(), pass.c_str());
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
      delay(250);
    }
  }

  if (WiFi.status() == WL_CONNECTED) {
    apModeActive = false;
    S3P_LOGF("Wi-Fi 已连接，IP: %s", WiFi.localIP().toString().c_str());
  } else {
    apModeActive = true;
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(S3P_AP_SSID, strlen(S3P_AP_PASS) >= 8 ? S3P_AP_PASS : nullptr);
    S3P_LOGF("已启动配网热点: %s | IP: %s", S3P_AP_SSID, WiFi.softAPIP().toString().c_str());
  }

#if S3P_ENABLE_MDNS
  if (MDNS.begin(S3P_HOSTNAME)) {
    MDNS.addService("pdl-datastream", "tcp", S3P_TCP_PRINT_PORT);
#if S3P_ENABLE_LPD_515
    MDNS.addService("printer", "tcp", S3P_LPD_PORT);
#endif
#if S3P_ENABLE_WEB_UI
    MDNS.addService("http", "tcp", 80);
#endif
    S3P_LOGF("mDNS 已广播: %s.local", S3P_HOSTNAME);
  }
#endif
}

#if S3P_ENABLE_WEB_UI
static const char INDEX_HTML[] PROGMEM = R"HTML(
<!doctype html><html lang="zh-CN"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>DCP-7080D 无线打印服务器</title>
<style>
body{font-family:system-ui,sans-serif;max-width:680px;margin:0 auto;padding:20px;background:#f8fafc;color:#0f172a}
.card{background:#fff;border:1px solid #e2e8f0;border-radius:10px;padding:18px;margin-bottom:14px}
h1{font-size:20px;margin:0 0 6px}h2{font-size:15px;margin:0 0 10px}
input,button{padding:9px 12px;border-radius:7px;border:1px solid #cbd5e1;font-size:14px}
input{width:100%;box-sizing:border-box;margin-bottom:10px}
button{background:#0f172a;color:#fff;border:0;cursor:pointer}
.mono{font-family:ui-monospace,monospace;font-size:13px;color:#334155}
</style></head><body>
<h1>S3Print · Brother DCP-7080D</h1>
<div class="card"><h2>实时状态</h2><div id="st" class="mono">读取中…</div></div>
<div class="card"><h2>Wi-Fi 配网</h2>
<form id="wf"><input id="ss" placeholder="Wi-Fi 名称 (仅支持 2.4GHz)" required>
<input id="pw" type="password" placeholder="Wi-Fi 密码">
<button type="submit">保存并重启</button></form></div>
<div class="card"><h2>发送 .prn (HBP) 测试文件</h2>
<input type="file" id="prn" accept=".prn,.bin">
<button type="button" onclick="sendPrn()">直接打印</button>
<div id="msg" class="mono" style="margin-top:8px"></div></div>
<script>
async function load(){const r=await fetch('/api/status');const d=await r.json();
document.getElementById('st').textContent='打印机: '+d.model+' | 队列: '+d.queue_bytes+' B | 已发送: '+d.bytes_sent+' B | IP: '+d.ip;}
document.getElementById('wf').onsubmit=async e=>{e.preventDefault();
const body=new URLSearchParams({ssid:ss.value,pass:pw.value});
await fetch('/api/wifi',{method:'POST',body});alert('已保存，设备即将重启');};
async function sendPrn(){const f=document.getElementById('prn').files[0];if(!f)return;
msg.textContent='传输中...';
const r=await fetch('/api/print-hbp',{method:'POST',body:f});
msg.textContent=r.ok?'已提交打印任务 ('+f.size+' 字节)':'提交失败: '+r.status;}
load();setInterval(load,2500);
</script></body></html>
)HTML";

static void setupWebUi() {
  webServer.on("/", HTTP_GET, []() {
    webServer.send_P(200, "text/html; charset=utf-8", INDEX_HTML);
  });

  webServer.on("/api/status", HTTP_GET, []() {
    char json[320];
    String ip = apModeActive ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
    snprintf(json, sizeof(json),
      "{\"connected\":%s,\"busy\":%s,\"vid\":\"0x%04X\",\"pid\":\"0x%04X\","
      "\"model\":\"%s\",\"queue_bytes\":%u,\"queue_cap\":%u,"
      "\"bytes_sent\":%u,\"jobs\":%u,\"ip\":\"%s\"}",
      printer.state.connected ? "true" : "false",
      printer.state.busy ? "true" : "false",
      printer.state.vid, printer.state.pid,
      printer.state.model_hint,
      (unsigned)printer.ring.available(),
      (unsigned)printer.ring.capacity(),
      (unsigned)printer.state.bytes_sent,
      (unsigned)printer.state.jobs_count,
      ip.c_str());
    webServer.send(200, "application/json", json);
  });

  webServer.on("/api/wifi", HTTP_POST, []() {
    String ssid = webServer.arg("ssid");
    String pass = webServer.arg("pass");
    if (ssid.length() == 0) {
      webServer.send(400, "text/plain", "missing ssid");
      return;
    }
    prefs.begin("s3print", false);
    prefs.putString("ssid", ssid);
    prefs.putString("pass", pass);
    prefs.end();
    webServer.send(200, "text/plain", "saved");
    delay(400);
    ESP.restart();
  });

  webServer.on("/api/reset-queue", HTTP_POST, []() {
    printer.requestResetQueue();
    webServer.send(200, "text/plain", "ok");
  });

#if S3P_ENABLE_HBP_PRINT
  webServer.on("/api/print-hbp", HTTP_POST, []() {
    if (!printer.state.connected) {
      webServer.send(503, "text/plain", "printer not connected");
      return;
    }
    WiFiClient client = webServer.client();
    int contentLen = webServer.arg("plain").length();
    if (contentLen > 0) {
      const String& body = webServer.arg("plain");
      printer.enqueueBlocking(reinterpret_cast<const uint8_t*>(body.c_str()), body.length());
      printer.state.jobs_count++;
      webServer.send(200, "text/plain", "queued");
    } else {
      webServer.send(400, "text/plain", "empty body");
    }
    (void)client;
  });
#endif

  webServer.begin();
  S3P_LOGF("Web 管理界面已启动: http://%s.local/", S3P_HOSTNAME);
}
#endif

static void handleRawClient(WiFiClient& client) {
  client.setNoDelay(true);
  if (!printer.state.connected) {
    S3P_LOGF("拒绝打印连接: USB 打印机未就绪");
    client.stop();
    return;
  }
  S3P_LOGF("接收 RAW %u 打印任务", (unsigned)S3P_TCP_PRINT_PORT);
  uint32_t lastRx = millis();
  uint32_t total = 0;

  while (client.connected() || client.available()) {
    int avail = client.available();
    if (avail > 0) {
      int toRead = min(avail, (int)S3P_TCP_CHUNK_BYTES);
      int n = client.read(tcpBuf, toRead);
      if (n > 0) {
        printer.enqueueBlocking(tcpBuf, (size_t)n);
        total += (uint32_t)n;
        lastRx = millis();
      }
    } else {
      if (millis() - lastRx > 3000) break;
      delay(2);
    }
#if S3P_ENABLE_WEB_UI
    webServer.handleClient();
#endif
  }

  client.stop();
  if (total > 0) {
    printer.state.jobs_count++;
    S3P_LOGF("任务已入队，总字节: %u", total);
  }
}

void setup() {
#if S3P_UART_LOG
  Serial.begin(115200);
  delay(200);
#endif

#if S3P_STATUS_LED_PIN >= 0
  pinMode(S3P_STATUS_LED_PIN, OUTPUT);
  setLed(false);
#endif

#if S3P_USB_PWR_EN_PIN >= 0
  pinMode(S3P_USB_PWR_EN_PIN, OUTPUT);
  digitalWrite(S3P_USB_PWR_EN_PIN, HIGH);
#endif

  S3P_LOGF("启动 S3Print 无线打印服务器 (DCP-7080D)...");
  printer.begin();
  connectWiFi();

  rawServer.begin();
  rawServer.setNoDelay(true);
#if S3P_ENABLE_LPD_515
  lpdServer.begin();
#endif
#if S3P_ENABLE_WEB_UI
  setupWebUi();
#endif
}

void loop() {
#if S3P_ENABLE_WEB_UI
  webServer.handleClient();
#endif

  WiFiClient client = rawServer.available();
  if (client) {
    handleRawClient(client);
  }

#if S3P_ENABLE_LPD_515
  WiFiClient lpd = lpdServer.available();
  if (lpd) {
    // 简化 LPD 端口接入提示：推荐使用 9100 AppSocket/JetDirect
    lpd.stop();
  }
#endif

#if S3P_STATUS_LED_PIN >= 0
  static uint32_t lastLed = 0;
  if (millis() - lastLed > (printer.state.busy ? 120 : 600)) {
    lastLed = millis();
    setLed(printer.state.connected && (printer.state.busy ? !digitalRead(S3P_STATUS_LED_PIN) : true));
  }
#endif
  delay(2);
}
