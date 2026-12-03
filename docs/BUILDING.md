# Building & flashing

## Flashing

### Ready binaries

The [`release/`](../release/) folder holds the 6.4 build:

| File | Offset |
|---|---|
| `bootloader.bin` | `0x0` |
| `partitions.bin` | `0x8000` |
| `boot_app0.bin` | `0xe000` |
| `SpotifyPilot.bin` | `0x10000` |

Checksums are in `SHA256SUMS.txt`.

### Windows: one click

1. Connect the board with a USB-C **data** cable.
2. Run [`tools/flash_firmware.bat`](../tools/flash_firmware.bat). The first run creates a Python virtual environment with `esptool`, which needs Python 3.10 or newer.
3. If the board is not detected, hold **BOOT**, press **PWR**, release **BOOT** and run the script again.

### Any OS with esptool

```bash
pip install esptool
esptool --chip esp32c6 -b 921600 write-flash \
  0x0 release/bootloader.bin \
  0x8000 release/partitions.bin \
  0xe000 release/boot_app0.bin \
  0x10000 release/SpotifyPilot.bin
```

The [ESP Web Flasher](https://espressif.github.io/esptool-js/) in Chrome or Edge works too, with the same files and offsets.

> **Settings survive** a cable flash, because NVS is not erased. The cover cache is formatted again only when the partition table changes.

### Over Wi-Fi (OTA)

Once SpotiPilot is installed, open the web panel, go to **Update**, choose `SpotifyPilot.bin` and click **Upload update**. Two app slots (A/B) keep the previous version if an upload is interrupted.

## Building from source

### Toolchain

| Component | Version used for 6.4 |
|---|---|
| Arduino IDE 2.x or arduino-cli | — |
| Board package **esp32 by Espressif** | 3.3.3 |
| **lvgl** | 9.3.0 |
| **ArduinoJson** | 7.4.2 |
| **XPowersLib** | 0.3.3 |

Everything else (WiFi, WebServer, HTTPClient, LittleFS, Update, Preferences, mDNS, the ROM JPEG decoder) ships with the board package.

### LVGL configuration

Copy [`firmware/lv_conf.h`](../firmware/lv_conf.h) to your Arduino **libraries** folder, next to the `lvgl` folder (not inside it):

```
Arduino/libraries/
├── lv_conf.h
├── lvgl/
├── ArduinoJson/
└── XPowersLib/
```

The important settings are `LV_COLOR_DEPTH 16`, `LV_DEF_REFR_PERIOD 20` and `LV_USE_ARC 1`, and the fonts used by the UI must be enabled.

### Board settings

| Option | Value |
|---|---|
| Board | ESP32C6 Dev Module |
| Flash Size | 16MB |
| Partition Scheme | any; the sketch ships its own `partitions.csv`, which takes precedence |
| USB CDC On Boot | Enabled |

The custom partition table:

```
nvs       0x9000    20 KB
otadata   0xe000     8 KB
app0      0x10000    3 MB
app1      0x310000   3 MB   (OTA)
coredump  0x610000  64 KB
covers    0x620000   5 MB   (LittleFS cover cache)
```

### arduino-cli

```bash
arduino-cli compile \
  --fqbn espressif:esp32:esp32c6:PartitionScheme=huge_app,CDCOnBoot=cdc,FlashSize=16M \
  --build-property "compiler.optimization_flags=-O2" \
  --build-property "compiler.optimization_flags.release=-O2" \
  --output-dir build \
  firmware/SpotifyPilot
```

`-O2` is optional, but it makes the UI and JPEG decoding noticeably faster than the default `-Os`. The build is about 2.2 MB, roughly 71% of one app slot.

### Version number

`FW_VERSION` at the top of `SpotifyPilot.ino`. It is shown in **Menu → About**, in the web panel and in the event log.

## Source overview

| File | Purpose |
|---|---|
| `SpotifyPilot.ino` | Setup, Wi-Fi (fast connect, roaming, captive portal), web panel, buttons, IMU gestures, alarm, standby, OTA |
| `spotify_client.cpp` | Spotify task: OAuth, player state, queue/history preview, cover download and decode, prefetch, weather |
| `music_ui.cpp` | LVGL UI: player, menu and lists, gestures, volume ring, splash, clock, messages |
| `artcache.cpp` | LittleFS cover cache (105 slots of 144×144 RGB565) |
| `bsp_lvgl_port.cpp` | Display driver, double DMA buffers, touch input, frame-time stats |
| `lcd_touch.cpp` | CST9220 touch controller |
| `imu.cpp`, `rtc.cpp` | QMI8658 accelerometer/gyroscope, PCF85063 RTC |
| `evlog.cpp` | Event log in RTC memory |
| `i18n.h` | `T(pl, en)` macro and language switch |

See [ARCHITECTURE.md](ARCHITECTURE.md) for how the parts work together.
