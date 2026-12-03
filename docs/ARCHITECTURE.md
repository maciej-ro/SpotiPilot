# Architecture

SpotiPilot runs entirely on one ESP32-C6: a single 160 MHz RISC-V core with 512 KB of SRAM and no PSRAM. Most design decisions follow from that memory budget.

```
┌──────────────────────── ESP32-C6 ────────────────────────┐        ┌──────────── Internet ───────────┐
│                                                          │        │                                 │
│  LVGL UI task  ◄── touch (CST9220), IMU (QMI8658), RTC   │        │  Spotify Web API  (HTTPS/OAuth) │
│      ▲                                                   │  Wi-Fi │  Cover CDN i.scdn.co  (HTTP)    │
│      │ state, covers                                     │◄──────►│  Open-Meteo  (weather)          │
│  Spotify task ── one TLS client ── JPEG decoder (ROM)    │ 2.4GHz │  NTP                            │
│      │                                                   │        │                                 │
│  Web server (panel, OTA, captive portal)                 │        │  Spotify Connect devices        │
│                                                          │        │  (phone, PC, TV, speakers)      │
│  Flash 16 MB: app A/B · NVS · coredump · cover cache     │        └─────────────────────────────────┘
└──────────────────────────────────────────────────────────┘
```

## Tasks

| Task | Role |
|---|---|
| **Arduino loop** | Wi-Fi management, web server, buttons, IMU gestures and the volume dial, alarm, standby and deep sleep, splash |
| **LVGL task** | Renders the UI into two DMA line buffers (480×12 px each) and flushes them over QSPI at 40 MHz. Touch is polled every 15 ms. |
| **Spotify task** | Talks to the Web API and owns the single TLS connection. It polls the player, fetches the queue and history, downloads and decodes covers, prefetches, and fetches the weather. |

The UI and the Spotify task share data through small locked structures. UI callbacks never call locking functions, because the LVGL mutex is not recursive.

## Instant track change

1. The Spotify task reads `/me/player/queue` (the next **5** tracks) and keeps a history of the previous **5**.
2. When you press next or previous, the UI renders the predicted track immediately: title, artist and the cover from the flash cache. Then it sends the command.
3. For 4 seconds, stale player-state responses that still report the old track are ignored.
4. While the remote is idle, covers of the upcoming tracks are downloaded and cached, one per loop cycle.

## Covers

- **Download:** covers come over plain **HTTP** from `i.scdn.co` when available, which skips a TLS handshake on a busy single TLS client. HTTPS is the fallback.
- **Decode:** the ROM TJpgDec decodes them to 144×144 RGB565, and the dominant colour is computed for the optional tinted background.
- **Cache:** `artcache.cpp` stores up to **105** covers on a 5 MB LittleFS partition, keyed by an FNV hash of the URL. A cached cover appears instantly, even offline.
- **Write timing (since 6.4):** erasing flash stalls the CPU, so writing a cover could freeze the screen for 0.3–0.7 s. The write of the cover on screen is deferred until nobody has touched the remote for **3 s**, and only happens if that cover is still the one displayed. Prefetching runs only under the same idle condition.

## Fast start

- **Wi-Fi:** the last SSID, BSSID and channel are stored in NVS, so the remote connects directly. If that fails within 4 s, it falls back to a full scan.
- **Spotify:** the access token and its expiry are stored in NVS, so the first API calls need no token refresh.
- **Roaming:** when RSSI drops below −70 dBm, the remote looks for a stronger access point of the same network. It checks at most every 3 minutes.

## Memory budget

- **TLS:** there is a single TLS client, since each TLS session costs roughly 40–50 KB of heap.
- **Prefetch guard:** a cover being prefetched needs a temporary 41 KB buffer, so prefetching only runs when there is more than 110 KB of free heap and a large enough contiguous block.
- **Web panel:** pages are sent in chunks, so a full page never sits in RAM at once.

## Performance (6.3–6.4)

- **Build:** compiled with `-O2` instead of `-Os`.
- **Display:** double DMA buffers, so LVGL renders while the previous chunk is still being sent.
- **Refresh:** `LV_DEF_REFR_PERIOD` is 20 ms, and touch is read every 15 ms.
- **Frame-time statistics:** `bsp_render_stats` reports the average and the **maximum over the last 60 s**, ignoring the first 15 s after boot. These are shown in **About** and on the **Update** tab. A typical average is about 20–25 ms, roughly 40 fps.

## Persistence

| Where | What |
|---|---|
| NVS `cv` | Wi-Fi networks, fast-connect data |
| NVS `sp` | Spotify app credentials, refresh and access token |
| NVS `ui` | UI settings, language, buttons, alarm, night mode… |
| NVS `skips` | “Often skipped” statistics (24 entries, written while idle) |
| RTC memory | Event log, 24 h battery history (survive deep sleep and restart) |
| `coredump` partition | Last crash summary |
| `covers` partition | Cover cache |

## Localisation

- **Firmware:** every user-facing string is written as `T("Polski", "English")`, defined in `i18n.h`. The language is stored in NVS (`ui/lang`) and applies to both the device and the web panel.
- **Website:** the texts live in one file, see [TRANSLATING.md](TRANSLATING.md).
