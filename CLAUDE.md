# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

Arduino project for ESP8266 (Wemos D1) that monitors French Linky smart meters via TIC (Télé-Information Client) protocol and uploads consumption data to ThingSpeak cloud service.

## Hardware Setup

- **Board**: Wemos D1 (ESP8266)
- **TIC Connection**: Software Serial on D7 (RX)
- **Configuration**: 9600 baud, 7E1 (7 bits, Even parity, 1 stop bit)
- **LED**: Built-in LED on D4/GPIO2 for status indication

## TIC Protocol

The Linky meter sends frames with STX (0x02) / ETX (0x03) delimiters. Each line contains:
- Etiquette (label)
- Optional horodate timestamp (starts with 'H' or 'E')
- Data value
- Fields separated by HT (0x09 tab character)

Key metrics collected:
- `EASF01`: HP (Heures Pleines) index in Wh
- `EASF02`: HC (Heures Creuses) index in Wh
- `SINSTS`: Instantaneous power in W
- `IRMS1`: Current in A
- `URMS1`: Voltage in V
- `SMAXSN`: Daily max power in W
- `NTARF`: Current tariff (1=HP, 2=HC)

## ThingSpeak Integration

Data uploaded every 30 seconds to 8 fields:
1. Instantaneous power (W)
2. HP index (kWh)
3. HC index (kWh)
4. Current (A)
5. Voltage (V)
6. Daily max power (W)
7. Current tariff
8. Consumption since last upload (Wh)

## Building & Uploading

This is an Arduino sketch (.ino file). Use Arduino IDE or PlatformIO:

**Arduino IDE:**
- Install ESP8266 board support via Board Manager
- Select "LOLIN(WEMOS) D1 R2 & mini" board
- Install library: ESP8266WiFi (usually included)
- Upload via USB

**PlatformIO:** (if migrated)
```bash
pio run -t upload
pio device monitor -b 115200
```

## Serial Monitor

Monitor at 115200 baud to see:
- WiFi connection status
- TIC frame parsing
- Real-time consumption data
- ThingSpeak upload confirmations

## Code Architecture

- `setup()`: Initializes WiFi, Serial, and TIC serial port
- `loop()`:
  - Reads TIC frames character by character
  - Uploads data every 30 seconds if WiFi connected
- `decodeLigne()`: Parses TIC protocol lines (handles horodate timestamps)
- `afficherDonnees()`: Displays parsed data to Serial monitor
- `uploadToThingSpeak()`: Sends HTTP GET request with consumption data

## Important Notes

- WiFi credentials and ThingSpeak API key are hardcoded in the .ino file (lines 10-15)
- The LED blinks 3 times after successful upload
- WiFi timeout is 15 seconds on boot
- No data persistence - if WiFi fails, data is lost
- TIC parsing handles optional horodate field by skipping 'H'/'E' prefixed values

## Planned Enhancements

1. **Local Data Persistence**: Store consumption data locally (SPIFFS/LittleFS) when WiFi is unavailable, then upload when connection is restored. This requires two separate tasks:
   - Task 1: Continuous TIC data collection and local storage
   - Task 2: Upload queued data to ThingSpeak when WiFi available

2. **Real-time Web Interface**: Web server on ESP8266 to monitor consumption data in real-time via browser (using WebSocket or Server-Sent Events)

3. **Configurable Intervals**: Allow user to configure:
   - TIC data acquisition interval (how often to read/store data locally)
   - ThingSpeak upload interval (how often to send data to cloud)
   - Settings should be adjustable via web interface and persisted to flash
