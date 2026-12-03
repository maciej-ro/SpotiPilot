/*
 * Spotify Pilot – pilot Spotify Connect dla Waveshare ESP32-C6-Touch-AMOLED-2.16
 *
 * Pokazuje, co gra na dowolnym urządzeniu Spotify (telefon, komputer, głośnik),
 * i steruje nim dotykiem: poprzedni / play-pauza / następny, głośność.
 * Działa samodzielnie przez Wi-Fi – komputer nie jest potrzebny.
 *
 * Pierwsze uruchomienie: płytka wystawia sieć Wi-Fi "Spotify-Pilot" ze stroną konfiguracji.
 * Logowanie do Spotify: strona ustawień płytki – http://<IP płytki>/ (adres widać na ekranie).
 * BOOT: krótko = play/pauza; przytrzymany 3 s przy włączaniu = zmiana sieci Wi-Fi.
 * Menu (przycisk po lewej od okładki): playlisty, historia, kolejka, urządzenia, wyłącznik czasowy,
 * powtarzanie, losowo. Serduszko po prawej: polub utwór. Pasek postępu: przewijanie.
 * Czuwanie, zegar, głęboki sen, obrót ekranu i aktualizacja przez Wi-Fi: strona ustawień płytki.
 */
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <ESPmDNS.h>
#include <esp_system.h>
#include "esp_core_dump.h"
#include <Update.h>
#include <esp_wifi.h>
#include <esp_sleep.h>
#include <driver/rtc_io.h>
#include <time.h>
#include "imu.h"
#include "rtc.h"
#include "evlog.h"
#include "artcache.h"
#include <esp_sntp.h>

#include "lvgl.h"
#include "bsp_lvgl_port.h"
#include "user_config.h"
#include "src/port_bsp/i2c_bsp.h"
#include "src/port_bsp/axp2101_bsp.h"
#include "music_ui.h"
#include "spotify_client.h"
#include "i18n.h"

#define FW_VERSION   "7.2"
#define AP_NAME      "Spotify-Pilot"
#define HOSTNAME     "pilot"
#define BOOT_BTN_PIN BSP_BOOT_BUTTON
#define KEY_BTN_PIN  10   // przycisk KEY (wg schematu GPIO10)
#define REDIRECT_URI "http://127.0.0.1:8888/callback"
#define SCOPES       "user-read-playback-state user-modify-playback-state user-read-currently-playing playlist-read-private playlist-read-collaborative user-library-read user-library-modify user-read-recently-played playlist-modify-private playlist-modify-public"

I2cMasterBus i2cbus(BSP_I2C_SCL, BSP_I2C_SDA, I2C_NUM_0);
static WebServer web(80);
static String cfg_ssid, cfg_pass;
#define NET_MAX 3
static String net_ssid[NET_MAX], net_pass[NET_MAX];   // [0] = sieć główna (z portalu)

// ustawienia ekranu i czuwania (strona ustawień płytki)
struct UiCfg {
  int dim_s = 60, off_s = 180;          // przyciemnienie / wygaszenie po tylu sekundach bez dotyku
  int bright = 100, dim_lvl = 25;       // jasność normalna / przyciemniona (%)
  bool clock = true;                    // zegar w czuwaniu zamiast czarnego ekranu
  int clock_lvl = 15;                   // jasność zegara (%)
  bool artbg = true;                    // tło w kolorze okładki
  int deep_min = 30;                    // głęboki sen po tylu minutach (na baterii); 0 = nigdy
  bool lift = true;                     // podniesienie budzi ekran
  int rot = 0;                          // 0..3 = stały obrót ×90°, 4 = automatycznie
  bool rot_rev = false;                 // auto: odwrotny kierunek
  float calib = 1000;                   // kąt grawitacji w pozycji normalnej (1000 = brak kalibracji)
  // budzik
  bool al_on = false;
  int al_h = 7, al_m = 0, al_days = 0x1F;   // bity: 0 = pon … 6 = niedz (domyślnie pon–pt)
  String al_uri = "liked", al_name = "Polubione utwory", al_dev, al_dev_name;
  int al_v0 = 10, al_v1 = 50, al_ramp = 3;   // głośność od/do (%), narastanie (min)
  // przyciski i gesty: 0 nic, 1 play/pauza, 2 następny, 3 poprzedni, 4 polub, 5 pierwszy skrót, 6 skróty, 7 menu
  int key_act = 2, pwr_act = 1;
  int boot_act = 1, boot_long = 6, key_long = 3;   // BOOT krótko/długo, KEY długo
  bool tap = true, shake = true;           // podwójne stuknięcie = play/pauza, potrząśnięcie = następny
  bool twist = true, twist_rev = false;    // pokrętło: obrót pilota w dłoni = głośność
  int twist_step = 5;                      // pokrętło: o ile % na jeden krok (~22° obrotu)
  // tryb nocny
  bool night = false;
  int night_from = 22, night_to = 7, night_lvl = 10;
  bool wifi_noax = false;   // tryb zgodności: bez Wi-Fi 6 (802.11ax)
  bool wifi_save = true;    // na baterii: Wi-Fi wyłączone, gdy ekran zgaszony (wraca po dotknięciu)
  bool clock_play = true;   // zegar po czasie wygaszenia także, gdy gra muzyka
} ucfg;

static void load_ucfg() {
  Preferences p;
  p.begin("ui", true);
  g_lang = p.getUChar("lang", 1) ? 1 : 0;   // domyślnie angielski (do wyboru przy pierwszej konfiguracji)
  ucfg.dim_s = p.getInt("dim_s", ucfg.dim_s);
  ucfg.off_s = p.getInt("off_s", ucfg.off_s);
  ucfg.bright = p.getInt("bright", ucfg.bright);
  ucfg.dim_lvl = p.getInt("dim_lvl", ucfg.dim_lvl);
  ucfg.clock = p.getBool("clock", ucfg.clock);
  ucfg.clock_lvl = p.getInt("clock_lvl", ucfg.clock_lvl);
  ucfg.artbg = p.getBool("artbg", ucfg.artbg);
  ucfg.deep_min = p.getInt("deep_min", ucfg.deep_min);
  ucfg.lift = p.getBool("lift", ucfg.lift);
  ucfg.rot = p.getInt("rot", ucfg.rot);
  ucfg.rot_rev = p.getBool("rot_rev", ucfg.rot_rev);
  ucfg.calib = p.getFloat("calib", ucfg.calib);
  ucfg.al_on = p.getBool("al_on", ucfg.al_on);
  ucfg.al_h = p.getInt("al_h", ucfg.al_h);
  ucfg.al_m = p.getInt("al_m", ucfg.al_m);
  ucfg.al_days = p.getInt("al_days", ucfg.al_days);
  ucfg.al_uri = p.getString("al_uri", ucfg.al_uri);
  ucfg.al_name = p.getString("al_name", ucfg.al_name);
  ucfg.al_dev = p.getString("al_dev", ucfg.al_dev);
  ucfg.al_dev_name = p.getString("al_devn", ucfg.al_dev_name);
  ucfg.al_v0 = p.getInt("al_v0", ucfg.al_v0);
  ucfg.al_v1 = p.getInt("al_v1", ucfg.al_v1);
  ucfg.al_ramp = p.getInt("al_ramp", ucfg.al_ramp);
  ucfg.key_act = p.getInt("key_act", ucfg.key_act);
  ucfg.pwr_act = p.getInt("pwr_act", ucfg.pwr_act);
  ucfg.boot_act = p.getInt("boot_act", ucfg.boot_act);
  ucfg.boot_long = p.getInt("boot_long", ucfg.boot_long);
  ucfg.key_long = p.getInt("key_long", ucfg.key_long);
  ucfg.tap = p.getBool("tap", ucfg.tap);
  ucfg.shake = p.getBool("shake", ucfg.shake);
  ucfg.twist = p.getBool("twist", ucfg.twist);
  ucfg.twist_rev = p.getBool("twrev", ucfg.twist_rev);
  ucfg.twist_step = p.getInt("twstep", ucfg.twist_step);
  ucfg.night = p.getBool("night", ucfg.night);
  ucfg.night_from = p.getInt("n_from", ucfg.night_from);
  ucfg.night_to = p.getInt("n_to", ucfg.night_to);
  ucfg.night_lvl = p.getInt("n_lvl", ucfg.night_lvl);
  ucfg.wifi_noax = p.getBool("noax", ucfg.wifi_noax);
  ucfg.wifi_save = p.getBool("wsave", ucfg.wifi_save);
  ucfg.clock_play = p.getBool("clkpl", ucfg.clock_play);
  p.end();
}
// blokada pokrętła z menu pilota albo z przycisku – zapis do NVS robi pętla główna (nie zadanie ekranu)
static volatile bool ucfg_dirty = false;
static bool twist_get() { return ucfg.twist; }
static void twist_toggle() {
  ucfg.twist = !ucfg.twist;
  ucfg_dirty = true;
}
// menu pilota → Ustawienia: te same przełączniki co w panelu WWW (zapis i zastosowanie w pętli głównej)
static volatile bool artbg_dirty = false;
static const int BRIGHT_STEPS[] = {25, 50, 75, 100};
static int set_count() { return 11; }
static String set_label(int k) {
  auto oo = [](bool on) { return String(on ? T("wł.", "on") : T("wył.", "off")); };
  static const char *const ROT_PL[] = {"0°", "90°", "180°", "270°", "automatyczny"};
  static const char *const ROT_EN[] = {"0°", "90°", "180°", "270°", "automatic"};
  switch (k) {
    case 0: return String(T("Pokrętło głośności: ", "Volume dial: ")) + (ucfg.twist ? T("włączone", "on") : T("zablokowane", "locked"));
    case 1: return String(T("Obrót ekranu: ", "Screen rotation: ")) + (g_lang ? ROT_EN : ROT_PL)[ucfg.rot < 0 || ucfg.rot > 4 ? 0 : ucfg.rot];
    case 2: return String(T("Jasność: ", "Brightness: ")) + ucfg.bright + "%";
    case 3: return String(T("Tło w kolorze okładki: ", "Cover-coloured background: ")) + oo(ucfg.artbg);
    case 4: return String(T("Podniesienie budzi: ", "Lift to wake: ")) + oo(ucfg.lift);
    case 5: return String(T("Wi-Fi off przy zgaszonym: ", "Wi-Fi off when screen off: ")) + oo(ucfg.wifi_save);
    case 6: return String(T("Zegar zamiast czerni: ", "Clock instead of black: ")) + oo(ucfg.clock);
    case 7: return String(T("Zegar także przy muzyce: ", "Clock while playing: ")) + oo(ucfg.clock_play);
    case 8: return String(T("Tryb nocny: ", "Night mode: ")) + oo(ucfg.night);
    case 9: return String(T("Stuknięcie = play/pauza: ", "Tap = play/pause: ")) + oo(ucfg.tap);
    case 10: return String(T("Potrząśnięcie = następny: ", "Shake = next: ")) + oo(ucfg.shake);
  }
  return "";
}
static void set_act(int k) {   // wywoływane z wątku ekranu – tylko zmiana wartości, reszta w loop()
  switch (k) {
    case 0: ucfg.twist = !ucfg.twist; break;
    case 1: ucfg.rot = (ucfg.rot + 1) % 5; break;   // 0° → 90° → 180° → 270° → auto
    case 2: {
      int i = 0;
      while (i < 4 && BRIGHT_STEPS[i] <= ucfg.bright) i++;
      ucfg.bright = BRIGHT_STEPS[i % 4];
      break;
    }
    case 3: ucfg.artbg = !ucfg.artbg; artbg_dirty = true; break;
    case 4: ucfg.lift = !ucfg.lift; break;
    case 5: ucfg.wifi_save = !ucfg.wifi_save; break;
    case 6: ucfg.clock = !ucfg.clock; break;
    case 7: ucfg.clock_play = !ucfg.clock_play; break;
    case 8: ucfg.night = !ucfg.night; break;
    case 9: ucfg.tap = !ucfg.tap; break;
    case 10: ucfg.shake = !ucfg.shake; break;
  }
  ucfg_dirty = true;
}
static void save_ucfg() {
  Preferences p;
  p.begin("ui", false);
  p.putInt("dim_s", ucfg.dim_s);
  p.putInt("off_s", ucfg.off_s);
  p.putInt("bright", ucfg.bright);
  p.putInt("dim_lvl", ucfg.dim_lvl);
  p.putBool("clock", ucfg.clock);
  p.putInt("clock_lvl", ucfg.clock_lvl);
  p.putBool("artbg", ucfg.artbg);
  p.putInt("deep_min", ucfg.deep_min);
  p.putBool("lift", ucfg.lift);
  p.putInt("rot", ucfg.rot);
  p.putBool("rot_rev", ucfg.rot_rev);
  p.putFloat("calib", ucfg.calib);
  p.putBool("al_on", ucfg.al_on);
  p.putInt("al_h", ucfg.al_h);
  p.putInt("al_m", ucfg.al_m);
  p.putInt("al_days", ucfg.al_days);
  p.putString("al_uri", ucfg.al_uri);
  p.putString("al_name", ucfg.al_name);
  p.putString("al_dev", ucfg.al_dev);
  p.putString("al_devn", ucfg.al_dev_name);
  p.putInt("al_v0", ucfg.al_v0);
  p.putInt("al_v1", ucfg.al_v1);
  p.putInt("al_ramp", ucfg.al_ramp);
  p.putInt("key_act", ucfg.key_act);
  p.putInt("pwr_act", ucfg.pwr_act);
  p.putInt("boot_act", ucfg.boot_act);
  p.putInt("boot_long", ucfg.boot_long);
  p.putInt("key_long", ucfg.key_long);
  p.putBool("tap", ucfg.tap);
  p.putBool("shake", ucfg.shake);
  p.putBool("twist", ucfg.twist);
  p.putBool("twrev", ucfg.twist_rev);
  p.putInt("twstep", ucfg.twist_step);
  p.putBool("night", ucfg.night);
  p.putInt("n_from", ucfg.night_from);
  p.putInt("n_to", ucfg.night_to);
  p.putInt("n_lvl", ucfg.night_lvl);
  p.putBool("noax", ucfg.wifi_noax);
  p.putBool("wsave", ucfg.wifi_save);
  p.putBool("clkpl", ucfg.clock_play);
  p.end();
}

