# Web panel

The remote runs a small web server.

- **Open it at** the IP address shown on the screen and in **Menu → About**, or at `http://pilot.local/`.
- **Layout:** on a computer the tabs are in a side menu grouped into **Music**, **Remote** and **System**. On a phone they sit at the top of the page.
- **Language:** the PL/EN switch at the top changes the language of the panel and of the remote. Changing it restarts the remote.

A clickable preview of the real panel with sample data is in the [project website](../website/index.html#panel).

## Music

### Spotify

| Section | Settings |
|---|---|
| Status | Whether the remote is logged in and working |
| 1. Spotify app | **Client ID**, **Client secret**: from your app on developer.spotify.com (redirect URI `http://127.0.0.1:8888/callback`) |
| 2. Log in | **Log in to Spotify**, **Address from the address bar**, **Connect the remote** |
| Advanced: QR code login | **Relay page**: an optional HTTPS page that forwards the login back to the panel and enables QR login on the device |

### Alarm

**Enabled**, **Time**, **Days** (Mo–Su), **Playlist**, **Speaker**, **Starting volume (%)**, **Target volume (%)**, **Volume ramp (min)**.
**Refresh lists** reloads playlists and speakers from Spotify.

## Remote

### Display

- **Appearance:** **Brightness (%)**, **Background in the cover's colour**.
- **Screen rotation:**
  - **Rotation** (0°/90°/180°/270° or automatic),
  - **Auto rotation: reverse direction**,
  - **Calibrate rotation**: hold the remote upright with the text level, then click.
- **Language:** English (default) / Polish.

### Standby

**Dim after (s)**, **Dimmed brightness (%)**, **Turn off after (s, when idle)**, **Lifting wakes the screen**.

On battery only: **Deep sleep after (min, 0 = never)** and **Turn Wi-Fi off while the screen is off**.

### Clock & weather

- **Clock:** **Show the clock instead of a black screen**, **Also while music plays**, **Clock brightness (%)**, **Show the clock now**.
- **Weather:** **Temperature and weather under the clock**, **City**. The data comes from Open-Meteo and refreshes every 30 minutes.
- **Night mode:** **Enabled**, **From hour**, **To hour**, **Maximum brightness (%)**.

### Controls

- **Buttons:** short and long press actions for **BOOT**, **KEY** and **PWR**. A long hold on PWR always turns the remote off. The actions are: *nothing, play/pause, next track, previous track, like track, first shortcut, show shortcuts, open menu, lock/unlock volume dial*.
- **Gestures:**
  - Double tap on the case = play/pause,
  - Shake = next track,
  - Dial (turning the remote = volume),
  - Dial reverse direction,
  - Dial volume step (%).
- **On screen:** a reference of the touch gestures.

## System

### Wi-Fi

- **Wi-Fi networks:** the saved networks, with the main one marked, and **Change main network (setup)**.
- **Connection quality:** RSSI, channel, access point, TX power, Wi-Fi standard, drops since start with the last reason, and switches to a better AP.
- **Compatibility mode (no Wi-Fi 6):** try it if the connection keeps dropping.
- **Add network:** name and password.

### Battery

Charge level, voltage, charging state, estimated runtime and a 24-hour chart. The chart survives deep sleep and restarts.

### Log

The last 48 events, newest first: Wi-Fi, Spotify, updates, alarms and errors. The log survives a restart but not a power loss.

### Update

- **Upload update:** OTA upload of `SpotifyPilot.bin`.
- **Board status:** uptime, free memory and its minimum, and **screen frame** (average, and the maximum over the last minute).
- **Cover cache:** the number of stored covers and **Clear cover cache**.
- **Last restart:** if the previous reset was caused by an error, its reason is shown here. The full core-dump summary is shown on the remote's screen for 30 s after such a restart; take a photo of it for a bug report.
- **Restart.**
