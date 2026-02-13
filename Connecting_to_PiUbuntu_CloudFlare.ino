/*
 * Connecting_to_PiUbuntu_CloudFlare
 * Minimal Nicla Vision sketch for debugging Pi/Cloudflare connectivity
 *
 * KEEPS: WiFi, Pi server connection, create DB record, upload sample image
 * REMOVES: Sensors, BLE, camera capture, ML, photo modes, etc.
 *
 * Purpose: Isolate and debug 404 on remote networks (Starlink, etc.)
 * ==============================================================
 */

#include <ArduinoHttpClient.h>
#include <ArduinoJson.h>
#include <WiFi.h>

// ESP_SSLClient for HTTPS (remote via Cloudflare)
#define SSLCLIENT_HALF_DUPLEX
#define STATIC_IN_BUFFER_SIZE 2048
#define STATIC_OUT_BUFFER_SIZE 512
#define STATIC_SSLCLIENT_CONTEXT
#include <ESP_SSLClient.h>

// -------- CONFIG (edit these) --------
#define WIFI_SSID "Starlink"
#define WIFI_PASSWORD "ERTL_27276"

#define SERVER_HOST_LOCAL "192.168.68.115"
#define SERVER_HOST_REMOTE "pi.eraspberrypi5.cc"
#define PI_NETWORK_SSID "Buddy"
#define SERVER_PORT_LOCAL 3000
#define SERVER_PORT_REMOTE 443

#define DEFAULT_DEVICE_ID "SENSOR_001"
#define DEFAULT_LOT_ID "LOT_1"

// -------- Globals --------
String serverHost = SERVER_HOST_LOCAL;
int serverPort = SERVER_PORT_LOCAL;
const String monitoringStationId = DEFAULT_DEVICE_ID;
const String lotId = DEFAULT_LOT_ID;

WiFiClient wifi;
ESP_SSLClient sslClient;
HttpClient httpClientLocal = HttpClient(wifi, SERVER_HOST_LOCAL, SERVER_PORT_LOCAL);
HttpClient httpClientRemote = HttpClient(sslClient, SERVER_HOST_REMOTE, SERVER_PORT_REMOTE);

HttpClient& getHttpClient() {
  return (serverPort == SERVER_PORT_REMOTE) ? httpClientRemote : httpClientLocal;
}

// Sample image: 80x60 RGB565 (small for fast upload)
#define SAMPLE_IMG_W 80
#define SAMPLE_IMG_H 60
#define SAMPLE_IMG_BYTES (SAMPLE_IMG_W * SAMPLE_IMG_H * 2)

unsigned long wifiConnectTimeMs = 0;
unsigned long lastLoopTime = 0;
unsigned long loopCycle = 0;  // Incremented each loop iteration
const unsigned long LOOP_INTERVAL_MS = 60000; // Repeat every 60s
#define TOTAL_HEAP_KB 400  // Nicla Vision ~400KB usable heap

// ---------------------------
// DEBUG: Log with timestamp
// ---------------------------
void logDebug(String msg) {
  Serial.println("[" + String(millis()) + "ms] " + msg);
}

void logDebug(String label, String value) {
  Serial.println("[" + String(millis()) + "ms] " + label + ": " + value);
}

// ---------------------------
// Memory: Cycle(N) | label | Memory: X KB used / Y KB total >>> Z%
// ---------------------------
size_t getFreeHeapKB() {
  size_t block = 1024;
  void* p = malloc(block);
  if (!p) return 0;
  free(p);
  size_t lastOk = block;
  while (block < 256 * 1024) {
    p = malloc(block);
    if (!p) break;
    free(p);
    lastOk = block;
    block *= 2;
  }
  return lastOk / 1024;  // KB (largest contiguous block)
}