// ---- historia baterii: co 5 min, 24 h; przetrwa głęboki sen i restart (pamięć RTC)
#define BH_N 288
RTC_NOINIT_ATTR static uint8_t bh_val[BH_N];   // % (bit 7 = ładowanie), 255 = brak
RTC_NOINIT_ATTR static uint32_t bh_slot, bh_magic;
static void bat_log() {
  time_t now = time(NULL);
  if (now < 1700000000) return;   // brak aktualnego czasu
  uint32_t slot = now / 300;
  if (bh_magic != 0xBA77E21 || slot - bh_slot > BH_N || slot < bh_slot) {
    memset(bh_val, 255, sizeof(bh_val));
    bh_slot = slot;
    bh_magic = 0xBA77E21;
  }
  int pc = Axp2101_BatteryPercent();
  if (pc < 0) return;
  for (uint32_t s = bh_slot + 1; s < slot; s++) bh_val[s % BH_N] = 255;   // przerwa (np. wyłączony)
  bh_val[slot % BH_N] = pc | (Axp2101_IsCharging() ? 0x80 : 0);
  bh_slot = slot;
}
// szacowany czas pracy (h) z tempa rozładowania w ostatnich ~3 h; -1 gdy nie da się policzyć
static float bat_hours_left() {
  if (bh_magic != 0xBA77E21) return -1;
  int now_v = bh_val[bh_slot % BH_N];
  if (now_v == 255 || now_v & 0x80) return -1;
  int oldest = -1, age = 0;
  for (int k = 1; k <= 36; k++) {   // do 3 h wstecz, tylko ciągłe rozładowanie
    int v = bh_val[(bh_slot - k) % BH_N];
    if (v == 255 || v & 0x80) break;
    oldest = v;
    age = k;
  }
  if (oldest < 0 || age < 6 || oldest <= now_v) return -1;
  float per_h = (oldest - now_v) / (age / 12.0f);
  return now_v / per_h;
}
static bool imu_ok = false;
static float acc_x = 0, acc_y = 0, acc_z = 1;   // ostatni odczyt akcelerometru
static volatile bool ota_busy = false;
static volatile bool force_clock = false;   // "Pokaż zegar teraz" z panelu
static String relay_url;   // strona pośrednia HTTPS do logowania kodem QR (opcjonalna)
static String crash_msg;   // pokazywany na ekranie i na stronie ustawień
static String crash_dump; // szczegóły z zapisu awarii (coredump) – adresy do analizy

// Odczyt podsumowania awarii zapisanego przez ESP-IDF we flashu (partycja coredump)
static String read_coredump() {
  if (esp_core_dump_image_check() != ESP_OK) return "";
  esp_core_dump_summary_t *sm = (esp_core_dump_summary_t *)malloc(sizeof(esp_core_dump_summary_t));
  if (!sm) return "";
  String out;
  if (esp_core_dump_get_summary(sm) == ESP_OK) {
    char b[200];
    char sha[9] = {0};
    memcpy(sha, sm->app_elf_sha256, 8);   // SHA256 programu jako tekst – po nim rozpoznam wersję
    snprintf(b, sizeof(b), "Program: %s\nZadanie: %s\nPC: %08lx\nRA: %08lx\nPrzyczyna: %lu, adres: %08lx\nStos:",
             sha, sm->exc_task, (unsigned long)sm->exc_pc, (unsigned long)sm->ex_info.ra,
             (unsigned long)sm->ex_info.mcause, (unsigned long)sm->ex_info.mtval);
    out = b;
    int cnt = 0;
    for (uint32_t i = 0; i + 4 <= sm->exc_bt_info.dump_size && cnt < 14; i += 4) {
      uint32_t v;
      memcpy(&v, sm->exc_bt_info.stackdump + i, 4);
      bool code = (v >= 0x42000000 && v < 0x42800000) || (v >= 0x40800000 && v < 0x40880000);
      if (code) {
        char a[12];
        snprintf(a, sizeof(a), " %08lx", (unsigned long)v);
        out += a;
        cnt++;
      }
    }
  }
  free(sm);
  esp_core_dump_image_erase();
  return out;
}

// ---------------------------------------------------------------- pomocnicze

static String esc(const String &s) {
  String o;
  for (char c : s) {
    if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;"; else if (c == '&') o += "&amp;"; else o += c;
  }
  return o;
}

static String urlenc(const String &s) {
  String o;
  const char *hex = "0123456789ABCDEF";
  for (unsigned char c : s) {
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
    else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; }
  }
  return o;
}

static String settings_url();

static void load_relay() {
  Preferences p;
  p.begin("sp", true);
  relay_url = p.getString("relay", "");
  p.end();
}

// adres przekierowania po zalogowaniu: strona pośrednia (logowanie kodem QR) albo 127.0.0.1 (wklejanie adresu)
static String redirect_uri() { return relay_url.length() ? relay_url : String(REDIRECT_URI); }

static String auth_url() {
  String u = "https://accounts.spotify.com/authorize?client_id=" + urlenc(spotify_client_id()) +
             "&response_type=code&show_dialog=true&redirect_uri=" + urlenc(redirect_uri()) + "&scope=" + urlenc(SCOPES);   // zawsze okno zgody Spotify
  if (relay_url.length()) u += "&state=" + urlenc(settings_url() + "/cb");   // strona pośrednia odeśle kod tutaj
  return u;
}

static const char *CSS =
  "<meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
  "<style>*{box-sizing:border-box}body{font-family:system-ui,-apple-system,'Segoe UI',sans-serif;background:#0f0f10;color:#e8e8e8;max-width:520px;margin:auto;padding:16px;line-height:1.5;font-size:15px}"
  "h1{color:#1DB954;font-size:22px;margin:0;letter-spacing:-.3px}h2{font-size:17px;margin:0 0 4px}h3{font-size:14px;color:#9a9a9a;text-transform:uppercase;letter-spacing:.6px;margin:22px 0 0}"
  "a{color:#1DB954}label{display:block;margin-top:14px;font-size:14px;color:#b5b5b5}"
  "input,select,textarea{width:100%;padding:10px 12px;margin-top:6px;border-radius:10px;border:1px solid #3a3a3a;background:#1d1d1f;color:#fff;font-size:15px}"
  "input:focus,select:focus,textarea:focus{outline:none;border-color:#1DB954}"
  "button,.btn{display:inline-block;margin-top:18px;width:100%;padding:12px 24px;border:0;border-radius:24px;background:#1DB954;color:#000;font-size:15px;font-weight:600;text-align:center;text-decoration:none;cursor:pointer}"
  "button:hover,.btn:hover{filter:brightness(1.08)}button.gray{background:#2c2c2e;color:#eee}button.sm{width:auto;margin:0;padding:7px 14px;font-size:13px}"
  ".sec{background:#18181a;border:1px solid #232326;border-radius:14px;padding:20px;margin-top:14px}"
  ".desc,small{color:#8e8e93;font-size:13.5px}.desc{margin:6px 0 0}.ok{color:#1DB954}.err{color:#ff6b6b}"
  "code{background:#26262a;padding:2px 6px;border-radius:5px;word-break:break-all;font-size:12.5px}.big{font-size:32px;font-weight:700;margin:6px 0 0}"
  ".ck{display:flex;gap:10px;align-items:center;color:#e8e8e8;margin-top:16px}.ck input{width:18px;height:18px;margin:0;accent-color:#1DB954;flex:none}"
  ".days{display:flex;gap:4px 16px;flex-wrap:wrap}.days .ck{margin-top:8px}"
  ".row{display:flex;gap:8px;align-items:center;justify-content:space-between;padding:10px 0;border-bottom:1px solid #2a2a2a}"
  ".ev{display:flex;gap:14px;padding:7px 0;border-bottom:1px solid #232326;font-size:14px}.ev span{color:#8e8e93;min-width:118px;flex:none;font-variant-numeric:tabular-nums}"
  ".top{position:sticky;top:0;background:#0f0f10;padding:6px 0 4px;z-index:9}.hd{display:flex;align-items:center;justify-content:space-between}"
  ".lang{display:flex;gap:4px}.lang a{padding:4px 10px;border-radius:12px;background:#222;color:#aaa;text-decoration:none;font-size:13px}.lang a.on{background:#1DB954;color:#000;font-weight:600}"
  ".lang[big]{margin-top:12px}.lang[big] a{padding:9px 18px;font-size:14px}"
  ".st{display:flex;flex-wrap:wrap;gap:2px 14px;font-size:13px;color:#9a9a9a;margin-top:4px}.dot{display:inline-block;width:8px;height:8px;border-radius:4px;margin-right:6px}"
  ".tabs{display:flex;flex-wrap:wrap;gap:6px;padding:10px 0 4px}.grp{display:none}"
  ".tabs a{padding:7px 13px;border-radius:16px;background:#1d1d1f;color:#cfcfcf;text-decoration:none;font-size:14px}.tabs a:hover{background:#2a2a2d}"
  ".tabs a.on{background:#1DB954;color:#000;font-weight:600}"
  "summary{cursor:pointer;color:#b5b5b5;font-size:15px}details[open] summary{color:#eee;margin-bottom:6px}form>small{display:block}.full{margin:12px 0 0}"
  // komputer: menu w kolumnie po lewej (z grupami), treść w jednej czytelnej kolumnie, pola "etykieta | wartość"
  "@media(min-width:900px){body{max-width:1120px;padding:36px 44px;font-size:15.5px}"
  ".wrap{display:grid;grid-template-columns:230px minmax(0,780px);gap:44px;align-items:start}"
  ".top{top:28px;padding:0}.st{flex-direction:column;gap:5px;margin-top:14px}"
  ".tabs{flex-direction:column;flex-wrap:nowrap;gap:2px;margin-top:18px}.tabs a{padding:9px 14px;border-radius:10px;font-size:15px;background:none}"
  ".tabs a:hover{background:#1d1d1f}.tabs a.on{background:#1DB954}"
  ".grp{display:block;font-size:12px;color:#6e6e73;text-transform:uppercase;letter-spacing:.8px;margin:18px 14px 6px}.grp:first-child{margin-top:4px}"
  ".sec{padding:24px 28px;margin-top:18px}main>.sec:first-child,main>.full+.sec{margin-top:0}"
  ".fr{display:grid;grid-template-columns:1fr 280px;gap:24px;align-items:center;padding:6px 0;margin-top:8px}.fr label{margin:0}.fr input,.fr select{margin:0}"
  "button,.btn{width:auto;min-width:180px}button.sm{min-width:0}.full{margin:0 0 18px}}</style>";

// ---------------------------------------------------------------- Wi-Fi: portal konfiguracji (tryb AP)

static void load_wifi() {
  Preferences p;
  p.begin("cv", true);   // ta sama przestrzeń co w poprzedniej wersji – płytka pamięta sieć
  cfg_ssid = p.getString("ssid", "");
  cfg_pass = p.getString("pass", "");
  net_ssid[0] = cfg_ssid;
  net_pass[0] = cfg_pass;
  for (int i = 1; i < NET_MAX; i++) {
    net_ssid[i] = p.getString(("ssid" + String(i)).c_str(), "");
    net_pass[i] = p.getString(("pass" + String(i)).c_str(), "");
  }
  p.end();
}
static void save_net(int i, const String &ssid, const String &pass) {
  Preferences p;
  p.begin("cv", false);
  p.putString(i ? ("ssid" + String(i)).c_str() : "ssid", ssid);
  p.putString(i ? ("pass" + String(i)).c_str() : "pass", pass);
  p.end();
  load_wifi();
}
static int net_count() { int n = 0; for (int i = 0; i < NET_MAX; i++) if (net_ssid[i].length()) n++; return n; }

// diagnostyka Wi-Fi (zakładka Wi-Fi)
static volatile bool wifi_sleeping = false;   // Wi-Fi wyłączone dla oszczędności baterii
static volatile bool wifi_fast_save = false;  // zapisz punkt dostępu i kanał do szybkiego łączenia
static uint32_t wifi_wake_t = 0;
static volatile uint32_t wifi_drops = 0;
static volatile uint8_t wifi_last_reason = 0;
static uint32_t wifi_roams = 0;
static void wifi_event(WiFiEvent_t ev, WiFiEventInfo_t info) {
  if (ev == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    wifi_drops = wifi_drops + 1;
    wifi_last_reason = info.wifi_sta_disconnected.reason;
    if (!wifi_sleeping) ev_log(T("Wi-Fi: rozłączono (powód %d, %d dBm)", "Wi-Fi: disconnected (reason %d, %d dBm)"),
                               info.wifi_sta_disconnected.reason, info.wifi_sta_disconnected.rssi);
  }
  if (ev == ARDUINO_EVENT_WIFI_STA_CONNECTED) WiFi.setTxPower(WIFI_POWER_19_5dBm);   // pełna moc nadawania po każdym połączeniu
  if (ev == ARDUINO_EVENT_WIFI_STA_GOT_IP) wifi_fast_save = true;   // zapis w pętli (nie w wątku zdarzeń)
  if (ev == ARDUINO_EVENT_WIFI_STA_GOT_IP)
    ev_log(T("Wi-Fi: połączono z %s, %d dBm, kanał %d", "Wi-Fi: connected to %s, %d dBm, channel %d"), WiFi.SSID().c_str(), WiFi.RSSI(), WiFi.channel());
}
static void wifi_radio_setup() {
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);          // domyślnie: pierwszy znaleziony punkt, nie najsilniejszy
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  esp_wifi_set_protocol(WIFI_IF_STA, ucfg.wifi_noax ? (WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N)
                                                     : (WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N | WIFI_PROTOCOL_11AX));
  WiFi.setTxPower(WIFI_POWER_19_5dBm);
}
static float wifi_tx_dbm() { int8_t p = 0; return esp_wifi_get_max_tx_power(&p) == ESP_OK ? p / 4.0f : -1; }

// przy słabym sygnale: przejdź do silniejszego punktu dostępu tej samej sieci (router / wzmacniacz / mesh)
static void wifi_roam_check() {
  static uint32_t last = 0;
  if (WiFi.status() != WL_CONNECTED || millis() - last < 180000 || WiFi.RSSI() > -70) return;
  last = millis();
  int cur = WiFi.RSSI();
  uint8_t cur_bssid[6];
  memcpy(cur_bssid, WiFi.BSSID(), 6);
  int n = WiFi.scanNetworks(false, false, false, 120);
  int best = -1, best_rssi = cur + 8;   // tylko wyraźnie lepszy punkt
  for (int k = 0; k < n; k++)
    if (WiFi.SSID(k) == cfg_ssid && memcmp(WiFi.BSSID(k), cur_bssid, 6) && WiFi.RSSI(k) > best_rssi) { best = k; best_rssi = WiFi.RSSI(k); }
  if (best >= 0) {
    uint8_t bssid[6];
    memcpy(bssid, WiFi.BSSID(best), 6);
    int ch = WiFi.channel(best);
    Serial.printf("[wifi] przejście: %d dBm -> %d dBm (kanał %d)\n", cur, best_rssi, ch);
    wifi_roams++;
    ev_log(T("Wi-Fi: przejście na silniejszy punkt (%d → %d dBm)", "Wi-Fi: switched to a stronger AP (%d → %d dBm)"), cur, best_rssi);
    WiFi.scanDelete();
    WiFi.begin(cfg_ssid.c_str(), cfg_pass.c_str(), ch, bssid);
    return;
  }
  WiFi.scanDelete();
}

