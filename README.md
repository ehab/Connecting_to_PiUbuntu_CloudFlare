# Connecting_to_PiUbuntu_CloudFlare

Minimal Nicla Vision sketch for debugging Pi/Cloudflare connectivity.

## Purpose

Isolate and debug the **404 on remote networks** issue. Removes all sensors, BLE, camera, ML — keeps only:
- WiFi connection
- Pi server connection (local IP or Cloudflare HTTPS)
- Create record in PostgreSQL via POST `/parking-event`
- Upload sample image via POST `/parking-event-photos-raw` (saved to `~/parki-photos` on Pi)

## What It Does

1. Connects to WiFi (edit `WIFI_SSID` / `WIFI_PASSWORD` in code)
2. Creates a parking event record in the DB
3. Uploads a synthetic 80x60 RGB565 sample image
4. Repeats every 60 seconds

## Debug Output

All logs include `[millis]` timestamp. Logged:
- **WiFi**: Connection time, RSSI, IP, gateway, DNS, network type (local vs remote)
- **DB record**: HTTP status, request duration, response body, RSSI before/after
- **Photo upload**: Upload size, duration, HTTP status, RSSI before/after

## Libraries

Install via Arduino Library Manager:
- **ESP_SSLClient** (for HTTPS)
- **ArduinoHttpClient**
- **ArduinoJson**

Add `mbed_nicla` to ESP_SSLClient `library.json` platforms if needed.

## Config

Edit at top of `.ino`:
- `WIFI_SSID`, `WIFI_PASSWORD`
- `SERVER_HOST_LOCAL`, `SERVER_HOST_REMOTE`
- `PI_NETWORK_SSID` (if connected to this, uses local IP; else Cloudflare)

## Board

Arduino Mbed OS Nicla Boards → Nicla Vision