void printMemoryStatus(String label) {
  size_t freeKB = getFreeHeapKB();
  size_t usedKB = (TOTAL_HEAP_KB > freeKB) ? (TOTAL_HEAP_KB - freeKB) : 0;
  int pct = (TOTAL_HEAP_KB > 0) ? (usedKB * 100 / TOTAL_HEAP_KB) : 0;
  Serial.println("Cycle(" + String(loopCycle) + ") | " + label + " | Memory: " +
                 String(usedKB) + " KB used / " + String(TOTAL_HEAP_KB) + " KB total >>> " +
                 String(pct) + "%");
  if (freeKB < 32) Serial.println("  [WARN] Low memory - may cause 404 on HTTPS");
}

// ---------------------------
// WiFi connection with full debug
// ---------------------------
bool connectToWiFi() {
  logDebug("=== WiFi Connection (DEBUG) ===");
  logDebug("SSID", WIFI_SSID);

  if (WiFi.status() == WL_NO_SHIELD) {
    logDebug("[X] WiFi module not detected!");
    return false;
  }

  const int MAX_ATTEMPTS = 3;
  unsigned long overallStart = millis();

  for (int attempt = 1; attempt <= MAX_ATTEMPTS; attempt++) {
    unsigned long timeout = (attempt == 1) ? 4000 : 20000;
    logDebug("Attempt " + String(attempt) + "/" + String(MAX_ATTEMPTS) + " (timeout=" + String(timeout/1000) + "s)");

    WiFi.disconnect();
    delay(200);

    unsigned long start = millis();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    bool connected = false;

    while (millis() - start < timeout) {
      if (WiFi.status() == WL_CONNECTED) {
        connected = true;
        break;
      }
      if ((millis() - start) % 500 < 60) Serial.print(".");
      delay(50);
    }
    Serial.println();

    if (!connected && WiFi.status() == WL_CONNECTED) connected = true;

    if (connected) {
      wifiConnectTimeMs = millis() - start;
      unsigned long totalTime = millis() - overallStart;

      logDebug("[OK] Connected");
      logDebug("  Connection time (this attempt)", String(wifiConnectTimeMs) + "ms");
      logDebug("  Total time (all attempts)", String(totalTime) + "ms");
      logDebug("  IP", WiFi.localIP().toString());
      logDebug("  RSSI (signal strength)", String(WiFi.RSSI()) + " dBm");
      logDebug("  Gateway", WiFi.gatewayIP().toString());
      logDebug("  DNS", WiFi.dnsIP().toString());
      printMemoryStatus("after WiFi connect");

      // Server selection
      String connectedSSID = WiFi.SSID();
      if (connectedSSID == PI_NETWORK_SSID) {
        serverHost = SERVER_HOST_LOCAL;
        serverPort = SERVER_PORT_LOCAL;
        logDebug("  Network", "Same as Pi -> LOCAL " + String(SERVER_HOST_LOCAL) + ":" + String(SERVER_PORT_LOCAL));
      } else {
        serverHost = SERVER_HOST_REMOTE;
        serverPort = SERVER_PORT_REMOTE;
        logDebug("  Network", "Remote -> Cloudflare HTTPS " + String(SERVER_HOST_REMOTE) + ":" + String(SERVER_PORT_REMOTE));
      }

      return true;
    }

    logDebug("[X] Failed (Status: " + String(WiFi.status()) + ")");
    if (WiFi.status() == WL_CONNECT_FAILED) {
      logDebug("  Resetting WiFi driver...");
      WiFi.end();
      delay(500);
    }
    delay(200);
  }

  logDebug("[X] All WiFi attempts failed");
  return false;
}

