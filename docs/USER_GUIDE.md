# SpotiPilot – User guide

This guide covers firmware **6.9**. Names of screens and buttons are given as they appear in the English UI. The remote and its web panel can also be switched to Polish.

## Contents

1. [What you need](#what-you-need)
2. [First start and Wi-Fi](#first-start-and-wi-fi)
3. [Connecting Spotify](#connecting-spotify)
4. [The main screen](#the-main-screen)
5. [Gestures and buttons](#gestures-and-buttons)
6. [The menu](#the-menu)
7. [Alarm](#alarm)
8. [Clock, weather and night mode](#clock-weather-and-night-mode)
9. [Standby and battery](#standby-and-battery)
10. [Updating the firmware](#updating-the-firmware)
11. [Troubleshooting](#troubleshooting)

---

## What you need

- A Waveshare **ESP32-C6-Touch-AMOLED-2.16** board, flashed with SpotiPilot; see [BUILDING.md](BUILDING.md#flashing).
- A **2.4 GHz** Wi-Fi network. The ESP32-C6 does not support 5 GHz.
- A **Spotify Premium** account. The Web API only allows playback control for Premium users.
- A phone or computer with a web browser for the one-time setup.

## First start and Wi-Fi

1. Turn the remote on: plug in USB-C or briefly press **PWR**. The start screen *SpotiPilot by Maciej Rogacki* appears with a progress bar.
2. If no network is saved yet, the remote creates its own Wi-Fi network named **`Spotify-Pilot`** and shows a QR code. Scan it or join the network manually.
3. The setup page opens by itself (captive portal). If it does not, open the address shown on the screen.
4. The remote starts in **English**. To use Polish, tap **Polski** at the top of the setup page – the page and the remote's screen switch at once (you can change it later in the web panel, *Display → Language*).
5. Pick your home network, enter the password and save. The remote restarts and joins it.

Good to know:

- **Several networks:** you can save more than one on the **Wi-Fi** tab of the web panel. The remote joins the strongest one, and moves to a stronger access point of the same network (extender or mesh) when the signal drops.
- **Fast reconnects:** the remote remembers the last channel and access point, so later starts connect quickly.
- **Changing the main network:** hold **BOOT** while powering on until you see *“Keep holding BOOT to change the Wi-Fi network…”*.

## Connecting Spotify

The remote talks to the official Spotify Web API through **your own Spotify app**. That way the login belongs to you, and the remote never sees your Spotify password.

1. Open the web panel: the remote's IP address (see **Menu → About**) or `http://pilot.local/`.
2. Go to [developer.spotify.com/dashboard](https://developer.spotify.com/dashboard) and create an app:
   - APIs used: **Web API**
   - Redirect URI: `http://127.0.0.1:8888/callback`
3. Copy the **Client ID** and **Client secret** into **Spotify → 1. Spotify app** and click **Save**.
4. In **2. Log in**, click **Log in to Spotify**. Spotify opens in a new tab. Log in and click **Agree**.
5. You land on a page with an error at `127.0.0.1`. **That is expected.** Copy the whole address from the browser bar, paste it into **Address from the address bar** and click **Connect the remote**.
6. The panel shows *“Done! The remote is connected to Spotify.”*

**Optional: QR code login.** If you host a small relay page over HTTPS (for example on GitHub Pages), enter it under **Advanced: QR code login**. You can then log in by scanning a QR code on the remote's screen, and the browser returns to the panel automatically.

## The main screen

| Element | What it does |
|---|---|
| Status bar | Wi-Fi strength, connection status, battery level |
| Green menu button (left of the cover) | Opens the menu |
| Cover | Tap: shortcuts to pinned playlists (up to 4). Double-tap: like / unlike. A small green heart in the corner means the track is in your Liked Songs. |
| Volume button (right of the cover) | Opens a full-screen volume view: a big slider and the percentage. Drag the slider or use **−** / **+** (5% steps); tap outside or wait 4 s to close. |
| Progress bar | Elapsed and total time. Drag to seek. |
| Previous / Play-Pause / Next | Playback control |
| Message bubble | Short messages (*Next »*, *Added to playlist*, errors) pop up in a slim dark bubble over the status line and fade out after a moment. |

**Instant track change.** The remote keeps the next 5 tracks from the queue and the previous 5 from history, and fetches their covers ahead of time. When you skip, the new title and cover appear at once, and Spotify confirms in the background.

## Gestures and buttons

### On screen

- **Swipe left / right:** next / previous track. A swipe that starts on the cover jumps to the next pinned shortcut instead.
- **Swipe up / down:** volume ±10%.
- **Tap the cover:** playlist shortcuts.
- **Double-tap the cover:** add to Liked Songs, with a heart animation. Double-tap a liked track again to remove it from Liked Songs.
- **Hold a playlist in the menu:** pin it to the shortcuts.
- **Hold a track in a list:** add it to the queue.

### Motion

These are set on the **Controls** tab.

- **Dial:** turn the remote in your hand to change the volume. The volume moves by the *volume step* (5% by default) for every ~22° of rotation. A full-screen volume view shows a ring, the percentage and the speaker name; it closes after 1.5 s or when you tap the screen.
- **Shake:** next track.
- **Double tap on the case:** play/pause.
- **Lifting wakes the screen.** This one is on the **Standby** tab.

### Physical buttons

The three buttons are on the top edge. From the left: **BOOT**, **KEY**, **PWR**.

| Button | Short press | Long press (~1 s) |
|---|---|---|
| BOOT | configurable | configurable. Held for 3 s while powering on, it starts Wi-Fi setup. |
| KEY | configurable | configurable |
| PWR | configurable | holding it turns the remote off |

Available actions: *nothing, play/pause, next track, previous track, like track, first shortcut, show shortcuts, open menu, lock/unlock volume dial*.
When the screen is off, the first press only wakes it.

## The menu

The menu is short and grouped. Rows with an arrow **›** open a submenu; the back button (or a swipe to the right) returns one level up.

**Now playing: <title> ›** – everything about the current track:

- **Album: …** / **Artist: …** play the album or the artist.
- **Radio: …** plays all tracks of the current artist shuffled. When they run out, Spotify carries on with similar music, provided **Autoplay** is on in the Spotify app (Settings → Playback). Shuffle stays on afterwards.
- **Add to playlist** adds the track to one of your playlists.
- **Add to / Remove from Liked Songs.**

**Library ›**

- **Playlists:** hold one to pin it to the cover shortcuts. Liked Songs are at the top of the list.
- **Recently played** and **Queue.**
- **Often skipped:** tracks from your playlists and Liked Songs that were skipped within the first 30 s, whether you skipped on the remote, your phone, a computer or a speaker. Going back, picking another track yourself or switching playlists does not count. *Remove* takes the track off that playlist (or out of Liked Songs); holding a row forgets it. Only playlists you own can be edited.

**Playback ›**

- **Shuffle** and **Repeat:** toggle in place.
- **Sleep timer:** pause after 15, 30, 45, 60 or 90 minutes.

**Devices** – move playback to another Spotify Connect device.

**Settings ›** – the most used options from the web panel, changed with a tap and saved at once:

- **Volume dial: on / locked:** turns the turn-the-remote volume control on or off, so the volume does not change when you carry or put the remote down.
- **Screen rotation:** 0° → 90° → 180° → 270° → automatic.
- **Brightness:** 25 / 50 / 75 / 100%.
- **Cover-coloured background**, **Lift to wake**, **Wi-Fi off when screen off** (battery saving).
- **Clock instead of black** and **Clock while playing.**
- **Night mode** (uses the hours set in the web panel).
- **Tap = play/pause** and **Shake = next** (motion gestures).
- **Settings QR code:** opens the web panel on your phone for everything else.

**About** – version, IP address, Wi-Fi, memory, screen frame time, author.

## Alarm

On the **Alarm** tab:

1. Turn it on and set the time and days.
2. Pick a playlist and a speaker. The default speaker is *the device that played last*.
3. Set the starting volume, the target volume and the ramp time.

When the alarm rings, the screen shows **Snooze 9 min** and **Stop**. The alarm stops by itself after 30 minutes. A remote in deep sleep wakes up 2 minutes early.
If a playlist or speaker is missing from the lists, turn that speaker on and click **Refresh lists**.

## Clock, weather and night mode

- **Clock** (**Clock & weather** tab): turn on *Show the clock instead of a black screen*. Turn on *Also while music plays* to see it during playback, with the track title below. *Show the clock now* previews it immediately.
- **Weather:** enter a city. The remote looks it up via Open-Meteo and refreshes the weather every 30 minutes.
- **Night mode:** between the hours you choose, the screen is capped at a lower brightness and the clock turns red.

## Standby and battery

On the **Standby** tab:

- **Dim after (s)** and **Dimmed brightness (%)**.
- **Turn off after (s, when idle):** the screen turns off, or shows the clock if that is enabled.
- **Deep sleep after (min):** battery only. Touch the screen to wake the remote.
- **Turn Wi-Fi off while the screen is off:** battery only. The web panel is unreachable until you touch the remote.

The **Battery** tab shows the charge level, the voltage and a 24-hour chart. It also shows an estimated runtime after about 30 minutes on battery.

## Updating the firmware

### Over Wi-Fi (recommended)

1. Download `SpotifyPilot.bin` from [`release/`](../release/).
2. Web panel → **Update** → choose the file → **Upload update**. Keep the page open.
3. The remote shows *“Installing a new version over Wi-Fi… Don't turn the remote off.”* and restarts.

Settings, networks, the Spotify login and the cover cache are kept. Flash has two firmware slots (A/B), so an interrupted upload leaves the previous version running.

### By cable

See [BUILDING.md → Flashing](BUILDING.md#flashing).

## Troubleshooting

| Problem | What to do |
|---|---|
| Does not connect to Wi-Fi | Use a 2.4 GHz network and check the password. If the connection keeps dropping, turn on **Compatibility mode (no Wi-Fi 6)** on the Wi-Fi tab, which also shows signal, channel, TX power and drops. |
| The Spotify login window does not appear | Log out of Spotify in that browser or use a private window. After logging in, copy the **whole** address. |
| *“Menu is available once connected to Spotify”* | Nothing is playing yet, or the login expired. Start playback on any device, or log in again. |
| Private playlists or likes are missing | Log in again. Newer features (likes, history) need fresh consent. |
| The clock does not show | Enable *Show the clock instead of a black screen*, and *Also while music plays* if music is playing. Use *Show the clock now* to test. |
| No weather | Check the city name on the Clock & weather tab. The remote retries the lookup every 5 minutes. |
| The screen stutters | Check *screen frame* in **About** or on the **Update** tab. An average of 20–25 ms is normal, and the maximum covers the last minute. |
| Covers look wrong or old | **Update → Clear cover cache.** |
| The remote froze or restarted | The **Log** tab has the event history, and the **Update** tab shows the reason of the last error restart. After a crash the remote also shows a crash report on screen for 30 s; take a photo of it. Include it, with the version number, in a bug report. |