// szybki start: ostatni działający punkt dostępu (BSSID) i kanał – łączenie bez skanowania pasma
static bool connect_fast() {
  Preferences p;
  p.begin("cv", true);
  String ss = p.getString("f_ssid", "");
  uint8_t bssid[6];
  bool ok = p.getBytes("f_bssid", bssid, 6) == 6;
  int ch = p.getUChar("f_ch", 0);
  p.end();
  if (!ok || !ch || !ss.length()) return false;
  for (int i = 0; i < NET_MAX; i++) {
    if (net_ssid[i] != ss) continue;
    cfg_ssid = net_ssid[i];
    cfg_pass = net_pass[i];
    WiFi.begin(cfg_ssid.c_str(), cfg_pass.c_str(), ch, bssid);
    return true;
  }
  return false;
}
static void wifi_fast_store() {
  uint8_t *b = WiFi.BSSID();
  if (!b) return;
  Preferences p;
  p.begin("cv", true);
  uint8_t old[6] = {0};
  p.getBytes("f_bssid", old, 6);
  bool same = !memcmp(old, b, 6) && p.getUChar("f_ch", 0) == WiFi.channel() && p.getString("f_ssid", "") == WiFi.SSID();
  p.end();
  if (same) return;   // nie zużywaj pamięci flash zapisem tego samego
  p.begin("cv", false);
  p.putString("f_ssid", WiFi.SSID());
  p.putBytes("f_bssid", b, 6);
  p.putUChar("f_ch", WiFi.channel());
  p.end();
}

// połącz z najsilniejszą znaną siecią (przy jednej sieci – bez skanowania)
static void connect_best() {
  int best = -1;
  if (net_count() > 1) {
    int n = WiFi.scanNetworks();
    int best_rssi = -1000;
    for (int k = 0; k < n; k++)
      for (int i = 0; i < NET_MAX; i++)
        if (net_ssid[i].length() && WiFi.SSID(k) == net_ssid[i] && WiFi.RSSI(k) > best_rssi) { best = i; best_rssi = WiFi.RSSI(k); }
    WiFi.scanDelete();
  }
  if (best < 0) for (int i = 0; i < NET_MAX && best < 0; i++) if (net_ssid[i].length()) best = i;
  if (best < 0) return;
  cfg_ssid = net_ssid[best];
  cfg_pass = net_pass[best];
  WiFi.begin(cfg_ssid.c_str(), cfg_pass.c_str());
}

[[noreturn]] static void run_portal() {
  WiFi.mode(WIFI_AP_STA);
  int n = WiFi.scanNetworks();
  String opts;
  for (int i = 0; i < n && i < 20; i++) {
    String s = WiFi.SSID(i);
    if (!s.length() || opts.indexOf(">" + esc(s) + "<") >= 0) continue;
    opts += "<option>" + esc(s) + "</option>";
  }
  WiFi.softAP(AP_NAME);
  IPAddress ip = WiFi.softAPIP();
  DNSServer dns;
  dns.start(53, "*", ip);
  WebServer portal(80);

  String page;
  auto build = [&]() {   // strona i ekran w bieżącym języku (przełącznik na górze strony)
    page = String("<!doctype html><html lang=") + T("pl", "en") + "><head><title>Spotify Pilot</title>" + CSS +
      "</head><body><div class=hd><h1>Spotify Pilot – Wi-Fi</h1><div class=lang>"
      "<a href='/l?l=en'" + (g_lang ? " class=on" : "") + ">English</a><a href='/l?l=pl'" + (g_lang ? "" : " class=on") + ">Polski</a></div></div>"
      "<form method=post action=/save><label>" + T("Sieć Wi-Fi (2,4 GHz)", "Wi-Fi network (2.4 GHz)") +
      "</label><select onchange=\"document.getElementById('s').value=this.value\"><option value=''>" + T("— wybierz —", "— choose —") + "</option>" +
      opts + "</select><label>" + T("…lub wpisz nazwę", "…or type the name") + "</label><input id=s name=ssid value=\"" + esc(cfg_ssid) + "\"><label>" +
      T("Hasło Wi-Fi", "Wi-Fi password") + "</label><input name=pass type=password><button>" + T("Zapisz i uruchom ponownie", "Save and restart") +
      "</button></form><p><small>" +
      T("Logowanie do Spotify zrobisz potem na stronie płytki w swojej sieci – adres pokaże się na ekranie.",
        "You will log in to Spotify later on the board's page in your network – the address will appear on screen.") + "</small></p></body></html>";
    String body = T("1. Połącz telefon z siecią Wi-Fi:\n      " AP_NAME "\n\n2. Strona konfiguracji otworzy się sama.\n    Jeśli nie – wejdź na:\n      http://",
                    "1. Connect your phone to the Wi-Fi network:\n      " AP_NAME "\n\n2. The setup page opens by itself.\n    If not, go to:\n      http://") +
                  ip.toString() + T("\n\n3. Wybierz swoją sieć, wpisz hasło i zapisz.\n\nJęzyk zmienisz u góry strony.",
                                    "\n\n3. Pick your network, enter the password and save.\n\nLanguage: switch it at the top of the page.");
    music_message(T("Konfiguracja Wi-Fi", "Wi-Fi setup"), body.c_str());
  };
  build();

  portal.on("/", [&]() { portal.send(200, "text/html; charset=utf-8", page); });
  portal.on("/l", [&]() {   // wybór języka już przy pierwszej konfiguracji
    uint8_t l = portal.arg("l") == "pl" ? 0 : 1;
    Preferences p;
    p.begin("ui", false);
    p.putUChar("lang", l);
    p.end();
    g_lang = l;
    build();
    portal.sendHeader("Location", "/", true);
    portal.send(303, "text/plain", "");
  });
  portal.on("/save", HTTP_POST, [&]() {
    Preferences p;
    p.begin("cv", false);
    p.putString("ssid", portal.arg("ssid"));
    p.putString("pass", portal.arg("pass"));
    p.end();
    portal.send(200, "text/html; charset=utf-8", String(CSS) + T("<h1>Zapisano ✓</h1>Płytka uruchamia się ponownie.", "<h1>Saved ✓</h1>The board is restarting."));
    delay(1500);
    ESP.restart();
  });
  portal.onNotFound([&]() {
    portal.sendHeader("Location", String("http://") + ip.toString() + "/", true);
    portal.send(302, "text/plain", "");
  });
  portal.begin();
  for (;;) {
    dns.processNextRequest();
    portal.handleClient();
    delay(2);
  }
}

// ---------------------------------------------------------------- strona ustawień (w Twojej sieci)

// zakładki strony ustawień: [adres, nazwa PL, nazwa EN]; adres "" = nagłówek grupy (widoczny na komputerze)
static const char *const TABS[][3] = {
    {"", "Muzyka", "Music"},    {"spotify", "Spotify", "Spotify"},      {"budzik", "Budzik", "Alarm"},
    {"", "Pilot", "Remote"},    {"ekran", "Ekran", "Display"},          {"czuwanie", "Czuwanie", "Standby"},
    {"zegar", "Zegar i pogoda", "Clock & weather"},                     {"sterowanie", "Sterowanie", "Controls"},
    {"", "System", "System"},   {"wifi", "Wi-Fi", "Wi-Fi"},             {"bateria", "Bateria", "Battery"},
    {"dziennik", "Dziennik", "Log"},                                    {"system", "Aktualizacja", "Update"}};