// ---------------------------
// Create DB record (POST /parking-event)
// ---------------------------
bool createParkingRecord() {
  logDebug("=== Create Parking Record ===");
  logDebug("Transport", serverPort == 443 ? "HTTPS (TLS)" : "HTTP");

  // DEBUG: Quick TCP connectivity test (skip for HTTPS)
  if (serverPort != 443) {
    WiFiClient testClient;
    testClient.setTimeout(2000);
    unsigned long t0 = millis();
    bool ok = testClient.connect(serverHost.c_str(), (uint16_t)serverPort);
    unsigned long t1 = millis() - t0;
    logDebug("TCP test", ok ? "OK (" + String(t1) + "ms)" : "FAIL (" + String(t1) + "ms)");
    if (ok) testClient.stop();
    delay(50);
    printMemoryStatus("after TCP test");
  }

  JsonDocument doc;
  doc["lotid"] = lotId;
  doc["monitoring_station_id"] = monitoringStationId;
  doc["lot_status"] = "empty";
  doc["lot_status_weighted_avg"] = 100;

  String payload;
  serializeJson(doc, payload);
  printMemoryStatus("after JSON build");

  printMemoryStatus("before createRecord");
  logDebug("RSSI before request", String(WiFi.RSSI()) + " dBm");
  logDebug("Server", serverHost + ":" + String(serverPort));
  logDebug("Payload", payload);

  getHttpClient().stop();
  delay(100);
  getHttpClient().setTimeout(10000);

  unsigned long reqStart = millis();
  getHttpClient().beginRequest();
  getHttpClient().post("/parking-event");
  getHttpClient().sendHeader("Content-Type", "application/json");
  getHttpClient().sendHeader("Content-Length", String(payload.length()));
  getHttpClient().endRequest();
  getHttpClient().print(payload);

  int code = 0;
  int attempts = 0;
  while (code == 0 && attempts < 100) {
    code = getHttpClient().responseStatusCode();
    if (code == 0) { delay(100); attempts++; }
  }

  unsigned long reqTime = millis() - reqStart;
  String resp = getHttpClient().responseBody();
  getHttpClient().stop();

  // DEBUG: Full response logging
  printMemoryStatus("after createRecord");
  logDebug("HTTP status", String(code));
  logDebug("Request duration", String(reqTime) + "ms");
  logDebug("Response", resp);
  logDebug("RSSI after request", String(WiFi.RSSI()) + " dBm");

  if (code != 200 && code != 201) {
    logDebug("[X] DB record FAILED - HTTP " + String(code));
    return false;
  }

  logDebug("[OK] DB record created");
  return true;
}

// ---------------------------
// Create sample RGB565 image (80x60, gray with border)
// ---------------------------
void createSampleImage(uint8_t* buf, size_t len) {
  if (len < SAMPLE_IMG_BYTES) return;

  // RGB565: 16 bits per pixel
  uint16_t* pixels = (uint16_t*)buf;
  int n = SAMPLE_IMG_W * SAMPLE_IMG_H;

  for (int i = 0; i < n; i++) {
    int x = i % SAMPLE_IMG_W;
    int y = i / SAMPLE_IMG_W;
    uint16_t color;

    // Border: white. Interior: gray
    if (x < 2 || x >= SAMPLE_IMG_W - 2 || y < 2 || y >= SAMPLE_IMG_H - 2)
      color = 0xFFFF;  // White
    else
      color = 0xAD55;  // Gray (RGB565)

    pixels[i] = color;
  }
}

