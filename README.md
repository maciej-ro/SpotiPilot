# SpotiPilot

**A standalone Spotify Connect remote for the Waveshare ESP32-C6-Touch-AMOLED-2.16.**
No phone and no computer needed: it joins your Wi-Fi, logs in to Spotify and controls whatever device is playing: a speaker, phone, computer or TV.

[![SpotiPilot website preview](docs/img/hero.png)](https://kill.ninja/SpotiPilot/)

**🌐 Website: [kill.ninja/SpotiPilot](https://kill.ninja/SpotiPilot/)** · [Download ZIP](https://github.com/maciej-ro/SpotiPilot/archive/refs/heads/main.zip) · [Firmware .bin](release/SpotifyPilot.bin)

> Firmware **7.2** · Arduino-ESP32 3.3 · LVGL 9 · by **Maciej Rogacki**

---

## Features

- **Now playing:** cover art, title, artist, progress and seek, with an optional background tinted to the cover color.
- **Volume screen:** while you turn the remote, a full-screen ring shows the volume and the speaker name. The volume button next to the cover opens a big slider with the percentage.
- **Instant track change:** the remote knows the next 5 tracks in the queue and the previous 5 from history, and fetches their covers ahead of time. Skipping updates the screen immediately.
- **The whole remote is a volume knob:** the gyroscope turns rotation in your hand into volume steps (configurable, 5% by default); it can be locked from the menu or with a button.
- **Gestures:**
  - double-tap the cover to like or unlike a track (liked tracks show a small heart on the cover),
  - swipe left/right to skip,
  - swipe up/down to change the volume,
  - shake for the next track,
  - pick the remote up to wake it.
- **Artist radio:** the current artist's tracks shuffled, then similar music via Spotify Autoplay.
- **Library:** playlists, Liked Songs, recently played, queue, add to queue, add to your own playlists, device picker, shuffle and repeat.
- **Often skipped:** the remote remembers playlist and Liked Songs tracks skipped within 30 s, on any device, so you can remove them with one tap.
- **Music alarm:** days, time, playlist and speaker, a volume fade-in and a 9-minute snooze.
- **Clock with weather (Open-Meteo):** shown instead of a black screen, and optionally during playback.
- **Display options:** night mode, sleep timer, automatic screen rotation.
- **Power saving:** dimming, screen-off, Wi-Fi sleep and deep sleep on battery.
- **Built-in web panel:** every setting, OTA update, event log and crash report. The most used settings can also be changed on the remote (Menu → Settings).
- **Two languages:** English (default) and Polish, chosen right on the Wi-Fi setup page.
- **Message bubble:** short messages (next, previous, added to playlist, errors) pop up in a slim bubble on the status line.
- **5 MB cover cache** in flash (105 covers). Writes are deferred until the remote is idle, so the UI never stutters.

## Hardware

| Part | Details |
|---|---|
| Board | [Waveshare ESP32-C6-Touch-AMOLED-2.16](https://www.waveshare.com/) |
| MCU | ESP32-C6, RISC-V 160 MHz, 512 KB SRAM, no PSRAM, 16 MB flash |
| Display | 2.16" AMOLED 480×480, CO5300 over QSPI (40 MHz) |
| Touch | CST9220 |
| Sensors | QMI8658 accelerometer and gyroscope, PCF85063 RTC |
| Power | AXP2101 PMU, Li-Po battery, USB-C |
| Buttons | BOOT, KEY and PWR on the top edge (left to right) |

## Quick start

1. **Flash the firmware.** Either:
   - run [`tools/flash_firmware.bat`](tools/flash_firmware.bat) on Windows with the board on USB-C, or
   - use any ESP flasher with the files in [`release/`](release/); see [docs/BUILDING.md](docs/BUILDING.md#flashing).
2. **Connect to Wi-Fi.** On first start the remote opens a Wi-Fi network called **`Spotify-Pilot`** and shows a QR code. Connect your phone to it and pick your home **2.4 GHz** network.
3. **Open the web panel.** Use the IP address shown on screen, or `http://pilot.local/`.
4. **Connect Spotify.** Create a Spotify app at [developer.spotify.com/dashboard](https://developer.spotify.com/dashboard) with the redirect URI `http://127.0.0.1:8888/callback`. Paste the Client ID and secret on the **Spotify** tab, then click **Log in to Spotify**.
5. **Start playback** on any Spotify Connect device. The remote picks it up.

> Playback control through the Spotify Web API requires **Spotify Premium**.

Full walkthrough: **[docs/USER_GUIDE.md](docs/USER_GUIDE.md)**.

![The built-in web panel](docs/img/web-panel.png)

## Documentation

| Document | What's inside |
|---|---|
| [User guide](docs/USER_GUIDE.md) | Setup, everyday use, gestures, buttons, alarm, standby, troubleshooting |
| [Web panel](docs/WEB_PANEL.md) | Every tab and setting of the built-in web panel |
| [Building & flashing](docs/BUILDING.md) | Toolchain, libraries, `lv_conf.h`, compile flags, partition table, OTA |
| [Architecture](docs/ARCHITECTURE.md) | Tasks, data flow, cover cache, memory budget, performance notes |
| [Changelog](docs/CHANGELOG.md) | Version history |
| [Website](website/) | Project website (open `website/index.html`), with translations in one file |

## Repository layout

```
firmware/SpotifyPilot/   Arduino sketch (open SpotifyPilot.ino)
firmware/lv_conf.h       LVGL configuration used for the build
release/                 Ready-to-flash binaries for 6.9 + SHA256SUMS.txt
tools/                   Windows scripts (flashing, publishing) + FTP loader page
website/                 Project website (HTML5, PL/EN, easy to add languages)
docs/                    Documentation
```

## Website

The project website is live at **https://kill.ninja/SpotiPilot/** (also **https://maciej-ro.github.io/SpotiPilot/**). Its source is in [`website/`](website/); it is a static page, so you can also just open `index.html`.

The site is published by GitHub Pages from `website/` on every push ([workflow](.github/workflows/pages.yml)). The page on kill.ninja is a single loader file, [`tools/ftp/index.html`](tools/ftp/index.html), that shows the GitHub Pages site, so the FTP server never needs updating.

## Credits and licenses

- Firmware, web panel and website © Maciej Rogacki, released under the [MIT License](LICENSE).
- `src/externLib/esp_lcd_sh8601.*` © Espressif Systems, Apache-2.0.
- `src/port_bsp/*`: board support code based on the Waveshare demo, which uses [XPowersLib](https://github.com/lewisxhe/XPowersLib) (MIT).
- Fonts were generated with the LVGL font converter:
  - Poppins (SIL Open Font License 1.1),
  - Font Awesome Free (SIL OFL 1.1) for the heart icon.
- Libraries: [LVGL](https://lvgl.io) (MIT), [ArduinoJson](https://arduinojson.org) (MIT), Arduino-ESP32 (LGPL-2.1).
- Weather: [Open-Meteo](https://open-meteo.com) (CC BY 4.0).

SpotiPilot is an independent project and is not affiliated with Spotify AB. “Spotify” is a trademark of Spotify AB.