// strona ustawień wysyłana kawałkami – długa strona nie zajmuje naraz dużo RAM
static void send_settings(const String &msg = "", String tab = "") {
  if (!tab.length()) tab = web.arg("t");
  bool known = false;
  for (auto &t : TABS) known |= t[0][0] && tab == t[0];
  if (!known) tab = "spotify";
  web.setContentLength(CONTENT_LENGTH_UNKNOWN);
  web.send(200, "text/html; charset=utf-8", "");
  String id = spotify_client_id();
  String h = String("<!doctype html><html lang=") + T("pl", "en") + "><head><title>Spotify Pilot</title>" + CSS + "</head><body>";
  // pusty kawałek = koniec odpowiedzi (chunked) – wysyłaj tylko, gdy jest co wysłać
  auto out = [&h]() { if (h.length()) { web.sendContent(h); h = ""; } };

  // nagłówek: stan pilota, język, zakładki (na telefonie u góry, na komputerze w kolumnie po lewej)
  bool logged = spotify_has_creds() && !spotify_needs_auth();
  bool online = logged && spotify_online();
  int pc = Axp2101_BatteryPercent();
  h += "<div class=wrap><div class=top><div class=hd><h1>Spotify Pilot</h1><div class=lang>"
       "<a href='/lang?l=pl&t=" + tab + "'" + (g_lang ? "" : " class=on") + ">PL</a>"
       "<a href='/lang?l=en&t=" + tab + "'" + (g_lang ? " class=on" : "") + ">EN</a></div></div>"
       "<div class=st><span><span class=dot style='background:" + String(online ? "#1DB954" : logged ? "#F5C542" : "#f66") + "'></span>" +
       (online ? T("Połączono", "Connected") : logged ? T("Łączenie…", "Connecting…") : T("Nie zalogowano", "Not logged in")) +
       "</span><span>Wi-Fi: " + esc(WiFi.SSID()) + " (" + String(WiFi.RSSI()) + " dBm)</span>" +
       (pc >= 0 ? String("<span>") + T("Bateria: ", "Battery: ") + pc + "%" + (Axp2101_IsCharging() ? " ⚡" : "") + "</span>" : String("")) +
       "<span>v" FW_VERSION "</span></div><nav class=tabs>";
  for (auto &t : TABS)
    h += t[0][0] ? String("<a href='/?t=") + t[0] + "'" + (tab == t[0] ? " class=on" : "") + ">" + (g_lang ? t[2] : t[1]) + "</a>"
                 : String("<div class=grp>") + (g_lang ? t[2] : t[1]) + "</div>";
  h += "</nav></div><main>";
  if (msg.length()) h += "<p class=full>" + msg + "</p>";
  if (crash_msg.length() && tab != "system")
    h += String("<p class='err full'><small>") + T("Ostatni restart: błąd – szczegóły w zakładce Aktualizacja.", "Last restart: error – details in the Update tab.") + "</small></p>";
  out();

  auto num = [](const char *name, const char *lab, int v, int mn, int mx) {
    return String("<div class=fr><label>") + lab + "</label><input type=number name=" + name + " min=" + mn + " max=" + mx + " value=" + v + "></div>";
  };
  auto chk = [](const char *name, const char *lab, bool v) {
    return String("<label class=ck><input type=checkbox name=") + name + (v ? " checked" : "") + ">" + lab + "</label>";
  };
  auto sel = [](const char *name, const char *lab, int v, const char *const *opts, int n) {
    String o = String("<div class=fr><label>") + lab + "</label><select name=" + name + ">";
    for (int i = 0; i < n; i++) o += String("<option value=") + i + (v == i ? " selected>" : ">") + opts[i] + "</option>";
    return o + "</select></div>";
  };
  auto save_btn = []() { return String("<button>") + T("Zapisz", "Save") + "</button>"; };
  const char *GRAY = " class=gray";

  // ================= Spotify (połączenie)
  if (tab == "spotify") {
    h += String("<div class=sec><h2>") + T("Stan", "Status") + "</h2>" +
         (logged ? String("<p class=ok>") + T("✓ Zalogowano do Spotify – pilot działa.", "✓ Logged in to Spotify – the remote is working.") + "</p>"
                 : String("<p class=err>") + T("Pilot nie jest zalogowany do Spotify.", "The remote is not logged in to Spotify.") + "</p>");
    if (spotify_has_creds() && spotify_missing_scopes())
      h += String("<p class=err>") + T("Nowe funkcje (polubienia, ostatnio słuchane) wymagają ponownego zalogowania – użyj przycisku „Zaloguj w Spotify”.",
                                       "New features (likes, recently played) need a new login – use the “Log in to Spotify” button.") + "</p>";
    h += "</div>";
    h += String("<div class=sec><h2>") + T("1. Aplikacja Spotify", "1. Spotify app") + "</h2><small>" +
         T("Na ", "On ") + "<a href='https://developer.spotify.com/dashboard' target=_blank>developer.spotify.com/dashboard</a> " +
         T("utwórz aplikację (Web API) z Redirect URI ", "create an app (Web API) with Redirect URI ") + "<code>" REDIRECT_URI "</code> " +
         T("i wklej tu jej dane.", "and paste its details here.") + "</small>"
         "<form method=post action=/app><label>Client ID</label><input name=id value=\"" + esc(id) + "\">"
         "<label>Client secret</label><input name=secret type=password placeholder=\"" +
         (spotify_has_secret() ? T("zapisany – zostaw puste, by nie zmieniać", "saved – leave empty to keep it") : "") + "\">" + save_btn() + "</form></div>";
    if (id.length() && spotify_has_secret()) {
      String auth = auth_url();
      h += String("<div class=sec><h2>") + T("2. Zaloguj się", "2. Log in") + "</h2><a class=btn href=\"" + esc(auth) + "\"" +
           (relay_url.length() ? "" : " target=_blank") + ">" + T("Zaloguj w Spotify", "Log in to Spotify") + "</a>";
      if (relay_url.length()) {
        h += String("<p><small>") + T("Po zalogowaniu wrócisz tu automatycznie. Możesz też zeskanować kod QR z ekranu pilota.",
                                      "After logging in you will come back here automatically. You can also scan the QR code on the remote.") + "</small></p></div>";
      } else {
        h += String("<ol class=desc style='padding-left:20px'>") +
             T("<li>Kliknij przycisk – Spotify otworzy się w <b>nowej karcie</b> (zaloguj się, jeśli poprosi).</li>"
               "<li>Kliknij <b>„Zgadzam się”</b> / „Agree”.</li>"
               "<li>Pojawi się strona z błędem <code>127.0.0.1</code> – to normalne.</li>"
               "<li>Skopiuj <b>cały adres</b> z paska tej karty, wróć tutaj i wklej go poniżej.</li>",
               "<li>Click the button – Spotify opens in a <b>new tab</b> (log in if asked).</li>"
               "<li>Click <b>“Agree”</b>.</li>"
               "<li>An error page for <code>127.0.0.1</code> appears – that's expected.</li>"
               "<li>Copy the <b>whole address</b> from that tab's address bar, come back here and paste it below.</li>") +
             "</ol><form method=post action=/code><label>" + T("Adres z paska przeglądarki", "Address from the address bar") + "</label>"
             "<textarea name=url rows=3 placeholder='http://127.0.0.1:8888/callback?code=…'></textarea><button>" +
             T("Połącz pilota", "Connect the remote") + "</button></form></div>";
      }
    }
    h += String("<details class=sec><summary>") + T("Zaawansowane: logowanie kodem QR", "Advanced: QR code login") + "</summary><small>" +
         T("Opcjonalne – zwykłe logowanie powyżej w zupełności wystarcza. Adres strony pośredniej (HTTPS), np. ",
           "Optional – the normal login above is enough. Address of a relay page (HTTPS), e.g. ") +
         "<code>https://twoj-login.github.io/spotify-pilot/</code>. " +
         T("Dodaj go <b>dokładnie tak samo</b> w Redirect URIs aplikacji Spotify. Puste = logowanie przez wklejanie adresu.",
           "Add it <b>exactly the same</b> to the Redirect URIs of your Spotify app. Empty = login by pasting the address.") +
         "</small><form method=post action=/relay><label>" + T("Strona pośrednia", "Relay page") + "</label><input name=relay value=\"" +
         esc(relay_url) + "\" placeholder='https://…'><button" + GRAY + ">" + T("Zapisz", "Save") + "</button></form></details>";
  }

  // ================= budzik
  if (tab == "budzik") {
    char tm[8];
    snprintf(tm, sizeof(tm), "%02d:%02d", ucfg.al_h, ucfg.al_m);
    h += String("<div class=sec><h2>") + T("Budzik", "Alarm") + "</h2><form method=post action=/alarm>" + chk("al_on", T("Włączony", "Enabled"), ucfg.al_on) +
         "<label>" + T("Godzina", "Time") + "</label><input type=time name=al_t value=" + tm + "><label>" + T("Dni", "Days") + "</label><div class=days>";
    const char *D_PL[] = {"pn", "wt", "śr", "cz", "pt", "sb", "nd"}, *D_EN[] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
    for (int d = 0; d < 7; d++)
      h += String("<label class=ck><input type=checkbox name=d") + d + (ucfg.al_days >> d & 1 ? " checked" : "") + ">" + (g_lang ? D_EN : D_PL)[d] + "</label>";
    h += String("</div><label>") + T("Playlista", "Playlist") + "</label><select name=al_pl>";
    String liked_name = T("Polubione utwory", "Liked Songs");
    String pls = spotify_playlists_cache();
    bool found = false;
    if (!pls.length()) pls = "-\tliked\n";
    for (int a = 0, b; (b = pls.indexOf('\n', a)) > 0; a = b + 1) {
      String line = pls.substring(a, b);
      int t = line.indexOf('\t');
      String u = line.substring(t + 1), nm = u == "liked" ? liked_name : line.substring(0, t);
      bool selp = u == ucfg.al_uri;
      found |= selp;
      h += "<option value=\"" + esc(u + "\t" + nm) + "\"" + (selp ? " selected" : "") + ">" + esc(nm) + "</option>";
    }
    if (!found) h += "<option value=\"" + esc(ucfg.al_uri + "\t" + ucfg.al_name) + "\" selected>" + esc(ucfg.al_uri == "liked" ? liked_name : ucfg.al_name) + "</option>";
    h += String("</select><label>") + T("Głośnik", "Speaker") + "</label><select name=al_dv><option value=''>" +
         T("urządzenie, które ostatnio grało", "the device that played last") + "</option>";
    String dv = spotify_devices_cache();
    found = !ucfg.al_dev.length();
    for (int a = 0, b; (b = dv.indexOf('\n', a)) > 0; a = b + 1) {
      String line = dv.substring(a, b);
      int t = line.indexOf('\t');
      String nm = line.substring(0, t), u = line.substring(t + 1);
      bool sd = u == ucfg.al_dev;
      found |= sd;
      h += "<option value=\"" + esc(u + "\t" + nm) + "\"" + (sd ? " selected" : "") + ">" + esc(nm) + "</option>";
    }
    if (!found) h += "<option value=\"" + esc(ucfg.al_dev + "\t" + ucfg.al_dev_name) + "\" selected>" + esc(ucfg.al_dev_name) + "</option>";
    h += "</select>" + num("al_v0", T("Głośność na start (%)", "Starting volume (%)"), ucfg.al_v0, 0, 100) +
         num("al_v1", T("Głośność docelowa (%)", "Target volume (%)"), ucfg.al_v1, 0, 100) +
         num("al_ramp", T("Narastanie głośności (min)", "Volume ramp (min)"), ucfg.al_ramp, 0, 30) +
         "<button>" + T("Zapisz budzik", "Save alarm") + "</button></form></div>";
    h += String("<div class=sec><h2>") + T("Listy", "Lists") + "</h2><form method=post action=/lists><small>" +
         T("Listy playlist i głośników pochodzą z pilota. Brakuje czegoś? Włącz głośnik i kliknij:",
           "Playlists and speakers come from the remote. Something missing? Turn the speaker on and click:") +
         "</small><button" + GRAY + ">" + T("Odśwież listy", "Refresh lists") + "</button></form><p><small>" +
         T("Gdy budzik dzwoni, na ekranie są przyciski „Drzemka 9 min” i „Stop”. Pilot w głębokim śnie budzi się sam 2 min wcześniej.",
           "When the alarm rings, the screen shows “Snooze 9 min” and “Stop”. A remote in deep sleep wakes up 2 min early by itself.") +
         "</small></p></div>";
  }
  out();

  // ================= przyciski i gesty
  if (tab == "sterowanie") {
    const char *ACT_PL[] = {"nic", "play/pauza", "następny utwór", "poprzedni utwór", "polub utwór", "pierwszy skrót", "pokaż skróty", "otwórz menu", "włącz/zablokuj pokrętło"};
    const char *ACT_EN[] = {"nothing", "play/pause", "next track", "previous track", "like track", "first shortcut", "show shortcuts", "open menu", "lock/unlock volume dial"};
    const char *const *ACT = g_lang ? ACT_EN : ACT_PL;
    h += String("<div class=sec><h2>") + T("Przyciski", "Buttons") + "</h2><form method=post action=/input><small>" +
         T("Przyciski z lewej: BOOT, KEY, PWR. Długie naciśnięcie = przytrzymanie ok. 1 s.", "Buttons from the left: BOOT, KEY, PWR. Long press = hold about 1 s.") +
         "</small>" + sel("boot_act", T("BOOT – krótko", "BOOT – short"), ucfg.boot_act, ACT, 9) +
         sel("boot_long", T("BOOT – długo", "BOOT – long"), ucfg.boot_long, ACT, 9) +
         sel("key_act", T("KEY – krótko", "KEY – short"), ucfg.key_act, ACT, 9) +
         sel("key_long", T("KEY – długo", "KEY – long"), ucfg.key_long, ACT, 9) +
         sel("pwr_act", T("PWR – krótko (długie przytrzymanie wyłącza pilota)", "PWR – short (a long hold turns the remote off)"), ucfg.pwr_act, ACT, 9) +
         "<h3>" + T("Gesty", "Gestures") + "</h3>" +
         chk("tap", T("Podwójne stuknięcie w obudowę = play/pauza", "Double tap on the case = play/pause"), ucfg.tap) +
         chk("shake", T("Potrząśnięcie = następny utwór", "Shake = next track"), ucfg.shake) +
         chk("twist", T("Pokrętło: obrót pilota w dłoni = głośność", "Dial: turning the remote in your hand = volume"), ucfg.twist) +
         chk("twrev", T("Pokrętło: odwrotny kierunek", "Dial: reverse direction"), ucfg.twist_rev) +
         num("twstep", T("Pokrętło: krok głośności (%)", "Dial: volume step (%)"), ucfg.twist_step, 1, 20) + "<p class=desc>" +
         T("Tyle procent zmienia się głośność przy każdym obrocie o ok. 22° (mniej więcej 1/16 obrotu).",
           "The volume changes by this many percent for every ~22° of turning (about 1/16 of a turn).") + "</p>" + save_btn() + "</form>" +
         (imu_ok ? String("") : String("<p><small>") + T("Nie wykryto akcelerometru – stuknięcia i potrząśnięcia są niedostępne.",
                                                          "No accelerometer found – taps and shakes are unavailable.") + "</small></p>") +
         "<p><small>" + T("Na wygaszonym ekranie przyciski najpierw tylko go budzą. Przytrzymanie BOOT przy włączaniu (3 s) = konfiguracja Wi-Fi.",
                          "When the screen is off, buttons only wake it first. Holding BOOT while powering on (3 s) = Wi-Fi setup.") +
         "</small></p></div>";
    h += String("<div class=sec><h2>") + T("Na ekranie", "On screen") + "</h2><p><small>" +
         T("Gest w lewo/prawo – następny/poprzedni utwór (zaczęty na okładce – kolejny przypięty skrót). Gest w górę/dół – głośność. Dotknięcie okładki – skróty. "
           "Przytrzymanie playlisty w menu – przypięcie do skrótów. Przytrzymanie utworu – dodanie do kolejki. "
           "Pasek postępu – przewijanie. Menu → Ustawienia → „Kod QR do ustawień” – adres tej strony.",
           "Swipe left/right – next/previous track (started on the cover – next pinned shortcut). Swipe up/down – volume. Tap the cover – shortcuts. "
           "Hold a playlist in the menu – pin it to shortcuts. Hold a track – add it to the queue. "
           "Progress bar – seek. Menu → Settings → “Settings QR code” – address of this page.") + "</small></p></div>";
  }

  // ================= ekran: jasność, wygląd, obrót, język
  if (tab == "ekran") {
    const char *RN_PL[] = {"0° (normalnie)", "90°", "180°", "270°", "automatycznie (akcelerometr)"};
    const char *RN_EN[] = {"0° (normal)", "90°", "180°", "270°", "automatic (accelerometer)"};
    h += String("<div class=sec><h2>") + T("Wygląd", "Appearance") + "</h2><form method=post action=/ui><input type=hidden name=f value=disp>" +
         num("bright", T("Jasność (%)", "Brightness (%)"), ucfg.bright, 5, 100) +
         chk("artbg", T("Tło w kolorze okładki", "Background in the cover's colour"), ucfg.artbg) + save_btn() + "</form></div>";
    h += String("<div class=sec><h2>") + T("Obrót ekranu", "Screen rotation") + "</h2><form method=post action=/ui><input type=hidden name=f value=rot>" +
         sel("rot", T("Obrót", "Rotation"), ucfg.rot, g_lang ? RN_EN : RN_PL, 5) +
         chk("rot_rev", T("Automatyczny obrót: odwrotny kierunek", "Auto rotation: reverse direction"), ucfg.rot_rev) + save_btn() + "</form>";
    if (imu_ok) {
      h += String("<form method=post action=/calib><p class=desc>") +
           T("Kalibracja automatycznego obrotu: trzymaj pilota pionowo, prosto (napisy poziomo) i kliknij. ", "Auto rotation calibration: hold the remote upright (text level) and click. ") +
           (ucfg.calib < 999 ? T("Skalibrowano ✓", "Calibrated ✓") : T("Jeszcze nie skalibrowano.", "Not calibrated yet.")) +
           "</p><button" + GRAY + ">" + T("Kalibruj obrót", "Calibrate rotation") + "</button></form>";
    } else {
      h += String("<p class=desc>") + T("Nie wykryto akcelerometru – automatyczny obrót jest niedostępny.", "No accelerometer found – auto rotation is unavailable.") + "</p>";
    }
    h += String("</div><div class=sec><h2>") + T("Język", "Language") + "</h2><p class=desc>" +
         T("Język ekranu pilota i tej strony. Zmiana uruchamia pilota ponownie.", "Language of the remote and of this page. Changing it restarts the remote.") +
         "</p><div class=lang big><a href='/lang?l=pl&t=ekran'" + (g_lang ? "" : " class=on") + ">Polski</a>"
         "<a href='/lang?l=en&t=ekran'" + (g_lang ? " class=on" : "") + ">English</a></div></div>";
  }

  // ================= czuwanie: przyciemnianie, wygaszanie, sen, oszczędzanie
  if (tab == "czuwanie") {
    h += String("<div class=sec><h2>") + T("Czuwanie", "Standby") + "</h2><p class=desc>" +
         T("Bez dotyku ekran najpierw się przyciemnia, a gdy nic nie gra – wygasza (albo pokazuje zegar).",
           "Without touch the screen first dims, and when nothing plays it turns off (or shows the clock).") +
         "</p><form method=post action=/ui><input type=hidden name=f value=sleep>" +
         num("dim_s", T("Przyciemnij po (s)", "Dim after (s)"), ucfg.dim_s, 10, 3600) +
         num("dim_lvl", T("Jasność przyciemniona (%)", "Dimmed brightness (%)"), ucfg.dim_lvl, 1, 100) +
         num("off_s", T("Wygaś po (s, gdy nic nie gra)", "Turn off after (s, when idle)"), ucfg.off_s, 20, 7200) +
         chk("lift", T("Podniesienie budzi ekran", "Lifting wakes the screen"), ucfg.lift) + "<h3>" + T("Bateria", "Battery") + "</h3>" +
         num("deep_min", T("Głęboki sen po (min, 0 = nigdy)", "Deep sleep after (min, 0 = never)"), ucfg.deep_min, 0, 600) +
         chk("wsave", T("Wyłącz Wi-Fi, gdy ekran zgaszony", "Turn Wi-Fi off while the screen is off"), ucfg.wifi_save) + "<p class=desc>" +
         T("Obie opcje działają tylko na baterii. Przy wyłączonym Wi-Fi ta strona jest niedostępna, dopóki nie dotkniesz pilota. Pilot w głębokim śnie budzi dotknięcie ekranu.",
           "Both options work on battery only. While Wi-Fi is off this page is unavailable until you touch the remote. Touch the screen to wake it from deep sleep.") +
         "</p>" + save_btn() + "</form></div>";
  }

  // ================= zegar, pogoda, tryb nocny
  if (tab == "zegar") {
    h += String("<div class=sec><h2>") + T("Zegar", "Clock") + "</h2><p class=desc>" +
         T("Zegar pojawia się po czasie wygaszenia z zakładki Czuwanie (domyślnie 3 min bez dotyku).",
           "The clock appears after the turn-off time from the Standby tab (3 min without touch by default).") +
         "</p><form method=post action=/ui><input type=hidden name=f value=clock>" +
         chk("clock", T("Pokazuj zegar zamiast czarnego ekranu", "Show the clock instead of a black screen"), ucfg.clock) +
         chk("clkpl", T("Także gdy gra muzyka (z tytułem utworu pod zegarem)", "Also while music plays (with the track title below)"), ucfg.clock_play) +
         num("clock_lvl", T("Jasność zegara (%)", "Clock brightness (%)"), ucfg.clock_lvl, 1, 100) + save_btn() + "</form>"
         "<form method=post action=/clocknow><button class=gray>" + T("Pokaż zegar teraz", "Show the clock now") + "</button></form></div>";
    h += String("<div class=sec><h2>") + T("Pogoda", "Weather") + "</h2><form method=post action=/weather>" +
         chk("wx_en", T("Temperatura i pogoda pod zegarem", "Temperature and weather under the clock"), spotify_weather_enabled()) +
         "<div class=fr><label>" + T("Miasto", "City") + "</label><input name=wx_city value=\"" + esc(spotify_weather_city()) + "\" placeholder='" +
         T("np. Kraków", "e.g. London") + "'></div><p class=desc>" +
         (spotify_weather_city().length() ? String(spotify_weather_located() ? T("✓ Lokalizacja znaleziona. ", "✓ Location found. ")
                                                                            : T("Szukam lokalizacji… jeśli to trwa, sprawdź nazwę miasta. ", "Looking up the location… if it takes long, check the city name. "))
                                          : String("")) +
         T("Dane: Open-Meteo, odświeżane co 30 min.", "Data: Open-Meteo, refreshed every 30 min.") + "</p>" + save_btn() + "</form></div>";
    h += String("<div class=sec><h2>") + T("Tryb nocny", "Night mode") + "</h2><p class=desc>" +
         T("W nocy ekran jest ciemniejszy, a zegar czerwonawy.", "At night the screen is darker and the clock turns red.") + "</p><form method=post action=/night>" +
         chk("night", T("Włączony", "Enabled"), ucfg.night) +
         num("n_from", T("Od godziny", "From hour"), ucfg.night_from, 0, 23) + num("n_to", T("Do godziny", "To hour"), ucfg.night_to, 0, 23) +
         num("n_lvl", T("Maksymalna jasność (%)", "Maximum brightness (%)"), ucfg.night_lvl, 1, 100) + save_btn() + "</form></div>";
  }

  // ================= bateria
  if (tab == "bateria") {
    h += String("<div class=sec><h2>") + T("Bateria", "Battery") + "</h2>";
    if (pc < 0) {
      h += String("<p><small>") + T("Brak baterii – zasilanie z USB.", "No battery – powered by USB.") + "</small></p>";
    } else {
      float left = bat_hours_left();
      h += "<p class=big>" + String(pc) + "%</p><p>" + String(Axp2101_BattVoltage() / 1000.0f, 2) + " V · " +
           (Axp2101_IsCharging() ? T("ładowanie", "charging") : Axp2101_UsbPowered() ? T("zasilanie z USB", "USB power") : T("na baterii", "on battery")) + "</p>";
      if (left > 0) h += String("<p>") + T("Szacowany czas pracy: ", "Estimated runtime: ") + "<b>" +
                         (left >= 1 ? String(left, 1) + " h" : String((int)(left * 60)) + " min") + "</b></p>";
      else h += String("<p><small>") + T("Szacowany czas pracy pojawi się po ok. 30 min pracy na baterii.",
                                         "The runtime estimate appears after about 30 min on battery.") + "</small></p>";
    }
    h += "</div>";
    if (pc >= 0 && bh_magic == 0xBA77E21) {   // wykres 24 h (SVG)
      h += String("<div class=sec><h2>") + T("Ostatnie 24 h", "Last 24 h") + "</h2>"
           "<svg viewBox='0 0 288 100' preserveAspectRatio=none style='width:100%;height:160px;background:#111;border-radius:10px'>"
           "<line x1=0 y1=50 x2=288 y2=50 stroke=#333 stroke-dasharray=3 /><path fill=none stroke=#1DB954 stroke-width=2 vector-effect=non-scaling-stroke d='";
      bool pen = false;
      for (int k = BH_N - 1; k >= 0; k--) {
        int v = bh_val[(bh_slot - k) % BH_N];
        if (v == 255) { pen = false; continue; }
        h += String(pen ? "L" : "M") + (BH_N - 1 - k) + " " + (100 - (v & 0x7F));
        pen = true;
      }
      h += String("'/></svg><p><small>") + T("Lewa krawędź = 24 h temu, przerywana linia = 50%.", "Left edge = 24 h ago, dashed line = 50%.") + "</small></p></div>";
    }
  }

  // ================= Wi-Fi
  if (tab == "wifi") {
    h += String("<div class=sec><h2>") + T("Sieci Wi-Fi", "Wi-Fi networks") + "</h2><small>" +
         T("Pilot łączy się z najsilniejszą zapisaną siecią. Teraz: ", "The remote joins the strongest saved network. Now: ") + esc(WiFi.SSID()) + "</small>";
    for (int i = 0; i < NET_MAX; i++) {
      if (!net_ssid[i].length()) continue;
      h += "<form method=post action=/wifidel class=row><input type=hidden name=i value=" + String(i) + "><span>" + esc(net_ssid[i]) +
           (i == 0 ? String(" <small>(") + T("główna", "main") + ")</small>" : String("")) + "</span>" +
           (i ? String("<button class='gray sm'>") + T("Usuń", "Remove") + "</button>" : String("")) + "</form>";
    }
    h += String("<form method=post action=/wifi onsubmit=\"return confirm('") +
         T("Płytka uruchomi konfigurację Wi-Fi (sieć " AP_NAME "). Dalej?", "The board will start Wi-Fi setup (network " AP_NAME "). Continue?") +
         "')\"><button" + GRAY + ">" + T("Zmień sieć główną (konfiguracja)", "Change main network (setup)") + "</button></form>"
         "<p><small>" + T("Adres IP pilota: ", "Remote IP address: ") + WiFi.localIP().toString() + " · http://" HOSTNAME ".local</small></p></div>";
    {
      int rs = WiFi.RSSI();
      const char *q = rs > -55 ? T("bardzo dobry", "excellent") : rs > -65 ? T("dobry", "good") : rs > -75 ? T("słaby", "weak") : T("bardzo słaby", "very weak");
      uint8_t *bs = WiFi.BSSID();
      char bss[20] = "-";
      if (bs) snprintf(bss, sizeof(bss), "%02X:%02X:%02X:%02X:%02X:%02X", bs[0], bs[1], bs[2], bs[3], bs[4], bs[5]);
      uint8_t proto = 0;
      esp_wifi_get_protocol(WIFI_IF_STA, &proto);
      h += String("<div class=sec><h2>") + T("Jakość połączenia", "Connection quality") + "</h2><p class=big>" + rs + " dBm</p><p>" + q + "</p><p><small>" +
           T("Kanał: ", "Channel: ") + WiFi.channel() + " · " + T("punkt dostępu: ", "access point: ") + bss + "<br>" +
           T("Moc nadawania: ", "TX power: ") + String(wifi_tx_dbm(), 1) + " dBm · " + (proto & WIFI_PROTOCOL_11AX ? "Wi-Fi 6" : "Wi-Fi 4 (802.11n)") + "<br>" +
           T("Zerwania od startu: ", "Drops since start: ") + wifi_drops + (wifi_drops ? String(T(" (ostatni powód: ", " (last reason: ")) + wifi_last_reason + ")" : String("")) +
           " · " + T("przejścia na lepszy punkt: ", "switches to a better AP: ") + wifi_roams + "</small></p><p><small>" +
           T("Poniżej −75 dBm połączenie bywa zawodne. Pilot sam przechodzi na silniejszy punkt tej samej sieci (wzmacniacz, mesh).",
             "Below −75 dBm the connection may be unreliable. The remote switches to a stronger access point of the same network (extender, mesh) by itself.") +
           "</small></p><form method=post action=/wifiopt>" +
           chk("noax", T("Tryb zgodności (bez Wi-Fi 6) – spróbuj, jeśli połączenie się zrywa", "Compatibility mode (no Wi-Fi 6) – try it if the connection drops"), ucfg.wifi_noax) +
           "<button" + GRAY + ">" + T("Zapisz i połącz ponownie", "Save and reconnect") + "</button></form></div>";
    }
    if (net_count() < NET_MAX)
      h += String("<div class=sec><h2>") + T("Dodaj sieć", "Add network") + "</h2><form method=post action=/wifiadd><label>" + T("Nazwa sieci", "Network name") +
           "</label><input name=ssid><label>" + T("Hasło", "Password") + "</label><input name=pass type=password><button>" +
           T("Dodaj sieć", "Add network") + "</button></form></div>";
  }

  // ================= dziennik zdarzeń
  if (tab == "dziennik") {
    String lg = ev_html();
    h += String("<div class=sec><h2>") + T("Dziennik zdarzeń", "Event log") + "</h2><p><small>" +
         T("Ostatnie 48 zdarzeń, od najnowszego. Dziennik przetrwa restart, ale nie odłączenie zasilania.",
           "Last 48 events, newest first. The log survives a restart, but not a power loss.") + "</small></p>" +
         (lg.length() ? lg : String("<p><small>") + T("Brak wpisów.", "No entries.") + "</small></p>") +
         "<form method=get action=/><input type=hidden name=t value=dziennik><button class=gray>" + T("Odśwież", "Refresh") + "</button></form></div>";
  }

  // ================= aktualizacja i system
  if (tab == "system") {
    h += String("<div class=sec><h2>") + T("Aktualizacja", "Update") + "</h2><p>" + T("Zainstalowana wersja: ", "Installed version: ") + "<b>" FW_VERSION "</b></p><small>" +
         T("Wgraj nowy plik <code>SpotifyPilot.bin</code> przez Wi-Fi – bez kabla.", "Upload a new <code>SpotifyPilot.bin</code> file over Wi-Fi – no cable needed.") +
         "</small><form method=post action=/update enctype=multipart/form-data onsubmit=\"this.querySelector('button').textContent='" +
         T("Wgrywam… nie zamykaj strony", "Uploading… keep this page open") + "'\"><input type=file name=fw accept=.bin><button>" +
         T("Wgraj aktualizację", "Upload update") + "</button></form></div>";
    uint32_t up = millis() / 60000;
    h += String("<div class=sec><h2>") + T("Stan płytki", "Board status") + "</h2><p><small>" + T("Działa od: ", "Uptime: ") + String(up / 1440) + " d " +
         String(up / 60 % 24) + " h " + String(up % 60) + " min · " + T("wolna pamięć: ", "free memory: ") + String(ESP.getFreeHeap() / 1024) + " KB (min. " +
         String(ESP.getMinFreeHeap() / 1024) + " KB)";
    {
      uint32_t ra, rm;
      bsp_render_stats(ra, rm);
      h += String(" · ") + T("klatka ekranu: ", "screen frame: ") + String(ra / 1000.0f, 1) + " ms (max " + (rm / 1000) + " ms)</small></p>";
    }
    h += String("<h3>") + T("Pamięć okładek", "Cover cache") + "</h3><p class=desc>" +
         (art_cache_ok() ? String(art_cache_count()) + " / " + art_cache_capacity() + T(" okładek – znane okładki ładują się od razu, bez internetu.",
                                                                                         " covers – known covers load instantly, without internet.")
                         : String(T("Niedostępna – wymaga jednorazowego wgrania przez kabel (flash_firmware.bat).",
                                    "Unavailable – needs a one-time flash over USB (flash_firmware.bat)."))) + "</p>";
    if (art_cache_ok() && art_cache_count())
      h += String("<form method=post action=/cacheclr><button class=gray>") + T("Wyczyść pamięć okładek", "Clear cover cache") + "</button></form>";
    if (crash_msg.length()) h += String("<p class=err>") + T("Ostatni restart: ", "Last restart: ") + esc(crash_msg) + "</p>";
    if (crash_dump.length()) { String d = esc(crash_dump); d.replace("\n", "<br>"); h += String("<h2>") + T("Raport awarii", "Crash report") + "</h2><code>" + d + "</code>"; }
    h += String("<form method=post action=/reboot onsubmit=\"return confirm('") + T("Uruchomić pilota ponownie?", "Restart the remote?") + "')\"><button" + GRAY +
         ">" + T("Uruchom ponownie", "Restart") + "</button></form></div>";
  }
  h += "</main></div></body></html>";
  out();
  web.sendContent("");
}