// ---------------------------
// Upload sample image (POST /parking-event-photos-raw)
// ---------------------------
bool uploadSampleImage() {
  logDebug("=== Upload Sample Image ===");

  static uint8_t* imgBuf = NULL;
  if (!imgBuf) {
    imgBuf = (uint8_t*)malloc(SAMPLE_IMG_BYTES);
    if (!imgBuf) {
      logDebug("[X] Failed to allocate image buffer");
      return false;
    }
  }

  createSampleImage(imgBuf, SAMPLE_IMG_BYTES);
  printMemoryStatus("after createSampleImage");
  logDebug("Image size", String(SAMPLE_IMG_BYTES) + " bytes (" + String(SAMPLE_IMG_W) + "x" + String(SAMPLE_IMG_H) + " RGB565)");
  logDebug("RSSI before upload", String(WiFi.RSSI()) + " dBm");

  getHttpClient().stop();
  getHttpClient().setTimeout(60000);
  getHttpClient().beginRequest();
  getHttpClient().post("/parking-event-photos-raw");
  getHttpClient().sendHeader("Content-Type", "application/octet-stream");
  getHttpClient().sendHeader("X-Monitoring-Station-ID", monitoringStationId);
  getHttpClient().sendHeader("X-Image-Width", String(SAMPLE_IMG_W));
  getHttpClient().sendHeader("X-Image-Height", String(SAMPLE_IMG_H));
  getHttpClient().sendHeader("X-Image-Format", "RGB565");
  getHttpClient().sendHeader("Content-Length", String(SAMPLE_IMG_BYTES));
  getHttpClient().endRequest();

  unsigned long uploadStart = millis();
  size_t written = 0;
  const size_t CHUNK = 1024;
  while (written < SAMPLE_IMG_BYTES) {
    size_t toSend = min((size_t)CHUNK, SAMPLE_IMG_BYTES - written);
    size_t n = getHttpClient().write(imgBuf + written, toSend);
    if (n == 0) break;
    written += n;
    delay(1);
  }
  unsigned long uploadTime = millis() - uploadStart;

  printMemoryStatus("after photoUpload");
  logDebug("Uploaded", String(written) + "/" + String(SAMPLE_IMG_BYTES) + " bytes in " + String(uploadTime) + "ms");

  int code = 0;
  int attempts = 0;
  while (code == 0 && attempts < 100) {
    code = getHttpClient().responseStatusCode();
    if (code == 0) { delay(100); attempts++; }
  }

  String resp = getHttpClient().responseBody();
  getHttpClient().stop();

  logDebug("HTTP status", String(code));
  logDebug("Response", resp);
  logDebug("RSSI after upload", String(WiFi.RSSI()) + " dBm");

  if (code != 200 && code != 201) {
    logDebug("[X] Photo upload FAILED - HTTP " + String(code));
    return false;
  }

  logDebug("[OK] Photo uploaded");
  return true;
}

// ---------------------------
// Setup
// ---------------------------
void setup() {
  Serial.begin(115200);
  while (!Serial && millis() < 3000) delay(10);

  Serial.println("\n\n========================================");
  Serial.println("Connecting_to_PiUbuntu_CloudFlare");
  Serial.println("Minimal Pi/Cloudflare connectivity test");
  Serial.println("========================================\n");

  pinMode(LEDR, OUTPUT);
  pinMode(LEDG, OUTPUT);
  pinMode(LEDB, OUTPUT);
  digitalWrite(LEDR, HIGH);
  digitalWrite(LEDG, HIGH);
  digitalWrite(LEDB, LOW);  // Blue ON = starting

  sslClient.setClient(&wifi);
  sslClient.setInsecure();

  // 1. Connect WiFi
  if (!connectToWiFi()) {
    logDebug("[X] WiFi failed - check credentials and network");
    digitalWrite(LEDB, HIGH);
    digitalWrite(LEDR, LOW);  // Red = error
    return;
  }

  digitalWrite(LEDB, HIGH);
  digitalWrite(LEDG, LOW);  // Green = WiFi OK

  // 2. Create DB record
  if (!createParkingRecord()) {
    logDebug("[X] Create record failed");
    digitalWrite(LEDG, HIGH);
    digitalWrite(LEDR, LOW);
    return;
  }

  // 3. Upload sample image
  if (!uploadSampleImage()) {
    logDebug("[X] Photo upload failed");
    digitalWrite(LEDG, HIGH);
    digitalWrite(LEDR, LOW);
    return;
  }

  digitalWrite(LEDR, HIGH);
  digitalWrite(LEDG, LOW);  // Green = all OK
  printMemoryStatus("after setup complete");
  logDebug("=== Setup complete - all steps OK ===");
  lastLoopTime = millis();
}

// ---------------------------
// Loop - repeat every LOOP_INTERVAL_MS
// ---------------------------
void loop() {
  if (millis() - lastLoopTime < LOOP_INTERVAL_MS)
    return;

  loopCycle++;
  lastLoopTime = millis();
  logDebug("=== Loop repeat (Cycle " + String(loopCycle) + ") ===");

  if (WiFi.status() != WL_CONNECTED) {
    logDebug("WiFi disconnected - reconnecting...");
    if (!connectToWiFi()) return;
  }

  createParkingRecord();
  uploadSampleImage();
}
