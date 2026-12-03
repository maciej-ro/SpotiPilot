# Changelog

## 7.2 · December 2026 · current

- **Settings on the remote:** Menu → *Settings ›* now has the most used web-panel options, each toggled with a tap and saved at once: volume dial lock, screen rotation, brightness, cover-coloured background, lift to wake, Wi-Fi off when the screen is off, clock instead of black, clock while playing, night mode, tap = play/pause and shake = next.

## 7.1.1 · December 2026

- New **Playback ›** submenu with shuffle, repeat and the sleep timer; *Now playing ›* now holds only options for the current track. Top level: Now playing ›, Library ›, Playback ›, Devices, Settings ›, About.

## 7.1 · December 2026

- **Tidier menu.** The top level has five rows: **Now playing ›**, **Library ›**, **Devices**, **Settings ›** and **About**. Track options (album, artist, radio, add to playlist, like/unlike) and playback options (shuffle, repeat, sleep timer) live under *Now playing*; playlists, recently played, queue and often skipped under *Library*; the volume dial lock and the settings QR code under *Settings*. Back returns one level up.
- **Covers of upcoming tracks load reliably again.** A single timeout of the cover server no longer switched cover prefetching off until a restart; prefetch now falls back to HTTPS, frees the Spotify connection when RAM is short, retries failed downloads, and re-reads the queue if it could not be loaded.

## 7.0.1 · December 2026

- The message bubble now looks like the one in the website demo: a slim, wide pill sitting on the status line, between the Wi-Fi bars and the battery.
- **Liked tracks show a small green heart** in the bottom-right corner of the cover.

## 7.0 · December 2026

- **Message bubble:** all short messages – next / previous, added to playlist or queue, button actions and errors – now appear in a dark rounded bubble at the top of the screen (as in the website demo) instead of green or red text in the status line.
- **Volume button instead of the heart:** the button right of the cover opens a full-screen volume view with a big slider, the percentage and the speaker name, plus − / + buttons. Liking moves to a double-tap of the cover, which now toggles: a second double-tap removes the track from Liked Songs.
- Website and user guide updated (new demo: volume button and slider).

## 6.9.1 · December 2026

- **English is now the default language** on a new (or reset) remote.
- **Language choice during first setup:** the Wi-Fi setup page has an *English / Polski* switch at the top; it changes the page and the remote's screen right away and is remembered.
- Weather city lookup follows the chosen language.

## 6.9 · December 2026

- **“Often skipped” fixed and extended.** A skip is now detected from Spotify's playback state (the track changed within the first 30 s, same playlist, not a “previous” or a track you picked), so skips made on the phone, computer or speaker count too.
- Liked Songs count as well; *Remove* takes such a track out of Liked Songs.
- No more double counting when “next” is pressed twice quickly; tracks show up after the first skip.
- Skip statistics are written to flash only while the remote is idle.

## 6.8 · December 2026

- **Artist radio:** Menu → *Radio: <artist>* plays all of the current artist's tracks shuffled; when they run out, Spotify continues with similar music if **Autoplay** is on in the Spotify app. (Spotify's own artist radio, recommendations, related artists and artist top tracks are no longer available to development-mode Web API apps.)

## 6.7 · December 2026

- **Volume dial lock on the remote:** Menu → *Volume dial: on / locked* toggles it in place, and a new button action *lock/unlock volume dial* can be assigned to BOOT, KEY or PWR. The setting is the same one as in the web panel and is saved.

## 6.6 · December 2026

- **New volume screen**, matching the website demo: a black full-screen view with a large ring, the percentage in big digits and the speaker name, instead of a ring drawn over the cover.
- A tap closes the volume view immediately.

## 6.4 · December 2026

- **Screen freezes fixed.** Covers are written to flash only after 3 s without touch, so flash erase no longer stalls the UI while you use the remote.
- Covers of upcoming tracks are prefetched only while the remote is idle.
- **Screen frame** statistics now show the maximum over the last minute and ignore startup.

## 6.3 · performance

- Whole-code speed review, built with `-O2`.
- Double display buffer and faster touch polling.
- Frame-time measurement in **About** and in the web panel.

## 6.x · instant switching

- The next 5 tracks from the queue and the previous 5 from history are known in advance, and their covers are prefetched.
- 5 MB cover cache (105 covers), with covers downloaded over plain HTTP.
- Fast start: remembered Wi-Fi channel and access point, and a stored Spotify access token.
- Adjustable volume step for the dial.
- Start screen “SpotiPilot by Maciej Rogacki”.

## 5.x · gestures and library

- Volume dial: turn the remote in your hand, with a volume ring on screen.
- Double-tap the cover to like, with a heart animation.
- “Add to playlist” and “Often skipped”.
- Polish and English UI, desktop layout of the web panel, **Menu → About**.

## 4.x · web panel and reliability

- Tabbed web panel and OTA update.
- Several Wi-Fi networks, roaming to a stronger access point, compatibility mode (no Wi-Fi 6).
- BOOT button actions. The QR code moved to the menu.
- Alarm, night mode, clock with weather, sleep timer, event log.

## 3.x and earlier · beginnings

- The project grew from a voice-assistant prototype into a Spotify Connect remote.
- Now-playing screen with cover art, playlists, device picker.
- Cable flashing script.