static void setup_web() {
  web.on("/", []() { send_settings(); });
  web.on("/app", HTTP_POST, []() {
    spotify_save_app(web.arg("id").c_str(), web.arg("secret").c_str());
    web.sendHeader("Location", "/?t=spotify", true);
    web.send(303, "text/plain", "");
  });
  web.on("/code", HTTP_POST, []() {
    String u = web.arg("url");
    u.trim();
    int i = u.indexOf("code=");
    String code = i >= 0 ? u.substring(i + 5) : u;
    int amp = code.indexOf('&');
    if (amp >= 0) code = code.substring(0, amp);
    String err;
    if (u.indexOf("error=") >= 0) err = T("Spotify zwrócił błąd: ", "Spotify returned an error: ") + esc(u.substring(u.indexOf("error=")));
    else if (code.length() < 20) err = T("To nie wygląda na adres z kodem – skopiuj cały adres z paska.", "That doesn't look like an address with a code – copy the whole address.");
    bool ok = !err.length() && spotify_login_code(code.c_str(), err, REDIRECT_URI);
    ev_log(ok ? T("Spotify: zalogowano", "Spotify: logged in") : T("Spotify: logowanie nieudane", "Spotify: login failed"));
    if (ok) { music_message(NULL, NULL); music_qr(NULL, NULL, NULL, false); }
    send_settings(ok ? String("<b class=ok>") + T("Gotowe! Pilot jest połączony ze Spotify.", "Done! The remote is connected to Spotify.") + "</b>"
                     : String("<b class=err>") + T("Nie udało się: ", "Failed: ") + esc(err) + "</b>", "spotify");
  });
  web.on("/relay", HTTP_POST, []() {
    String r = web.arg("relay");
    r.trim();
    if (r.length() && !r.startsWith("https://")) r = "";   // Spotify przyjmuje tylko HTTPS
    Preferences p;
    p.begin("sp", false);
    p.putString("relay", r);
    p.end();
    relay_url = r;
    web.sendHeader("Location", "/?t=spotify", true);
    web.send(303, "text/plain", "");
  });
  // powrót ze Spotify przez stronę pośrednią: /cb?code=…
  web.on("/cb", HTTP_GET, []() {
    String err;
    if (web.hasArg("error")) err = "Spotify: " + web.arg("error");
    else if (!web.hasArg("code") || web.arg("code").length() < 20) err = "brak kodu logowania";
    bool ok = !err.length() && spotify_login_code(web.arg("code").c_str(), err, redirect_uri().c_str());
    ev_log(ok ? T("Spotify: zalogowano", "Spotify: logged in") : T("Spotify: logowanie nieudane", "Spotify: login failed"));
    if (ok) { music_qr(NULL, NULL, NULL, false); music_message(NULL, NULL); }
    web.send(200, "text/html; charset=utf-8",
             String("<!doctype html><html><head><title>Spotify Pilot</title>") + CSS + "</head><body>" +
             (ok ? String(T("<h1>Gotowe ✓</h1><p>Pilot jest połączony ze Spotify. Możesz zamknąć tę kartę.</p>",
                            "<h1>Done ✓</h1><p>The remote is connected to Spotify. You can close this tab.</p>"))
                 : String(T("<h1>Nie udało się</h1><p class=err>", "<h1>Failed</h1><p class=err>")) + esc(err) + "</p><p><a href='/'>" +
                       T("Spróbuj ponownie", "Try again") + "</a></p>") +
             "</body></html>");
  });
  web.on("/ui", HTTP_POST, []() {
    auto gi = [](const char *n, int def, int mn, int mx) { int v = web.hasArg(n) ? web.arg(n).toInt() : def; return v < mn ? mn : v > mx ? mx : v; };
    String f = web.arg("f");   // który formularz – pola wyboru z innych formularzy zostają bez zmian
    if (f == "disp") {
      ucfg.bright = gi("bright", ucfg.bright, 5, 100);
      ucfg.artbg = web.hasArg("artbg");
    } else if (f == "rot") {
      ucfg.rot = gi("rot", ucfg.rot, 0, 4);
      ucfg.rot_rev = web.hasArg("rot_rev");
    } else if (f == "sleep") {
      ucfg.dim_s = gi("dim_s", ucfg.dim_s, 10, 3600);
      ucfg.dim_lvl = gi("dim_lvl", ucfg.dim_lvl, 1, 100);
      ucfg.off_s = gi("off_s", ucfg.off_s, 20, 7200);
      ucfg.deep_min = gi("deep_min", ucfg.deep_min, 0, 600);
      ucfg.lift = web.hasArg("lift");
      ucfg.wifi_save = web.hasArg("wsave");
    } else if (f == "clock") {
      ucfg.clock = web.hasArg("clock");
      ucfg.clock_play = web.hasArg("clkpl");
      ucfg.clock_lvl = gi("clock_lvl", ucfg.clock_lvl, 1, 100);
    }
    save_ucfg();
    music_set_artbg(ucfg.artbg);
    music_wake();
    send_settings(String("<b class=ok>") + T("Zapisano.", "Saved.") + "</b>", f == "sleep" ? "czuwanie" : f == "clock" ? "zegar" : "ekran");
  });
  auto gi = [](const char *n, int def, int mn, int mx) { int v = web.hasArg(n) ? web.arg(n).toInt() : def; return v < mn ? mn : v > mx ? mx : v; };
  web.on("/alarm", HTTP_POST, [gi]() {
    ucfg.al_on = web.hasArg("al_on");
    String t = web.arg("al_t");
    if (t.length() >= 5) { ucfg.al_h = constrain(t.substring(0, 2).toInt(), 0, 23); ucfg.al_m = constrain(t.substring(3, 5).toInt(), 0, 59); }
    ucfg.al_days = 0;
    for (int d = 0; d < 7; d++) if (web.hasArg("d" + String(d))) ucfg.al_days |= 1 << d;
    String pl = web.arg("al_pl");
    int k = pl.indexOf('\t');
    if (k > 0) { ucfg.al_uri = pl.substring(0, k); ucfg.al_name = pl.substring(k + 1); }
    String dv = web.arg("al_dv");
    k = dv.indexOf('\t');
    ucfg.al_dev = k > 0 ? dv.substring(0, k) : "";
    ucfg.al_dev_name = k > 0 ? dv.substring(k + 1) : "";
    ucfg.al_v0 = gi("al_v0", ucfg.al_v0, 0, 100);
    ucfg.al_v1 = gi("al_v1", ucfg.al_v1, 0, 100);
    ucfg.al_ramp = gi("al_ramp", ucfg.al_ramp, 0, 30);
    save_ucfg();
    send_settings(ucfg.al_on && !ucfg.al_days ? String("<b class=err>") + T("Budzik włączony, ale nie wybrano żadnego dnia.", "Alarm enabled, but no day selected.") + "</b>"
                                              : String("<b class=ok>") + T("Zapisano budzik.", "Alarm saved.") + "</b>", "budzik");
  });
  web.on("/lists", HTTP_POST, []() {
    spotify_cmd("plist");
    spotify_cmd("devs");
    web.send(200, "text/html; charset=utf-8", String(CSS) + "<meta http-equiv=refresh content='5;url=/?t=budzik'><p>" + T("Wczytuję listy ze Spotify… strona odświeży się za 5 s.", "Loading lists from Spotify… the page will refresh in 5 s.") + "</p>");
  });
  web.on("/input", HTTP_POST, [gi]() {
    ucfg.key_act = gi("key_act", ucfg.key_act, 0, 8);
    ucfg.pwr_act = gi("pwr_act", ucfg.pwr_act, 0, 8);
    ucfg.boot_act = gi("boot_act", ucfg.boot_act, 0, 8);
    ucfg.boot_long = gi("boot_long", ucfg.boot_long, 0, 8);
    ucfg.key_long = gi("key_long", ucfg.key_long, 0, 8);
    ucfg.tap = web.hasArg("tap");
    ucfg.shake = web.hasArg("shake");
    ucfg.twist = web.hasArg("twist");
    ucfg.twist_rev = web.hasArg("twrev");
    ucfg.twist_step = gi("twstep", ucfg.twist_step, 1, 20);
    save_ucfg();
    send_settings(String("<b class=ok>") + T("Zapisano przyciski i gesty.", "Buttons and gestures saved.") + "</b>", "sterowanie");
  });
  web.on("/clocknow", HTTP_POST, []() {   // podgląd: zegar na pilocie do pierwszego dotknięcia
    force_clock = true;
    send_settings(String("<b class=ok>") + T("Pilot pokazuje zegar – dotknij ekranu, aby wrócić.", "The remote shows the clock – touch the screen to go back.") + "</b>", "zegar");
  });
  web.on("/weather", HTTP_POST, []() {
    String c = web.arg("wx_city");
    c.trim();
    spotify_weather_set(web.hasArg("wx_en"), c.c_str());
    send_settings(String("<b class=ok>") + T("Zapisano pogodę.", "Weather saved.") + "</b>", "zegar");
  });
  web.on("/night", HTTP_POST, [gi]() {
    ucfg.night = web.hasArg("night");
    ucfg.night_from = gi("n_from", ucfg.night_from, 0, 23);
    ucfg.night_to = gi("n_to", ucfg.night_to, 0, 23);
    ucfg.night_lvl = gi("n_lvl", ucfg.night_lvl, 1, 100);
    save_ucfg();
    send_settings(String("<b class=ok>") + T("Zapisano tryb nocny.", "Night mode saved.") + "</b>", "zegar");
  });
  web.on("/calib", HTTP_POST, []() {
    float g = sqrtf(acc_x * acc_x + acc_y * acc_y);
    String m;
    if (!imu_ok) m = String("<b class=err>") + T("Brak akcelerometru.", "No accelerometer.") + "</b>";
    else if (g < 0.6f) m = String("<b class=err>") + T("Pilot leży płasko – trzymaj go pionowo i spróbuj ponownie.", "The remote is lying flat – hold it upright and try again.") + "</b>";
    else {
      ucfg.calib = atan2f(acc_y, acc_x) * 57.2958f;
      if (ucfg.rot != 4) ucfg.rot = 4;
      save_ucfg();
      m = String("<b class=ok>") + T("Skalibrowano – obrót automatyczny włączony.", "Calibrated – auto rotation enabled.") + "</b>";
    }
    send_settings(m, "ekran");
  });
  web.on("/wifiadd", HTTP_POST, []() {
    String ss = web.arg("ssid");
    ss.trim();
    for (int i = 1; i < NET_MAX && ss.length(); i++)
      if (!net_ssid[i].length()) { save_net(i, ss, web.arg("pass")); break; }
    web.sendHeader("Location", "/?t=wifi", true);
    web.send(303, "text/plain", "");
  });
  web.on("/wifiopt", HTTP_POST, []() {
    ucfg.wifi_noax = web.hasArg("noax");
    save_ucfg();
    web.send(200, "text/html; charset=utf-8", String(CSS) + "<meta http-equiv=refresh content='12;url=/?t=wifi'><p>" +
             T("Łączę ponownie z Wi-Fi… strona odświeży się za kilka sekund.", "Reconnecting to Wi-Fi… the page will refresh in a few seconds.") + "</p>");
    delay(500);
    ESP.restart();   // ustawienia radia najpewniej działają po świeżym starcie
  });
  web.on("/wifidel", HTTP_POST, []() {
    int i = web.arg("i").toInt();
    if (i > 0 && i < NET_MAX) save_net(i, "", "");
    web.sendHeader("Location", "/?t=wifi", true);
    web.send(303, "text/plain", "");
  });
  // aktualizacja oprogramowania przez Wi-Fi (druga partycja programu)
  web.on("/update", HTTP_POST, []() {
    bool ok = !Update.hasError();
    web.send(200, "text/html; charset=utf-8",
             String("<!doctype html><html><head><title>Spotify Pilot</title>") + CSS + "<meta http-equiv=refresh content='12;url=/?t=system'></head><body>" +
             (ok ? String(T("<h1>Zaktualizowano ✓</h1><p>Pilot uruchamia się ponownie – strona odświeży się sama za kilka sekund.</p>",
                            "<h1>Updated ✓</h1><p>The remote is restarting – this page will refresh by itself in a few seconds.</p>"))
                 : String(T("<h1>Nie udało się</h1><p class=err>", "<h1>Failed</h1><p class=err>")) + esc(Update.errorString()) + "</p><p><a href='/?t=system'>" +
                       T("Wróć", "Back") + "</a></p>") +
             "</body></html>");
    delay(800);
    ev_log(ok ? T("Aktualizacja: OK", "Update: OK") : T("Aktualizacja: błąd", "Update: failed"));
    if (ok) ESP.restart();
    ota_busy = false;
    spotify_set_standby(false);
    music_message(NULL, NULL);
  }, []() {
    HTTPUpload &u = web.upload();
    if (u.status == UPLOAD_FILE_START) {
      ota_busy = true;
      ev_log(T("Aktualizacja: start", "Update: started"));
      spotify_set_standby(true);   // mniej ruchu w sieci w trakcie wgrywania
      music_message(T("Aktualizacja", "Update"), T("Wgrywam nową wersję przez Wi-Fi…\nNie wyłączaj pilota.", "Installing a new version over Wi-Fi…\nDon't turn the remote off."));
      Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH);
    } else if (u.status == UPLOAD_FILE_WRITE) {
      if (Update.write(u.buf, u.currentSize) != u.currentSize) Update.printError(Serial);
    } else if (u.status == UPLOAD_FILE_END) {
      if (!Update.end(true)) Update.printError(Serial);
    } else if (u.status == UPLOAD_FILE_ABORTED) {
      Update.abort();
    }
  });
  web.on("/lang", HTTP_GET, []() {   // zmiana języka: zapis i restart (ekran pilota buduje się w nowym języku)
    uint8_t l = web.arg("l") == "en" ? 1 : 0;
    String t = web.arg("t");
    if (!t.length()) t = "spotify";
    if (l == g_lang) { web.sendHeader("Location", "/?t=" + t, true); web.send(303, "text/plain", ""); return; }
    Preferences p;
    p.begin("ui", false);
    p.putUChar("lang", l);
    p.end();
    g_lang = l;
    web.send(200, "text/html; charset=utf-8", String(CSS) + "<meta http-equiv=refresh content='9;url=/?t=" + t + "'><p>" +
             T("Zmieniam język – pilot uruchamia się ponownie, strona odświeży się sama…",
               "Switching language – the remote is restarting, this page will refresh by itself…") + "</p>");
    delay(600);
    ESP.restart();
  });
  web.on("/cacheclr", HTTP_POST, []() {
    art_cache_clear();
    send_settings(String("<b class=ok>") + T("Wyczyszczono pamięć okładek.", "Cover cache cleared.") + "</b>", "system");
  });
  web.on("/reboot", HTTP_POST, []() {
    web.send(200, "text/html; charset=utf-8", String(CSS) + "<meta http-equiv=refresh content='8;url=/?t=system'><p>" + T("Uruchamiam ponownie… strona odświeży się za chwilę.", "Restarting… the page will refresh shortly.") + "</p>");
    delay(500);
    ESP.restart();
  });
  web.on("/wifi", HTTP_POST, []() {
    Preferences p;
    p.begin("cv", false);
    p.putString("ssid", "");
    p.end();
    web.send(200, "text/html; charset=utf-8", String(CSS) + T("<h1>OK</h1>Połącz się z siecią " AP_NAME ".", "<h1>OK</h1>Connect to the network " AP_NAME "."));
    delay(1000);
    ESP.restart();
  });
  web.begin();
}

// ---------------------------------------------------------------- setup / loop

static String settings_url() { return "http://" + WiFi.localIP().toString(); }

static void show_login_help() {
  bool app_ok = spotify_client_id().length() && spotify_has_secret();
  const char *title = spotify_needs_auth() ? T("Zaloguj ponownie", "Log in again") : T("Połącz ze Spotify", "Connect to Spotify");
  if (app_ok && relay_url.length()) {
    music_qr(title, auth_url().c_str(), T("Zeskanuj telefonem i zaloguj się w Spotify", "Scan with your phone and log in to Spotify"), false);
  } else {
    String cap = T("Zeskanuj telefonem albo otwórz\n", "Scan with your phone or open\n") + settings_url();
    music_qr(title, settings_url().c_str(), cap.c_str(), false);
  }
}

// przytrzymanie palca: kod QR do strony ustawień
static bool rtc_ok = false;
static volatile bool ntp_synced = false;
static void on_ntp(struct timeval *) { ntp_synced = true; }
static volatile bool want_settings_qr = false;
static void on_qr_request() { want_settings_qr = true; }
// menu pilota → "Informacje"
static String info_text() {
  bool w = WiFi.status() == WL_CONNECTED;
  uint32_t up = millis() / 60000;
  int pc = Axp2101_BatteryPercent();
  String s = String(T("Wersja", "Version")) + "\t" FW_VERSION "\n";
  s += String(T("Adres IP", "IP address")) + "\t" + (w ? WiFi.localIP().toString() : String(T("brak Wi-Fi", "no Wi-Fi"))) + "\n";
  if (w) {
    s += String("Wi-Fi\t") + WiFi.SSID() + "\n";
    s += String(T("Sygnał", "Signal")) + "\t" + WiFi.RSSI() + " dBm · " + T("kanał ", "channel ") + WiFi.channel() + "\n";
  }
  if (pc >= 0)
    s += String(T("Bateria", "Battery")) + "\t" + pc + "% · " + String(Axp2101_BattVoltage() / 1000.0f, 2) + " V" +
         (Axp2101_IsCharging() ? T(" · ładuje", " · charging") : "") + "\n";
  s += String(T("Spotify", "Spotify")) + "\t" + (spotify_online() ? T("połączono", "connected") : spotify_has_creds() ? T("łączenie…", "connecting…") : T("niezalogowany", "not logged in")) + "\n";
  s += String(T("Działa od", "Uptime")) + "\t" + (up / 1440) + " d " + (up / 60 % 24) + " h " + (up % 60) + " min\n";
  s += String(T("Wolna pamięć", "Free memory")) + "\t" + (ESP.getFreeHeap() / 1024) + " KB\n";
  uint32_t ra, rm;
  bsp_render_stats(ra, rm);
  s += String(T("Klatka ekranu", "Screen frame")) + "\t" + String(ra / 1000.0f, 1) + " ms (max " + (rm / 1000) + ")\n";
  s += String(T("Ustawienia", "Settings")) + "\thttp://" HOSTNAME ".local\n";
  return s;
}

void setup() {
  Serial.begin(115200);
  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  esp_reset_reason_t rr = esp_reset_reason();
  String crash_info = spotify_crash_info();   // odczyt przed startem zadania Spotify (które ją zeruje)
  crash_dump = read_coredump();
  if (crash_dump.length()) Serial.println(crash_dump);

  load_ucfg();
  Custom_PmicPortInit(&i2cbus, 0x34);   // zasilanie ekranu i bateria (AXP2101)
  bsp_lvgl_init(i2cbus);
  music_ui_init();
  music_set_artbg(ucfg.artbg);
  imu_ok = imu_begin(i2cbus);
  // zegar sprzętowy: godzina od razu po starcie, jeszcze bez internetu
  setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
  tzset();
  rtc_ok = rtc_begin(i2cbus);
  time_t rt;
  if (rtc_ok && rtc_read(rt) && time(NULL) < 1700000000) {   // po głębokim śnie czas już jest
    struct timeval tv = {rt, 0};
    settimeofday(&tv, NULL);
  }
  sntp_set_time_sync_notification_cb(on_ntp);
  {
    static const char *RR[] = {"?", T("włączenie zasilania", "power on"), "ext", T("restart programowy", "software restart"),
                               T("awaria", "crash"), "watchdog", "watchdog", "watchdog", T("głęboki sen", "deep sleep"),
                               "brownout", "SDIO", "USB", "JTAG", "efuse", T("zasilanie", "power glitch")};
    ev_log(T("Start v%s (%s)", "Start v%s (%s)"), FW_VERSION, rr < 15 ? RR[rr] : "?");
  }
  Axp2101_EnablePwrKey();
  pinMode(KEY_BTN_PIN, INPUT_PULLUP);
  Serial.printf("[imu] %s\n", imu_ok ? "QMI8658 OK" : "brak");
  if (ucfg.rot < 4 && bsp_lvgl_lock(1000)) { bsp_set_rotation(ucfg.rot); bsp_lvgl_unlock(); }

  load_wifi();
  load_relay();
  music_set_qr_cb(on_qr_request);
  music_set_twist_cb(twist_get, twist_toggle);
  music_set_settings_cb(set_count, set_label, set_act);
  music_set_info_cb(info_text);
  bool force_portal = false;
  if (digitalRead(BOOT_BTN_PIN) == LOW) {
    music_message(T("Konfiguracja", "Setup"), T("Trzymaj BOOT jeszcze chwilę, aby zmienić sieć Wi-Fi…", "Keep holding BOOT to change the Wi-Fi network…"));
    uint32_t t0 = millis();
    while (digitalRead(BOOT_BTN_PIN) == LOW && millis() - t0 < 3000) delay(20);
    force_portal = millis() - t0 >= 3000;
    music_message(NULL, NULL);
  }
  if (force_portal || !cfg_ssid.length()) run_portal();

  music_splash_status((String(T("Łączę z Wi-Fi: ", "Connecting to Wi-Fi: ")) + cfg_ssid).c_str());
  WiFi.mode(WIFI_STA);
  WiFi.onEvent(wifi_event);
  wifi_radio_setup();
  WiFi.setHostname(HOSTNAME);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);   // bez usypiania radia – stabilniejsze połączenie (płytka i tak jest zasilana z USB/baterii)
  uint32_t t0 = millis();
  if (connect_fast()) {   // ostatni punkt dostępu bez skanowania; gdy nie odpowie w 4 s – pełne wyszukiwanie
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 4000) delay(50);
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("[wifi] szybkie łączenie nieudane – skanuję");
      WiFi.disconnect();
      connect_best();
    }
  } else {
    connect_best();
  }
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) delay(50);
  Serial.printf("[wifi] połączono po %lu ms\n", (unsigned long)(millis() - t0));
  if (WiFi.status() != WL_CONNECTED) {
    music_message(T("Nie mogę połączyć się z Wi-Fi", "Can't connect to Wi-Fi"), T("Sprawdź hasło. Za 5 sekund otworzę konfigurację (sieć " AP_NAME ").", "Check the password. Wi-Fi setup opens in 5 seconds (network " AP_NAME ")."));
    delay(5000);
    run_portal();
  }
  MDNS.begin(HOSTNAME);
  configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "time.google.com");   // zegar (czas polski)
  setup_web();

  String hint = T("Włącz muzykę w Spotify · ", "Play something on Spotify · ") + settings_url();
  music_set_hint(hint.c_str());
  if (crash_dump.length()) {
    String rep = crash_msg.length() ? crash_msg : String(T("Awaria", "Crash"));
    rep = T("Wersja " FW_VERSION " · ", "Version " FW_VERSION " · ") + crash_info + "\n\n" + crash_dump +
          T("\n\nZrób zdjęcie. Ekran zniknie za 30 s.", "\n\nTake a photo. This screen closes in 30 s.");
    music_message(T("Raport awarii", "Crash report"), rep.c_str());
    for (int i = 0; i < 300; i++) { web.handleClient(); delay(100); }
    music_message(NULL, NULL);
  }
  spotify_begin();
  music_message(NULL, NULL);
  if (!spotify_has_creds()) show_login_help();

  if (rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT || rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT ||
      (rr == ESP_RST_SW && (crash_info.startsWith("zawieszon") || crash_info.indexOf(" hang") > 0))) {
    crash_msg = T("Błąd (", "Error (") + String((int)rr) + T(") przy: ", ") at: ") + crash_info;
    Serial.println(crash_msg);
  }
  Serial.printf("[mem] start: wolne %lu, największy blok %lu\n", (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMaxAllocHeap());
}

static uint8_t scr_level = 255;
static int scr_mode = -1;   // 0 normalnie, 1 przyciemniony, 2 wygaszony / zegar

static bool alarm_active = false;

// przycisk z rozpoznawaniem krótkiego i długiego naciśnięcia: poll() zwraca 0 nic, 1 krótko, 2 długo
struct Btn {
  int8_t state = -1;          // -1 = nieznany (stan przy starcie to nie naciśnięcie)
  bool long_done = false;
  uint32_t t = 0, down_t = 0;
  int poll(bool pressed) {
    if (state < 0) { state = pressed; return 0; }
    uint32_t now = millis();
    if (pressed != (bool)state && now - t > 40) {   // zmiana po odbiciu styków
      state = pressed;
      t = now;
      if (pressed) { down_t = now; long_done = false; return 0; }
      return long_done ? 0 : 1;   // puszczony: krótkie, chyba że było już długie
    }
    if (state == 1 && !long_done && down_t && now - down_t > 800) { long_done = true; return 2; }
    return 0;
  }
};

// akcje przycisków i gestów: 0 nic, 1 play/pauza, 2 następny, 3 poprzedni, 4 polub, 5 pierwszy skrót, 6 skróty, 7 menu
static void do_action(int a, const char *src) {
  if (alarm_active) return;   // w trakcie budzika działają tylko przyciski na ekranie
  if (scr_mode == 2 && strcmp(src, "tap") != 0) { music_wake(); return; }   // wygaszony ekran: przycisk tylko budzi
  music_wake();
  Serial.printf("[akcja] %s -> %d\n", src, a);
  switch (a) {
    case 1: spotify_cmd("toggle"); break;
    case 2: music_skip(true); music_note(T("Następny »", "Next »")); break;
    case 3: music_skip(false); music_note(T("« Poprzedni", "« Previous")); break;
    case 4: spotify_cmd("like"); music_note(T("Polubiono / usunięto z polubionych", "Liked / unliked")); break;
    case 5: {
      Preferences p;
      p.begin("sc", true);
      String u = p.getString("u0", "");
      p.end();
      if (u.length()) { String c = "pl:" + u; spotify_cmd(c.c_str()); music_note(T("Pierwszy skrót", "First shortcut")); }
      else music_note(T("Brak skrótów – przypnij playlistę", "No shortcuts – pin a playlist"));
      break;
    }
    case 6: music_open_shortcuts(); break;
    case 7: if (spotify_online()) music_open_menu(); else music_note(T("Menu dostępne po połączeniu ze Spotify", "Menu is available once connected to Spotify")); break;
    case 8:
      twist_toggle();
      music_note(ucfg.twist ? T("Pokrętło głośności włączone", "Volume dial on") : T("Pokrętło głośności zablokowane", "Volume dial locked"));
      break;
  }
}

// akcelerometr (co 10 ms): podwójne stuknięcie, potrząśnięcie; co 100 ms: podniesienie i obrót
static void imu_tick() {
  static uint32_t last = 0, last_slow = 0, rot_since = 0;
  static int rot_cand = -1, rot_cur = -1;
  static float base = 1.0f;                     // wolno zmieniająca się wartość |a| (grawitacja)
  static bool spike = false;
  static uint32_t spike_t = 0, tap1_t = 0, quiet_since = 0, shake_t0 = 0, cooldown = 0;
  static int shake_n = 0;
  if (!imu_ok || millis() - last < 10) return;
  last = millis();
  float x, y, z, gx, gy, gz;
  if (!imu_read(x, y, z, gx, gy, gz)) return;
  float mag = sqrtf(x * x + y * y + z * z);

  // pokrętło: obrót wokół osi prostopadłej do ekranu; co 22° -> głośność ±5
  static float twist_ang = 0;
  static uint32_t twist_quiet = 0, twist_t = 0;
  uint32_t tnow = millis();
  float dt = twist_t ? (tnow - twist_t) / 1000.0f : 0.01f;
  twist_t = tnow;
  if (ucfg.twist && !alarm_active && fabsf(gz) > 45 && fabsf(gx) < 70 && fabsf(gy) < 70 && fabsf(mag - 1.0f) < 0.35f) {
    twist_ang += gz * dt;
    twist_quiet = tnow;
    if (fabsf(twist_ang) >= 22) {
      float sgn = twist_ang > 0 ? 1 : -1;
      twist_ang -= sgn * 22;                                   // reszta przechodzi na następny krok
      int dir = (sgn > 0 ? -1 : 1) * (ucfg.twist_rev ? -1 : 1);   // zgodnie z ruchem wskazówek zegara = głośniej
      music_vol_step(dir * ucfg.twist_step);
    }
  } else if (tnow - twist_quiet > 300) {
    twist_ang = 0;   // ruch się zatrzymał – zacznij liczyć od nowa
  }
  float hp = fabsf(mag - base);                 // nagłe szarpnięcie ponad grawitację
  base += (mag - base) * 0.05f;
  uint32_t now = millis();
  if (now > cooldown) {
    if (!spike && hp > 0.6f) {   // początek impulsu
      spike = true;
      spike_t = now;
      // potrząsanie: ≥4 silne impulsy w 1,2 s
      if (hp > 1.0f) {
        if (now - shake_t0 > 1200) { shake_t0 = now; shake_n = 0; }
        if (++shake_n >= 4) {
          shake_n = 0;
          tap1_t = 0;
          cooldown = now + 1500;
          if (ucfg.shake) do_action(2, "shake");
        }
      }
    } else if (spike && hp < 0.25f) {   // koniec impulsu
      spike = false;
      bool short_tap = now - spike_t < 90 && now - quiet_since > 150;   // krótki impuls po chwili spokoju
      if (short_tap) {
        if (tap1_t && now - tap1_t > 120 && now - tap1_t < 500) {
          tap1_t = 0;
          cooldown = now + 800;
          if (ucfg.tap) do_action(1, "tap");
        } else {
          tap1_t = now;
        }
      }
      quiet_since = now;
    }
    if (!spike && hp < 0.25f && now - quiet_since > 1000) quiet_since = now - 1000;   // długi spokój
    if (tap1_t && now - tap1_t > 600) tap1_t = 0;
  }

  if (now - last_slow < 100) return;
  last_slow = now;
  float d = fabsf(x - acc_x) + fabsf(y - acc_y) + fabsf(z - acc_z);
  acc_x = x; acc_y = y; acc_z = z;
  if (ucfg.lift && d > 0.35f && scr_mode > 0) music_wake();

  int want = ucfg.rot < 4 ? ucfg.rot : -1;
  if (ucfg.rot == 4 && ucfg.calib < 999) {
    float g = sqrtf(x * x + y * y);
    if (g > 0.7f && fabsf(z) < 0.6f) {   // pilot stoi (nie leży płasko)
      float a = atan2f(y, x) * 57.2958f - ucfg.calib;
      while (a < 0) a += 360;
      while (a >= 360) a -= 360;
      int q = (int)((a + 45) / 90) % 4;
      float off = fabsf(a - q * 90);
      if (off > 180) off = 360 - off;
      if (off < 30) want = ucfg.rot_rev ? (4 - q) % 4 : q;   // tylko wyraźnie w danej ćwiartce
    }
  } else if (ucfg.rot == 4) {
    want = 0;
  }
  if (want < 0) return;
  if (want != rot_cand) { rot_cand = want; rot_since = millis(); }
  if (want != rot_cur && millis() - rot_since > 700 && bsp_lvgl_lock(200)) {
    bsp_set_rotation(want);
    bsp_lvgl_unlock();
    rot_cur = want;
  }
}

// sekundy do najbliższego budzika (-1 = brak)
static long secs_to_alarm() {
  if (!ucfg.al_on || !ucfg.al_days) return -1;
  time_t now = time(NULL);
  if (now < 1700000000) return -1;
  struct tm t;
  localtime_r(&now, &t);
  for (int d = 0; d < 8; d++) {
    struct tm a = t;
    a.tm_mday += d;
    a.tm_hour = ucfg.al_h;
    a.tm_min = ucfg.al_m;
    a.tm_sec = 0;
    a.tm_isdst = -1;
    time_t at = mktime(&a);
    struct tm chk;
    localtime_r(&at, &chk);
    int wd = (chk.tm_wday + 6) % 7;   // 0 = poniedziałek
    if (at > now && (ucfg.al_days >> wd & 1)) return at - now;
  }
  return -1;
}

// głęboki sen: ekran i Wi-Fi wyłączone, budzi dotknięcie ekranu (pin przerwania dotyku)
[[noreturn]] static void deep_sleep() {
  ev_log(T("Głęboki sen", "Deep sleep"));
  Serial.println("[sen] glęboki sen");
  if (bsp_lvgl_lock(1000)) bsp_display_sleep();   // blokada zostaje – nic już nie rysuje
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  rtc_gpio_pullup_en((gpio_num_t)BSP_LCD_TOUCH_INT);
  esp_sleep_enable_ext1_wakeup_io(1ULL << BSP_LCD_TOUCH_INT, ESP_EXT1_WAKEUP_ANY_LOW);
  long al = secs_to_alarm();   // obudź się 2 min przed budzikiem (Wi-Fi i Spotify muszą zdążyć)
  if (al > 0) esp_sleep_enable_timer_wakeup((uint64_t)(al > 150 ? al - 120 : 30) * 1000000ULL);
  delay(50);
  esp_deep_sleep_start();
  for (;;) {}
}

void loop() {
  if (ucfg_dirty) { ucfg_dirty = false; save_ucfg(); }   // zmiana z menu pilota / przycisku
  if (artbg_dirty) { artbg_dirty = false; music_set_artbg(ucfg.artbg); }
  static int rot_applied = -2;   // bez akcelerometru obrót z menu ustawiamy tutaj (z nim robi to imu_tick)
  if (!imu_ok && ucfg.rot < 4 && ucfg.rot != rot_applied && bsp_lvgl_lock(200)) { bsp_set_rotation(ucfg.rot); bsp_lvgl_unlock(); rot_applied = ucfg.rot; }
  web.handleClient();

  // BOOT i KEY: krótkie naciśnięcie (po puszczeniu) i długie (po 0,8 s trzymania)
  static Btn boot_b, key_b;
  int ev = boot_b.poll(digitalRead(BOOT_BTN_PIN) == LOW);
  if (ev) do_action(ev == 1 ? ucfg.boot_act : ucfg.boot_long, ev == 1 ? "BOOT" : "BOOT długo");

  imu_tick();
  if (wifi_fast_save) { wifi_fast_save = false; wifi_fast_store(); }
  if (!ota_busy && !alarm_active && !wifi_sleeping) wifi_roam_check();

  // KEY (GPIO10) i krótkie naciśnięcie PWR (przez AXP2101)
  static uint32_t pwr_t = 0;
  ev = key_b.poll(digitalRead(KEY_BTN_PIN) == LOW);
  if (ev) do_action(ev == 1 ? ucfg.key_act : ucfg.key_long, ev == 1 ? "KEY" : "KEY długo");
  if (millis() - pwr_t > 150) {
    pwr_t = millis();
    if (Axp2101_PwrShortPressed()) do_action(ucfg.pwr_act, "PWR");
  }

  // budzik
  static uint32_t al_check = 0, al_t0 = 0, al_vol_t = 0, snooze_until = 0;
  static int al_fired_day = -1;
  if (millis() - al_check > 1000) {
    al_check = millis();
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    int wd = (t.tm_wday + 6) % 7;
    bool due = now > 1700000000 && ucfg.al_on && (ucfg.al_days >> wd & 1) && t.tm_hour == ucfg.al_h &&
               t.tm_min == ucfg.al_m && al_fired_day != t.tm_yday;
    bool snooze_due = snooze_until && (int32_t)(millis() - snooze_until) >= 0;
    if (due || snooze_due) {
      if (due) al_fired_day = t.tm_yday;
      snooze_until = 0;
      alarm_active = true;
      al_t0 = al_vol_t = millis();
      spotify_alarm(ucfg.al_uri.c_str(), ucfg.al_dev.c_str(), ucfg.al_v0);
      char b[8];
      snprintf(b, sizeof(b), "%02d:%02d", t.tm_hour, t.tm_min);
      music_alarm_show(b);
      ev_log(T("Budzik %s: %s", "Alarm %s: %s"), b, ucfg.al_uri == "liked" ? T("Polubione utwory", "Liked Songs") : ucfg.al_name.c_str());
      Serial.printf("[budzik] %s\n", b);
    }
    if (alarm_active) {
      music_wake();   // ekran zapalony przez cały budzik
      uint32_t ramp = (uint32_t)ucfg.al_ramp * 60000;
      uint32_t el = millis() - al_t0;
      if (ramp && el <= ramp + 15000 && millis() - al_vol_t >= 15000) {   // głośniej co 15 s
        al_vol_t = millis();
        int v = ucfg.al_v0 + (int)((ucfg.al_v1 - ucfg.al_v0) * (float)min(el, ramp) / ramp);
        char c[16];
        snprintf(c, sizeof(c), "vol:%d", v);
        spotify_cmd(c);
      }
      int act = music_alarm_action();
      if (act || el > 30 * 60000UL) {   // stop, drzemka albo 30 min bez reakcji
        alarm_active = false;
        music_alarm_hide();
        spotify_cmd("pause");
        ev_log(act == 2 ? T("Budzik: drzemka", "Alarm: snoozed") : act == 1 ? T("Budzik: stop", "Alarm: stopped") : T("Budzik: koniec po 30 min", "Alarm: ended after 30 min"));
        if (act == 2) { snooze_until = millis() + 9 * 60000UL; music_note(T("Drzemka – budzik za 9 min", "Snoozed – alarm in 9 min")); }
      }
    }
  }

  // tryb nocny i historia baterii (co 30 s)
  static uint32_t slow_t = 0;
  static bool night_now = false;
  if (millis() - slow_t > 30000 || !slow_t) {
    slow_t = millis();
    bat_log();
    if (ntp_synced && rtc_ok) {   // czas z internetu -> zegar sprzętowy
      ntp_synced = false;
      static bool first = true;
      if (rtc_write(time(NULL)) && first) { first = false; ev_log(T("Zegar ustawiony z internetu", "Clock set from the internet")); }
    }
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    bool n = ucfg.night && now > 1700000000 &&
             (ucfg.night_from > ucfg.night_to ? (t.tm_hour >= ucfg.night_from || t.tm_hour < ucfg.night_to)
                                              : (t.tm_hour >= ucfg.night_from && t.tm_hour < ucfg.night_to));
    if (n != night_now) { night_now = n; music_set_night(n); scr_level = 255; }   // wymuś nowe jasności
  }

  // czuwanie (czasy z ustawień): przyciemnij, potem wygaś / zegar; Spotify odczytywane rzadziej
  static uint32_t last_sb = 0;
  if (millis() - last_sb > 500 && !ota_busy) {
    last_sb = millis();
    uint32_t idle = music_idle_ms();
    bool playing = spotify_is_playing();
    bool keep_on = playing && !(ucfg.clock && ucfg.clock_play);   // muzyka: przyciemnij, chyba że zegar także przy muzyce
    int m = idle < (uint32_t)ucfg.dim_s * 1000 ? 0 : (idle < (uint32_t)ucfg.off_s * 1000 || keep_on) ? 1 : 2;
    static uint32_t prev_idle = 0;   // podgląd zegara z panelu – do pierwszego dotknięcia
    if (force_clock && idle < prev_idle) force_clock = false;
    prev_idle = idle;
    if (force_clock) m = 2;
    uint8_t lvl = m == 0 ? ucfg.bright : m == 1 ? ucfg.dim_lvl : ucfg.clock ? ucfg.clock_lvl : 0;
    if (night_now && lvl > ucfg.night_lvl) lvl = ucfg.night_lvl;   // w nocy ciemniej
    if (alarm_active && lvl < ucfg.night_lvl) lvl = ucfg.night_lvl;
    // na baterii: Wi-Fi wyłączone po minucie zgaszonego ekranu; wraca po dotknięciu i 2 min przed budzikiem
    static uint32_t m2_since = 0;
    if (m != 2) m2_since = 0; else if (!m2_since) m2_since = millis();
    long al_s = secs_to_alarm();
    bool want_sleep = m == 2 && !force_clock && ucfg.wifi_save && !Axp2101_UsbPowered() && !playing && !alarm_active && !snooze_until &&
                      m2_since && millis() - m2_since > 60000 && (al_s < 0 || al_s > 180);
    if (want_sleep && !wifi_sleeping) {
      ev_log(T("Wi-Fi uśpione (oszczędzanie baterii)", "Wi-Fi asleep (battery saver)"));
      wifi_sleeping = true;
      WiFi.disconnect(true);
      WiFi.mode(WIFI_OFF);
    } else if (!want_sleep && wifi_sleeping) {
      wifi_sleeping = false;
      wifi_wake_t = millis();
      WiFi.mode(WIFI_STA);
      wifi_radio_setup();
      if (!connect_fast()) connect_best();   // po uśpieniu Wi-Fi: od razu ostatni punkt dostępu (zapas: strażnik po 15 s)
    }
    if (m != scr_mode || lvl != scr_level) {
      scr_mode = m;
      scr_level = lvl;
      music_set_level(lvl, m == 2, ucfg.clock);
      spotify_set_standby(m == 2);
    }
    // głęboki sen: tylko na baterii, gdy ekran wygaszony i nic nie gra
    long al = secs_to_alarm();
    if (m == 2 && ucfg.deep_min > 0 && !playing && !alarm_active && !snooze_until && !Axp2101_UsbPowered() &&
        idle > (uint32_t)ucfg.deep_min * 60000 && (al < 0 || al > 300)) deep_sleep();
  }

  // logowanie wygasło – pokaż instrukcję
  static bool help_shown = false;
  if (spotify_needs_auth() && !help_shown) { help_shown = true; show_login_help(); }
  if (!spotify_needs_auth() && spotify_has_creds() && help_shown) { help_shown = false; music_qr(NULL, NULL, NULL, false); }
  if (want_settings_qr) {
    want_settings_qr = false;
    String cap = settings_url() + T("\nDotknij, aby zamknąć", "\nTap to close");
    music_qr(T("Ustawienia pilota", "Remote settings"), settings_url().c_str(), cap.c_str(), true);
  }

  // strażnik zawieszeń: ekran (LVGL) i połączenie ze Spotify
  static uint32_t last_guard = 0;
  if (millis() - last_guard > 3000) {
    last_guard = millis();
    if (bsp_lvgl_lock(8000)) {
      bsp_lvgl_unlock();
    } else {
      spotify_mark_hang(10);
      Serial.println("[guard] ekran nie odpowiada – restart");
      abort();   // zapisze raport awarii
    }
    if (spotify_busy_ms() > 90000) {
      spotify_mark_hang(11);
      Serial.println("[guard] Spotify nie odpowiada – restart");
      ev_log(T("Restart: Spotify nie odpowiadał", "Restart: Spotify did not respond"));
      esp_restart();
    }
  }

  // górny pasek: status połączenia, Wi-Fi, bateria (co 3 s)
  static uint32_t last_bar = 0;
  if (millis() - last_bar > 3000 || !last_bar) {
    last_bar = millis();
    bool w = WiFi.status() == WL_CONNECTED;
    if (!w && (wifi_sleeping || millis() - wifi_wake_t < 20000)) music_set_status(T("Łączenie…", "Connecting…"), 0x9A9AA0);
    else if (!w) music_set_status(T("Brak Wi-Fi", "No Wi-Fi"), 0xE5484D);
    else if (!spotify_has_creds() || spotify_needs_auth()) music_set_status(T("Nie zalogowano", "Not logged in"), 0xF5C542);
    else if (spotify_online()) music_set_status(T("Połączono", "Connected"), 0x1DB954);
    else music_set_status(T("Łączenie…", "Connecting…"), 0x9A9AA0);
    music_set_indicators(w ? WiFi.RSSI() : -127, w, Axp2101_BatteryPercent(), Axp2101_IsCharging(), Axp2101_UsbPowered());
    music_set_online(w && spotify_online());   // przycisk playlist dopiero po połączeniu

    // Wi-Fi: gdy połączenie zniknie na dłużej niż ~15 s, połącz od nowa (automatyczne wznawianie bywa zawodne)
    static uint32_t wifi_lost = 0;
    if (w || wifi_sleeping) wifi_lost = 0;
    else if (!wifi_lost) wifi_lost = millis();
    else if (millis() - wifi_lost > 15000) {
      wifi_lost = millis();
      Serial.println("[wifi] ponowne łączenie");
      ev_log(T("Wi-Fi: ponowne łączenie", "Wi-Fi: reconnecting"));
      WiFi.disconnect();
      wifi_radio_setup();
      connect_best();
    }
  }

  // ekran startowy: schowaj po połączeniu ze Spotify (albo gdy trzeba się zalogować / po 25 s)
  if (music_splash_visible()) {
    static uint32_t sp_last = 0;
    bool w = WiFi.status() == WL_CONNECTED;
    if (w && millis() - sp_last > 500) { sp_last = millis(); music_splash_status(T("Łączę ze Spotify…", "Connecting to Spotify…")); }
    if (millis() > 2500 && (spotify_online() || (w && (!spotify_has_creds() || spotify_needs_auth())) || millis() > 25000)) music_splash_done();
  }

  static bool scope_note = false;   // nowe uprawnienia – poproś raz o ponowne zalogowanie
  if (!scope_note && spotify_missing_scopes() && millis() > 20000) {
    scope_note = true;
    music_note(T("Zaloguj się ponownie (Menu → Ustawienia → Kod QR) – polubienia i historia", "Log in again (Menu → Settings → QR code) – likes and history"));
  }

  static uint32_t last_note = 0;
  if (crash_msg.length() && millis() < 40000 && millis() - last_note > 4000) {
    last_note = millis();
    music_note(crash_msg.c_str());
  }

  delay(5);
}
