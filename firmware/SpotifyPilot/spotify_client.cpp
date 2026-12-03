#include <Arduino.h>
#include <stdarg.h>
#include <WiFi.h>
#include <NetworkClientSecure.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <base64.h>
// Dekoder JPEG z pamięci ROM ESP32-C6. UWAGA: linker i tak wiąże jd_prepare/jd_decomp z ROM,
// więc trzeba używać nagłówka ROM (inny układ struktury JDEC niż w kopii z LVGL!)
#include "rom/tjpgd.h"
#include "spotify_client.h"
#include "i18n.h"
#include "evlog.h"
#include "artcache.h"
#include "music_ui.h"
#include <esp_attr.h>

// ---- "czarna skrzynka": przetrwa restart po awarii (pamięć RTC bez inicjalizacji)
RTC_NOINIT_ATTR static uint32_t bb_magic, bb_stage, bb_stack_min, bb_heap_min;
static volatile uint32_t stage_since = 0;
#define BB_MAGIC 0x5B0071E5
static const char *STAGES[] = {"bezczynność", "odświeżanie tokenu", "pobieranie stanu", "analiza odpowiedzi",
                               "aktualizacja ekranu", "pobieranie okładki", "dekodowanie okładki",
                               "pokazywanie okładki", "polecenie", "logowanie",
                               "zawieszony ekran", "zawieszone połączenie Spotify"};
static const char *STAGES_EN[] = {"idle", "token refresh", "reading state", "parsing response",
                                  "updating screen", "downloading cover", "decoding cover",
                                  "showing cover", "command", "login",
                                  "screen hang", "Spotify connection hang"};
static void stage(uint32_t s) {
  stage_since = millis();   // strażnik mierzy czas jednej operacji, nie serii nieudanych prób
  bb_stage = s;
  uint32_t hf = esp_get_minimum_free_heap_size();
  if (!bb_heap_min || hf < bb_heap_min) bb_heap_min = hf;
  bb_magic = BB_MAGIC;
  UBaseType_t hw = uxTaskGetStackHighWaterMark(NULL);
  if (!bb_stack_min || hw < bb_stack_min) bb_stack_min = hw;
}
String spotify_crash_info() {
  if (bb_magic != BB_MAGIC || bb_stage >= sizeof(STAGES) / sizeof(STAGES[0])) return "";
  return String((g_lang ? STAGES_EN : STAGES)[bb_stage]) + T(", zapas stosu ", ", stack left ") + bb_stack_min + " B, min. RAM " + bb_heap_min + " B";
}

// strażnik: jak długo wątek Spotify tkwi w jednym etapie pracy (0 = bezczynny)
uint32_t spotify_busy_ms() { return bb_stage ? millis() - stage_since : 0; }
void spotify_mark_hang(uint32_t which) { bb_stage = which; bb_magic = BB_MAGIC; }

// Pakiet zaufanych certyfikatów CA wbudowany w ESP-IDF – weryfikacja HTTPS do Spotify
extern const uint8_t x509_crt_bundle_start[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t x509_crt_bundle_end[] asm("_binary_x509_crt_bundle_end");

static String sp_id, sp_secret, sp_refresh, sp_token;
static uint32_t token_until = 0;
static volatile bool need_auth = false, have_creds = false;
static QueueHandle_t q = nullptr;

static void diag(const char *fmt, ...) {
  char b[160];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof(b), fmt, ap);
  va_end(ap);
  Serial.printf("[spotify] %s\n", b);
}
static TaskHandle_t task = nullptr;
// NetworkClientSecure::stop() zeruje kontekst SSL razem z podpięciem pakietu CA (błąd w rdzeniu),
// przez co każde kolejne połączenie było odrzucane. reattach() przywraca samo podpięcie.
class TlsClient : public NetworkClientSecure {
public:
  void reattach() { attach_ssl_certificate_bundle(sslclient.get(), true); }
};
static TlsClient *tls = nullptr;

// ostatni znany stan
static bool st_playing = false;
static bool art_aborted = false;
static String pend_url;      // okładka pokazana, czeka na zapis do flasha
static uint32_t pend_col = 0;
#define FLASH_IDLE_MS 3000   // zapis/prefetch okładek dopiero po 3 s bez dotyku
static String cur_uri;               // aktualny utwór
static String cur_album, cur_artist; // album i (pierwszy) wykonawca bieżącego utworu
static String cur_ctx, cur_label;    // kontekst odtwarzania (playlista) i "tytuł – wykonawca"
static String cur_title_s;           // tytuł jak na ekranie (do podglądu następnego utworu)
static uint32_t cur_pos = 0xFFFFFFFF;
// pamięć list dla strony ustawień (budzik): "nazwa\turi\n…"
static SemaphoreHandle_t cache_mux = nullptr;
static String pl_cache, dev_cache;
static void set_cache(String &dst, const String &v) {
  if (cache_mux && xSemaphoreTake(cache_mux, pdMS_TO_TICKS(500))) { dst = v; xSemaphoreGive(cache_mux); }
}
static String get_cache(String &src) {
  String o;
  if (cache_mux && xSemaphoreTake(cache_mux, pdMS_TO_TICKS(500))) { o = src; xSemaphoreGive(cache_mux); }
  return o;
}
String spotify_playlists_cache() { return get_cache(pl_cache); }
String spotify_devices_cache() { return get_cache(dev_cache); }
// budzik
static String alarm_uri, alarm_dev;
static int alarm_vol = 10;
void spotify_alarm(const char *uri, const char *dev, int start_vol) {
  alarm_uri = uri;
  alarm_dev = dev;
  alarm_vol = start_vol;
  spotify_cmd("alarm");
}
static int cur_liked = -1;           // -1 nieznane/odcinek, 0/1
static volatile bool missing_scopes = false;
bool spotify_missing_scopes() { return missing_scopes; }
static uint32_t art_r, art_g, art_b, art_n;   // średni kolor okładki
static volatile uint32_t last_ok_ms = 0;   // ostatni udany odczyt stanu ze Spotify
static volatile bool standby = false;
void spotify_set_standby(bool on) {
  bool wake = standby && !on;
  standby = on;
  if (wake && q) { char e[64] = ""; xQueueSend(q, e, 0); }   // obudź wątek – od razu odśwież stan
}
bool spotify_is_playing() { return st_playing; }
bool spotify_online() { return last_ok_ms && millis() - last_ok_ms < (standby ? 45000u : 15000u); }
static char vol_last[64];
static String art_url;
static uint32_t art_id = 0;

bool spotify_has_creds() { return have_creds; }
bool spotify_needs_auth() { return need_auth; }

void spotify_cmd(const char *cmd) {
  if (!q) return;
  char b[64] = {0};
  strncpy(b, cmd, sizeof(b) - 1);
  xQueueSend(q, b, 0);
}

static void load_creds() {
  Preferences p;
  p.begin("sp", true);
  sp_id = p.getString("id", "");
  sp_secret = p.getString("secret", "");
  sp_refresh = p.getString("refresh", "");
  // zapamiętany, wciąż ważny klucz dostępu – po restarcie bez łączenia z serwerem logowania (szybszy start)
  uint32_t exp = p.getULong("atexp", 0);
  time_t now = time(NULL);
  if (now > 1700000000 && exp > (uint32_t)now + 60) {
    sp_token = p.getString("at", "");
    token_until = millis() + (exp - (uint32_t)now) * 1000UL;
    missing_scopes = p.getBool("atms", false);
  }
  p.end();
  have_creds = sp_id.length() && sp_secret.length() && sp_refresh.length();
}

static void save_refresh(const String &r) {
  Preferences p;
  p.begin("sp", false);
  p.putString("refresh", r);
  p.end();
}

// ------------------------------------------------------------------ HTTP

static String cur_host;   // host, z którym trzymamy otwarte połączenie (keep-alive)

static void tls_reset() {
  if (tls) tls->stop();
  cur_host = "";
}

static void tls_prepare() { tls->reattach(); }

static int request_once(HTTPClient &http, const char *method, const String &url, const String &body,
                        const char *ctype, bool auth_basic) {
  // Jedno trwałe połączenie (keep-alive) zamiast nowego przy każdym kliknięciu – nowe połączenia
  // są wolne, a zamknięte gniazda zostają na chwilę zajęte i po kilku kliknięciach ich brakowało.
  int hs = url.indexOf("://") + 3;
  String host = url.substring(hs, url.indexOf('/', hs));
  if (host != cur_host) {   // HTTPClient użyłby otwartego połączenia nawet do innego hosta
    tls_reset();
    cur_host = host;
  }
  tls_prepare();
  if (!http.begin(*tls, url)) return -100;
  http.setTimeout(6000);
  http.useHTTP10(false);
  http.setReuse(true);
  static const char *hdrs[] = {"Transfer-Encoding"};
  http.collectHeaders(hdrs, 1);
  if (auth_basic) {
    http.addHeader("Authorization", "Basic " + base64::encode(sp_id + ":" + sp_secret));
  } else if (host.endsWith("spotify.com")) {   // token tylko dla Spotify, nigdy dla innych serwerów (pogoda)
    http.addHeader("Authorization", "Bearer " + sp_token);
  }
  if (ctype) http.addHeader("Content-Type", ctype);
  // HTTPClient nie wysyła Content-Length przy pustym body, a Spotify odrzuca wtedy PUT/POST (411)
  if (!body.length() && strcmp(method, "GET") != 0) http.addHeader("Content-Length", "0");
  return http.sendRequest(method, body);
}

// Spotify zamyka bezczynne połączenia – przy błędzie połączenia spróbuj jeszcze raz na świeżym TLS
static int request(HTTPClient &http, const char *method, const String &url, const String &body = "",
                   const char *ctype = nullptr, bool auth_basic = false) {
  int code = request_once(http, method, url, body, ctype, auth_basic);
  if (code < 0) {
    diag("%s %s: blad %d (%s), RAM wolne %u, najwiekszy blok %u", method, url.c_str() + 8, code,
         HTTPClient::errorToString(code).c_str(), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    for (int attempt = 0; attempt < 1 && code < 0; attempt++) {
      http.end();
      tls_reset();
      delay(attempt ? 600 : 80);
      code = request_once(http, method, url, body, ctype, auth_basic);
    }
  }
  return code;
}

// ------------------------------------------------------------------ odczyt odpowiedzi (strumieniowo, bez buforów)

static int rd_byte(uint32_t &last) {
  for (;;) {
    if (tls->available() > 0) { int c = tls->read(); if (c >= 0) { last = millis(); return c; } }
    if (!tls->connected() || millis() - last > 4000) return -1;
    delay(2);
  }
}

// Strumień z body odpowiedzi (Content-Length albo "chunked") – do parsowania dużych JSON-ów
// bez trzymania całości w RAM (np. lista playlist ma kilkadziesiąt KB).
class BodyStream : public Stream {
  int remaining;   // bajty do końca (kawałka przy chunked); -1 = do zamknięcia
  bool chunked, first = true, done;
  int pk = -1;
  uint32_t last;
  int next() {
    if (done) return -1;
    if (chunked && remaining == 0) {
      if (!first) { rd_byte(last); rd_byte(last); }   // \r\n po poprzednim kawałku
      first = false;
      char line[16];
      int li = 0, c;
      while ((c = rd_byte(last)) >= 0 && c != '\n') if (c != '\r' && li < 15) line[li++] = c;
      line[li] = 0;
      remaining = c < 0 ? 0 : (int)strtol(line, NULL, 16);
      if (remaining <= 0) { if (c >= 0) while ((c = rd_byte(last)) >= 0 && c != '\n') {} done = true; return -1; }
    }
    if (!chunked && remaining == 0) { done = true; return -1; }
    int c = rd_byte(last);
    if (c < 0) { done = true; tls_reset(); return -1; }
    if (remaining > 0) remaining--;
    return c;
  }
public:
  BodyStream(HTTPClient &h, int code) {
    last = millis();
    chunked = h.header("Transfer-Encoding").equalsIgnoreCase("chunked");
    int len = h.getSize();
    done = code == 204 || code == 304 || len == 0;
    remaining = chunked ? 0 : len;
  }
  int read() override { if (pk >= 0) { int c = pk; pk = -1; return c; } return next(); }
  int peek() override { if (pk < 0) pk = next(); return pk; }
  int available() override { return done && pk < 0 ? 0 : 1; }
  size_t readBytes(char *b, size_t n) override {
    size_t i = 0;
    while (i < n) { int c = read(); if (c < 0) break; b[i++] = (char)c; }
    return i;
  }
  size_t write(uint8_t) override { return 0; }
  void drain() { while (next() >= 0) {} }
};

static char err_txt[128];   // początek odpowiedzi z błędem (do komunikatów)

// doczytuje odpowiedź do końca (połączenie zostaje czyste); zapamiętuje jej początek w err_txt
static void skip_body(HTTPClient &http, int code) {
  BodyStream bs(http, code);
  size_t n = bs.readBytes(err_txt, sizeof(err_txt) - 1);
  err_txt[n] = 0;
  bs.drain();
}

// parsuje JSON prosto ze strumienia (z filtrem albo bez) i doczytuje resztę
static bool parse_body(HTTPClient &http, int code, JsonDocument &doc, JsonDocument *filter = nullptr) {
  BodyStream bs(http, code);
  DeserializationError e = filter ? deserializeJson(doc, bs, DeserializationOption::Filter(*filter))
                                  : deserializeJson(doc, bs);
  bs.drain();
  if (e) diag("JSON: %s", e.c_str());
  return !e;
}

static void token_save(uint32_t valid_s) {
  time_t now = time(NULL);
  if (now < 1700000000) return;   // bez aktualnej godziny nie da się zapisać terminu ważności
  Preferences p;
  p.begin("sp", false);
  p.putString("at", sp_token);
  p.putULong("atexp", (uint32_t)now + valid_s);
  p.putBool("atms", missing_scopes);
  p.end();
}

static bool refresh_token() {
  stage(1);
  HTTPClient http;
  int code = request(http, "POST", "https://accounts.spotify.com/api/token",
                     "grant_type=refresh_token&refresh_token=" + sp_refresh,
                     "application/x-www-form-urlencoded", true);
  if (code != 200) {
    if (code > 0) skip_body(http, code);
    String err = code > 0 ? String(err_txt) : String(code);
    http.end();
    tls_reset();
    diag("odswiezenie tokenu: %d %s", code, err.substring(0, 100).c_str());
    if (code == 400 || code == 401) need_auth = true;   // invalid_grant – trzeba zalogować ponownie
    return false;
  }
  JsonDocument doc;
  parse_body(http, code, doc);
  http.end();
  sp_token = doc["access_token"] | "";
  token_until = millis() + ((doc["expires_in"] | 3600) - 120) * 1000UL;
  const char *sc = doc["scope"] | "";
  if (sc[0]) missing_scopes = !strstr(sc, "user-library-modify") || !strstr(sc, "user-read-recently-played") || !strstr(sc, "playlist-modify-private");
  token_save((doc["expires_in"] | 3600) - 120);
  const char *nr = doc["refresh_token"] | "";
  if (nr[0] && sp_refresh != nr) {
    sp_refresh = nr;
    save_refresh(sp_refresh);
  }
  need_auth = false;
  diag("token OK, RAM wolne %u, najwiekszy blok %u", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  return sp_token.length() > 0;
}

// ------------------------------------------------------------------ okładka (JPEG -> 128x128 RGB565)

struct JpgIn {
  int left;
  bool failed;
  bool aborted;
  Client *cli;   // połączenie, z którego czytamy obrazek (zwykłe HTTP albo TLS)
};
static int art_w = 0, art_h = 0;   // rozmiar obrazka po skalowaniu w dekoderze
static uint16_t *art_dst = nullptr;   // dokąd dekodować: bufor ekranu albo tymczasowy (wczesne pobieranie)

static UINT jpg_in(JDEC *jd, BYTE *buf, UINT n) {
  JpgIn *in = (JpgIn *)jd->device;
  if (in->left >= 0 && (int)n > in->left) n = in->left;
  UINT got = 0;
  uint8_t tmp[64];
  uint32_t last = millis();
  while (got < n) {
    if (uxQueueMessagesWaiting(q) > 0) { in->failed = true; in->aborted = true; break; }   // nowe polecenie – przerwij okładkę
    int av = in->cli->available();
    if (av <= 0) {
      if (!in->cli->connected() || millis() - last > 5000) { in->failed = true; break; }
      delay(2);
      continue;
    }
    size_t want = min((size_t)av, (size_t)(n - got));
    int r = buf ? in->cli->read(buf + got, want) : in->cli->read(tmp, min(want, sizeof(tmp)));
    if (r > 0) { got += r; last = millis(); }
  }
  if (in->left >= 0) in->left -= got;
  return got;
}

static UINT jpg_out(JDEC *jd, void *bitmap, JRECT *r) {
  uint8_t *rgb = (uint8_t *)bitmap;
  uint16_t *dst = art_dst;
  int W = art_w, H = art_h;
  for (int y = r->top; y <= r->bottom; y++) {
    int dy = y * MUSIC_ART_SIZE / H;
    for (int x = r->left; x <= r->right; x++) {
      int dx = x * MUSIC_ART_SIZE / W;
      uint8_t R = rgb[0], G = rgb[1], B = rgb[2];
      rgb += 3;
      if (dx < MUSIC_ART_SIZE && dy < MUSIC_ART_SIZE)
        dst[dy * MUSIC_ART_SIZE + dx] = ((R >> 3) << 11) | ((G >> 2) << 5) | (B >> 3);
      if (((x | y) & 7) == 0) { art_r += R; art_g += G; art_b += B; art_n++; }
    }
  }
  return 1;
}

// dekodowanie okładki prosto ze strumienia; skala dekodera: 300 px -> 150 px (4× mniej pracy), potem dopasowanie do 144
// prefetch = true: dekoduj do bufora tymczasowego i tylko zapisz do pamięci flash (okładka następnego utworu)
static void decode_art(HTTPClient &http, Client &cli, uint32_t id, const String &url, bool prefetch = false) {
    // wczesne pobieranie tylko przy dużym zapasie RAM (41 KB bufora + margines dla ekranu i połączeń)
    if (prefetch && (ESP.getFreeHeap() < 90000 || ESP.getMaxAllocHeap() < MUSIC_ART_SIZE * MUSIC_ART_SIZE * 2 + 8000)) {
      static uint32_t warned = 0;
      if (!warned || millis() - warned > 600000) { warned = millis(); diag("okladka z wyprzedzeniem: za malo RAM (%u / %u B)", ESP.getFreeHeap(), ESP.getMaxAllocHeap()); }
      return;
    }
    uint16_t *tmp = prefetch ? (uint16_t *)malloc(MUSIC_ART_SIZE * MUSIC_ART_SIZE * 2) : nullptr;
    if (prefetch && !tmp) return;   // za mało RAM – pobierze się zwyczajnie przy zmianie utworu
    art_dst = prefetch ? tmp : (uint16_t *)music_art_buffer();
    void *pool = malloc(4096);
    if (!pool) {
      diag("okladka: brak pamieci");
    } else {
      JDEC jd;
      JpgIn in = {http.getSize(), false, false, &cli};
      art_r = art_g = art_b = art_n = 0;
      if (!prefetch) music_art_begin(url.c_str());
      stage(6);
      JRESULT r = jd_prepare(&jd, jpg_in, pool, 4096, &in);
      if (r == JDR_OK) {
        int sc = 0;
        while (sc < 3 && (jd.width >> (sc + 1)) >= MUSIC_ART_SIZE && (jd.height >> (sc + 1)) >= MUSIC_ART_SIZE) sc++;
        art_w = jd.width >> sc;
        art_h = jd.height >> sc;
        r = jd_decomp(&jd, jpg_out, sc);
        if (r == JDR_PAR && sc) {   // dekoder bez skalowania – pełny rozmiar (strumień jeszcze nieczytany)
          art_w = jd.width;
          art_h = jd.height;
          r = jd_decomp(&jd, jpg_out, 0);
        }
      }
      if (r == JDR_OK) {
        stage(7);
        uint32_t n = art_n ? art_n : 1;
        uint32_t col = ((art_r / n) << 16) | ((art_g / n) << 8) | (art_b / n);
        if (!prefetch) {
          music_art_commit(id, col, url.c_str());
          pend_url = url; pend_col = col;   // zapis do flasha później – gdy nikt nie dotyka pilota (kasowanie flasha zatrzymuje ekran)
        } else {
          art_cache_put(url.c_str(), art_dst, col);   // prefetch i tak rusza tylko w bezczynności
        }
      } else if (in.aborted) {
        if (!prefetch) art_aborted = true;   // ponowimy, gdy użytkownik przestanie klikać
      } else if (!prefetch) {
        diag("okladka: dekoder %d%s", (int)r, in.failed ? " (urwane polaczenie)" : (r == JDR_FMT3 ? " (format progresywny)" : ""));
        music_note(in.failed ? T("Okładka: urwane połączenie", "Cover: connection lost") : T("Okładka: nieobsługiwany format", "Cover: unsupported format"));
      }
      free(pool);
    }
    free(tmp);
}

static int8_t art_plain = -1;   // -1 nie sprawdzono, 1 serwer okładek działa po zwykłym HTTP, 0 tylko HTTPS
static uint32_t art_plain_t = 0;   // kiedy uznaliśmy, że HTTP nie działa – po 30 min spróbuj znowu
static void fetch_art(const String &url, uint32_t id) {
  stage(5);
  // 1) szybko: zwykłe HTTP – bez zrywania szyfrowanego połączenia ze Spotify i bez dwóch nowych "uścisków" TLS
  if (art_plain == 0 && millis() - art_plain_t > 30 * 60000UL) art_plain = -1;
  if (art_plain != 0 && url.startsWith("https://i.scdn.co/")) {
    WiFiClient plain;
    HTTPClient http;
    http.useHTTP10(true);
    http.setReuse(false);
    int code = -1;
    if (http.begin(plain, "http://" + url.substring(8))) {
      http.setTimeout(5000);
      code = http.GET();
    }
    if (code == 200) {
      art_plain = 1;
      decode_art(http, plain, id, url);
      http.end();
      return;
    }
    http.end();
    if (code > 0) {   // serwer odmówił / przekierował – na razie tylko HTTPS (chwilowy brak odpowiedzi tego nie wyłącza)
      diag("okladka: HTTP niedostepne (%d), uzywam HTTPS", code);
      art_plain = 0;
      art_plain_t = millis();
    }
  }
  // 2) HTTPS: zwolnij połączenie z API – drugiego TLS nie zmieścimy w RAM
  tls_reset();
  HTTPClient http;
  http.useHTTP10(true);  // bez "chunked" – dekodujemy prosto ze strumienia
  tls_prepare();
  if (!http.begin(*tls, url)) return;
  http.setTimeout(6000);
  int code = http.GET();
  if (code == 200) decode_art(http, *tls, id, url);
  else diag("okladka: HTTP %d", code);
  http.end();
  tls_reset();
}

// ------------------------------------------------------------------ odczyt stanu

static void clean_field(String &s) {
  s.replace("\t", " ");
  s.replace("\n", " ");
  if (s.length() > 120) s = s.substring(0, 120);
}

static int check_liked(const String &uri);
static void fetch_own_playlists();
static bool next_preview();
static uint32_t track_wait_until = 0;   // po zmianie utworu: szybkie dopytywanie
static String track_wait_from;
static void skip_observe(const String &uri, const String &ctx, uint32_t pos, uint32_t dur, bool playing, const String &label);
static volatile bool skips_dirty = false;   // zapis do NVS dopiero w bezczynności (kasowanie flasha zatrzymuje ekran)
static uint32_t sk_ignore_until = 0;       // po naszych "poprzedni"/"graj X" zmiana utworu to nie pominięcie
static void skip_list();
static bool skip_load();
static void skip_save();
#define SK_N 24
struct SkipEnt { char tr[23]; char pl[23]; uint8_t n; char name[60]; };
static SkipEnt *skips = nullptr;

static int poll() {
  stage(2);
  HTTPClient http;
  int code = request(http, "GET", "https://api.spotify.com/v1/me/player?additional_types=episode");
  if (code == 204) {
    http.end();
    last_ok_ms = millis();
    st_playing = false;
    cur_uri = "";
    cur_album = "";
    cur_artist = "";
    cur_liked = -1;
    music_set_state("0\t0\t0\t-1\t\t\tSpotify\t0\t0\t0\t-1");
    return code;
  }
  if (code != 200) {
    if (code > 0) skip_body(http, code);
    http.end();
    if (code < 0) tls_reset();
    return code;
  }
  JsonDocument filter;
  filter["is_playing"] = true;
  filter["shuffle_state"] = true;
  filter["repeat_state"] = true;
  filter["item"]["uri"] = true;
  filter["item"]["album"]["uri"] = true;
  filter["item"]["album"]["name"] = true;
  filter["item"]["artists"][0]["uri"] = true;
  filter["progress_ms"] = true;
  filter["context"]["uri"] = true;
  filter["device"]["name"] = true;
  filter["device"]["volume_percent"] = true;
  filter["device"]["supports_volume"] = true;
  filter["item"]["type"] = true;
  filter["item"]["name"] = true;
  filter["item"]["duration_ms"] = true;
  filter["item"]["artists"][0]["name"] = true;
  filter["item"]["album"]["images"][0]["url"] = true;
  filter["item"]["album"]["images"][0]["width"] = true;
  filter["item"]["show"]["name"] = true;
  filter["item"]["images"][0]["url"] = true;
  filter["item"]["images"][0]["width"] = true;
  JsonDocument doc;
  bool ok = parse_body(http, code, doc, &filter);
  stage(3);
  http.end();
  if (!ok) return -2;

  st_playing = doc["is_playing"] | false;
  JsonObject item = doc["item"];
  String title = item["name"] | "";
  String artist;
  JsonArray images;
  if (String(item["type"] | "") == "episode") {
    artist = item["show"]["name"] | "";
    images = item["images"];
  } else {
    JsonArray arts = item["artists"];
    for (JsonObject a : arts) {
      if (artist.length()) artist += ", ";
      artist += a["name"] | "";
    }
    images = item["album"]["images"];
  }
  String dev = doc["device"]["name"] | "";
  int vol = doc["device"]["volume_percent"] | -1;
  if (!(doc["device"]["supports_volume"] | true)) vol = -1;
  clean_field(title);
  clean_field(artist);
  clean_field(dev);

  // najmniejsza okładka >= 128 px
  String url;
  int best = 100000;
  for (JsonObject im : images) {
    int w = im["width"] | 0;
    if (w >= MUSIC_ART_SIZE && w < best) { best = w; url = im["url"] | ""; }
  }
  if (!url.length() && images.size()) url = images[0]["url"] | "";
  if (url != art_url) {
    art_url = url;
    art_id = url.length() ? (art_id % 99999) + 1 : 0;
  }

  String uri = item["uri"] | "";
  cur_ctx = doc["context"]["uri"] | "";
  cur_pos = doc["progress_ms"] | 0UL;
  skip_observe(uri, cur_ctx, cur_pos, item["duration_ms"] | 0UL, st_playing, title + (artist.length() ? " – " + artist : String("")));
  cur_album = item["album"]["uri"] | "";
  cur_artist = item["artists"][0]["uri"] | "";
  String album = item["album"]["name"] | "";
  clean_field(album);
  const char *rp = doc["repeat_state"] | "off";
  int rep = !strcmp(rp, "track") ? 2 : !strcmp(rp, "context") ? 1 : 0;
  bool shuf = doc["shuffle_state"] | false;
  if (uri != cur_uri) {   // nowy utwór – sprawdź, czy jest w Polubionych
    cur_uri = uri;
    cur_liked = uri.startsWith("spotify:track:") ? check_liked(uri) : -1;
    if (cur_liked == -2) { cur_liked = -1; cur_uri = ""; }
  }

  cur_label = title + (artist.length() ? " – " + artist : String(""));
  char st[560];
  snprintf(st, sizeof(st), "%d\t%lu\t%lu\t%d\t%s\t%s\t%s%s\t%lu\t%d", st_playing ? 1 : 0,
           (unsigned long)(doc["progress_ms"] | 0UL), (unsigned long)(item["duration_ms"] | 0UL), vol,
           title.c_str(), artist.c_str(), dev.length() ? "Spotify · " : "Spotify", dev.c_str(),
           (unsigned long)art_id, shuf ? 1 : 0);
  snprintf(st + strlen(st), sizeof(st) - strlen(st), "\t%d\t%d\t%s\t%s", rep, cur_liked, album.c_str(), art_url.c_str());
  cur_title_s = title;
  last_ok_ms = millis();
  stage(4);
  music_set_state(st);
  stage(0);
  return 200;
}

// ------------------------------------------------------------------ polecenia

static int simple(const char *method, const String &path) {
  HTTPClient http;
  int code = request(http, method, "https://api.spotify.com/v1/me/player" + path, "");
  if (code > 0) skip_body(http, code);   // doczytaj, żeby połączenie zostało czyste
  http.end();
  if (code < 0) tls_reset();
  return code;
}

static String first_device_id() {
  HTTPClient http;
  int dc = request(http, "GET", "https://api.spotify.com/v1/me/player/devices");
  String id;
  if (dc == 200) {
    JsonDocument f, d;
    f["devices"][0]["id"] = true;
    parse_body(http, dc, d, &f);
    id = d["devices"][0]["id"] | "";
  } else if (dc > 0) {
    skip_body(http, dc);
  }
  http.end();
  if (dc < 0) tls_reset();
  return id;
}

static int play_json(const String &path, const String &json) {
  HTTPClient http;
  int code = request(http, "PUT", "https://api.spotify.com/v1/me/player" + path, json, "application/json");
  if (code > 0) skip_body(http, code);
  http.end();
  if (code < 0) tls_reset();
  return code;
}

static int play_body(const String &body) {   // PUT /play; gdy brak aktywnego urządzenia – obudź pierwsze dostępne
  int code = play_json("/play", body);
  if (code == 404) {
    String id = first_device_id();
    if (id.length()) code = play_json("/play?device_id=" + id, body);
  }
  return code;
}

static String enc_uri(const String &u) { String o = u; o.replace(":", "%3A"); return o; }

static int api(const char *method, const String &path) {   // dowolne polecenie bez treści odpowiedzi
  HTTPClient http;
  int code = request(http, method, "https://api.spotify.com/v1" + path, "");
  if (code > 0) skip_body(http, code);
  http.end();
  if (code < 0) tls_reset();
  return code;
}

// czy utwór jest w Polubionych (od 2026: /me/library/contains?uris=…, odpowiedź [true])
static int check_liked(const String &uri) {
  int code = api("GET", "/me/library/contains?uris=" + enc_uri(uri));
  if (code < 0) return -2;   // błąd sieci – spróbuj przy następnym odczycie
  if (code != 200) return -1;
  return strstr(err_txt, "true") ? 1 : 0;
}

// urządzenia Spotify Connect -> ekran "Urządzenia"
static void clean_field(String &s);
static void fetch_devices() {
  HTTPClient http;
  int code = request(http, "GET", "https://api.spotify.com/v1/me/player/devices");
  if (code != 200) {
    if (code > 0) skip_body(http, code);
    http.end();
    if (code < 0) tls_reset();
    music_dev_error(T("Nie udało się pobrać urządzeń", "Could not load devices"));
    return;
  }
  JsonDocument f, d;
  f["devices"][0]["id"] = true;
  f["devices"][0]["name"] = true;
  f["devices"][0]["type"] = true;
  f["devices"][0]["is_active"] = true;
  parse_body(http, code, d, &f);
  http.end();
  music_dev_begin();
  int n = 0;
  String cache;
  for (JsonObject v : d["devices"].as<JsonArray>()) {
    const char *id = v["id"] | "";
    if (!id[0]) continue;
    String nm = v["name"] | "?";
    clean_field(nm);
    cache += nm + "\t" + id + "\n";
    music_dev_add(v["name"] | "?", id, v["type"] | "", v["is_active"] | false);
    n++;
  }
  music_dev_end(n);
  set_cache(dev_cache, cache);
}

// lista utworów z JSON-a (ostatnio słuchane / kolejka) -> ekran listy
static void add_track_item(JsonObject t, bool playable) {
  String artist;
  if (t["artists"].is<JsonArray>()) {
    JsonArray arts = t["artists"];
    for (JsonObject a : arts) { if (artist.length()) artist += ", "; artist += a["name"] | ""; }
  } else {
    artist = t["show"]["name"] | "";
  }
  music_item_add(t["name"] | "?", artist.c_str(), t["uri"] | "", playable);
}

static void fetch_recent() {
  HTTPClient http;
  int code = request(http, "GET", "https://api.spotify.com/v1/me/player/recently-played?limit=25");
  if (code != 200) {
    if (code > 0) skip_body(http, code);
    http.end();
    if (code < 0) tls_reset();
    music_items_error(code == 401 || code == 403 ? T("Brak uprawnień do historii – zaloguj się ponownie na stronie ustawień", "No permission for history – log in again on the settings page")
                                                 : T("Nie udało się pobrać historii", "Could not load history"));
    return;
  }
  JsonDocument f, d;
  f["items"][0]["track"]["name"] = true;
  f["items"][0]["track"]["uri"] = true;
  f["items"][0]["track"]["artists"][0]["name"] = true;
  parse_body(http, code, d, &f);
  http.end();
  music_items_begin();
  String seen;   // bez powtórzeń tego samego utworu
  for (JsonObject it : d["items"].as<JsonArray>()) {
    JsonObject t = it["track"];
    String u = t["uri"] | "";
    if (!u.length() || seen.indexOf(u) >= 0) continue;
    if (seen.length() < 1200) seen += u;
    add_track_item(t, true);
  }
  music_items_end(T("Historia jest pusta", "History is empty"));
}

static void fetch_queue() {
  HTTPClient http;
  int code = request(http, "GET", "https://api.spotify.com/v1/me/player/queue");
  if (code != 200) {
    if (code > 0) skip_body(http, code);
    http.end();
    if (code < 0) tls_reset();
    music_items_error(T("Nie udało się pobrać kolejki", "Could not load the queue"));
    return;
  }
  JsonDocument f, d;
  for (const char *k : {"name", "uri"}) f["queue"][0][k] = true;
  f["queue"][0]["artists"][0]["name"] = true;
  f["queue"][0]["show"]["name"] = true;
  parse_body(http, code, d, &f);
  http.end();
  music_items_begin();
  int n = 0;
  for (JsonObject t : d["queue"].as<JsonArray>()) {
    if (++n > 20) break;
    add_track_item(t, false);
  }
  music_items_end(T("Kolejka jest pusta", "Queue is empty"));
}

// ---- Polubione utwory
static String user_id;
static String liked_uri[30];
static int liked_off = -1, liked_n = 0;

static String fetch_user_id() {
  HTTPClient http;
  int code = request(http, "GET", "https://api.spotify.com/v1/me");
  String id;
  if (code == 200) {
    JsonDocument f, d;
    f["id"] = true;
    parse_body(http, code, d, &f);
    id = d["id"] | "";
  } else if (code > 0) {
    skip_body(http, code);
  }
  http.end();
  if (code < 0) tls_reset();
  return id;
}

static int liked_total() {
  HTTPClient http;
  int code = request(http, "GET", "https://api.spotify.com/v1/me/tracks?limit=1");
  int total = -1;
  if (code == 200) {
    JsonDocument f, d;
    f["total"] = true;
    BodyStream bs(http, code);
    if (!deserializeJson(d, bs, DeserializationOption::Filter(f))) total = d["total"] | -1;
    bs.drain();
  } else if (code > 0) {
    skip_body(http, code);
  }
  http.end();
  if (code < 0) tls_reset();
  return total;
}

// adresy utworów jednej strony polubionych (zapas, gdy Spotify nie przyjmie kontekstu "collection")
static bool load_liked_uris(int offset) {
  HTTPClient http;
  int code = request(http, "GET", "https://api.spotify.com/v1/me/tracks?limit=30&offset=" + String(offset));
  if (code != 200) {
    if (code > 0) skip_body(http, code);
    http.end();
    if (code < 0) tls_reset();
    return false;
  }
  JsonDocument f, d;
  f["items"][0]["track"]["uri"] = true;
  f["items"][0]["item"]["uri"] = true;
  BodyStream bs(http, code);
  DeserializationError e = deserializeJson(d, bs, DeserializationOption::Filter(f));
  bs.drain();
  http.end();
  if (e) return false;
  liked_off = offset;
  liked_n = 0;
  for (JsonObject it : d["items"].as<JsonArray>()) {
    const char *u = it["track"]["uri"] | (it["item"]["uri"] | "");
    if (u[0] && liked_n < 30) liked_uri[liked_n++] = u;
  }
  return liked_n > 0;
}

static int play_liked(int pos) {
  if (!user_id.length()) user_id = fetch_user_id();
  int code = -1;
  if (user_id.length()) {
    code = play_body("{\"context_uri\":\"spotify:user:" + user_id + ":collection\",\"offset\":{\"position\":" + pos + "}}");
    if ((code >= 200 && code < 300) || code == 401 || code == 429 || code < 0) return code;
  }
  // zapas: lista adresów utworów z tej strony
  int page = pos / 30 * 30;
  if (liked_off != page && !load_liked_uris(page)) return code;
  String body = "{\"uris\":[";
  for (int i = 0; i < liked_n; i++) body += (i ? ",\"" : "\"") + liked_uri[i] + "\"";
  body += "],\"offset\":{\"position\":" + String(pos - liked_off < liked_n ? pos - liked_off : 0) + "}}";
  return play_body(body);
}

// lista playlist użytkownika -> ekran Playlisty
static void fetch_playlists() {
  HTTPClient http;
  int code = request(http, "GET", "https://api.spotify.com/v1/me/playlists?limit=40");
  if (code != 200) {
    if (code > 0) skip_body(http, code);
    http.end();
    if (code < 0) tls_reset();
    diag("playlisty: HTTP %d", code);
    music_pl_error(code == 401 || code == 403 ? T("Brak uprawnień – zaloguj się ponownie (Menu → Ustawienia → Kod QR)", "No permission – log in again (Menu → Settings → QR code)")
                                              : T("Nie udało się pobrać playlist", "Could not load playlists"));
    return;
  }
  JsonDocument filter;
  filter["items"][0]["name"] = true;
  filter["items"][0]["uri"] = true;
  filter["items"][0]["tracks"]["total"] = true;
  filter["items"][0]["items"]["total"] = true;
  JsonDocument doc;
  BodyStream bs(http, code);
  DeserializationError e = deserializeJson(doc, bs, DeserializationOption::Filter(filter));
  bs.drain();
  http.end();
  if (e) {
    diag("playlisty JSON: %s", e.c_str());
    music_pl_error(T("Nie udało się odczytać playlist", "Could not read playlists"));
    return;
  }
  music_pl_begin();
  int n = 0;
  int lt = liked_total();   // na górze listy: Polubione utwory
  if (lt != 0) { music_pl_add(T("Polubione utwory", "Liked Songs"), "liked", lt); n++; }
  String cache = "Polubione utwory\tliked\n";
  for (JsonObject it : doc["items"].as<JsonArray>()) {
    const char *name = it["name"] | "";
    const char *uri = it["uri"] | "";
    if (!uri[0]) continue;
    String nm = name;
    clean_field(nm);
    if (cache.length() < 3500) cache += nm + "\t" + uri + "\n";
    int total = it["tracks"]["total"] | (it["items"]["total"] | -1);
    music_pl_add(name, uri, total);
    n++;
  }
  music_pl_end(n);
  set_cache(pl_cache, cache);
}

// utwory playlisty (od 2026: /playlists/{id}/items, pole "item" zamiast "track")
static void fetch_tracks(int offset, const String &pl_uri) {
  bool liked = pl_uri == "liked";
  String id = pl_uri.substring(pl_uri.lastIndexOf(':') + 1);
  HTTPClient http;
  String url = liked ? "https://api.spotify.com/v1/me/tracks?limit=30&offset=" + String(offset)
                     : "https://api.spotify.com/v1/playlists/" + id + "/items?limit=30&offset=" + String(offset) +
                           "&additional_types=track,episode";
  int code = request(http, "GET", url);
  if (code != 200) {
    if (code > 0) skip_body(http, code);
    http.end();
    if (code < 0) tls_reset();
    diag("utwory playlisty: HTTP %d", code);
    if (liked && (code == 401 || code == 403)) {
      music_tr_error(T("Brak uprawnień do polubionych – zaloguj się ponownie (Menu → Ustawienia → Kod QR).", "No permission for liked songs – log in again (Menu → Settings → QR code)."));
      return;
    }
    music_tr_error(code == 403 ? T("Spotify pokazuje utwory tylko z Twoich własnych playlist. Tę możesz włączyć w całości przyciskiem powyżej.", "Spotify only lists tracks of your own playlists. You can still play this one with the button above.")
                               : code == 401 ? T("Brak uprawnień – zaloguj się ponownie", "No permission – log in again") : T("Nie udało się pobrać utworów", "Could not load tracks"));
    return;
  }
  JsonDocument filter;
  filter["total"] = true;
  for (const char *k : {"item", "track"}) {
    filter["items"][0][k]["name"] = true;
    filter["items"][0][k]["artists"][0]["name"] = true;
    filter["items"][0][k]["show"]["name"] = true;
    filter["items"][0][k]["uri"] = true;
  }
  JsonDocument doc;
  BodyStream bs(http, code);
  DeserializationError e = deserializeJson(doc, bs, DeserializationOption::Filter(filter));
  bs.drain();
  http.end();
  if (e) { diag("utwory JSON: %s", e.c_str()); music_tr_error("Nie udało się odczytać utworów"); return; }
  int total = doc["total"] | 0;
  music_tr_begin(offset, total);
  int pos = offset;
  if (liked) { liked_off = offset; liked_n = 0; }
  for (JsonObject it : doc["items"].as<JsonArray>()) {
    JsonObject t = it["item"].is<JsonObject>() ? it["item"].as<JsonObject>() : it["track"].as<JsonObject>();
    String artist;
    if (t["artists"].is<JsonArray>()) {
      JsonArray arts = t["artists"];
      for (JsonObject a : arts) { if (artist.length()) artist += ", "; artist += a["name"] | ""; }
    } else {
      artist = t["show"]["name"] | "";
    }
    if (liked && liked_n < 30) liked_uri[liked_n++] = t["uri"] | "";
    music_tr_add(pos++, t["name"] | T("(niedostępny)", "(unavailable)"), artist.c_str(), t["uri"] | "");
  }
  music_tr_end();
}

static void do_cmd(const char *c) {
  static const char *const CHANGES[] = {"next", "prev", "pl:", "plpos:", "uri:", "album", "artist", "radio", "alarm", "xfer:"};
  for (const char *p : CHANGES)
    if (!strncmp(c, p, strlen(p))) {
      track_wait_from = cur_uri;
      track_wait_until = millis() + 4000;
      if (strcmp(c, "next")) sk_ignore_until = millis() + 6000;
      break;
    }
  // kilka gestów głośności pod rząd – wykonaj tylko ostatni
  if (!strncmp(c, "vol", 3)) {
    char nx[64];
    while (xQueuePeek(q, nx, 0) == pdTRUE && !strncmp(nx, "vol", 3)) { xQueueReceive(q, nx, 0); c = strcpy(vol_last, nx); }
  }
  stage(8);
  int code = 0;
  if (!strcmp(c, "toggle")) {
    code = simple("PUT", st_playing ? "/pause" : "/play");
    if (code == 403) {   // stan był nieaktualny (np. już gra) – spróbuj odwrotnie
      code = simple("PUT", st_playing ? "/play" : "/pause");
      if (code >= 200 && code < 300) st_playing = !st_playing;
    } else if (code >= 200 && code < 300) {
      st_playing = !st_playing;
    }
    if (code == 404 && !st_playing) {  // brak aktywnego urządzenia – obudź pierwsze dostępne
      String id = first_device_id();
      if (id.length()) code = simple("PUT", "/play?device_id=" + id);
    }
  } else if (!strcmp(c, "next")) {
    code = simple("POST", "/next");
  } else if (!strcmp(c, "prev")) {
    code = simple("POST", "/previous");
  } else if (!strncmp(c, "vol:", 4)) {
    code = simple("PUT", String("/volume?volume_percent=") + atoi(c + 4));
  } else if (!strcmp(c, "plist")) {
    stage(2);
    fetch_playlists();
    return;
  } else if (!strncmp(c, "pltr:", 5)) {   // pltr:<offset>:<uri playlisty>
    const char *u = strchr(c + 5, ':');
    stage(2);
    if (u) fetch_tracks(atoi(c + 5), String(u + 1));
    return;
  } else if (!strcmp(c, "album") || !strcmp(c, "artist")) {   // cały album (od bieżącego utworu) / wykonawca
    bool alb = c[1] == 'l';
    String ctx = alb ? cur_album : cur_artist;
    if (!ctx.length()) return;
    String body = "{\"context_uri\":\"" + ctx + "\"";
    if (alb && cur_uri.length()) body += ",\"offset\":{\"uri\":\"" + cur_uri + "\"}";
    code = play_body(body + "}");
    if (code >= 200 && code < 300) st_playing = true;
  } else if (!strcmp(c, "radio")) {
    // "radio artysty": Web API nie daje już rekomendacji ani radia Spotify (2024/2026), więc gramy
    // wszystkie utwory wykonawcy losowo; po ich końcu Spotify gra podobne, jeśli ma włączone Autoodtwarzanie
    if (!cur_artist.length()) return;
    simple("PUT", "/shuffle?state=true");
    code = play_body("{\"context_uri\":\"" + cur_artist + "\"}");
    if (code >= 200 && code < 300) st_playing = true;
  } else if (!strcmp(c, "alarm")) {   // budzik: wybrane urządzenie, cicho, potem playlista
    if (alarm_dev.length()) play_json("", "{\"device_ids\":[\"" + alarm_dev + "\"],\"play\":false}");
    String dq = alarm_dev.length() ? "&device_id=" + alarm_dev : "";
    simple("PUT", "/volume?volume_percent=" + String(alarm_vol) + dq);
    if (alarm_uri == "liked") code = play_liked(0);
    else code = play_body("{\"context_uri\":\"" + alarm_uri + "\"}");
    if (code >= 200 && code < 300) st_playing = true;
  } else if (!strncmp(c, "pl:", 3) || !strncmp(c, "plpos:", 6)) {   // pl:<uri>  albo  plpos:<pozycja>:<uri>
    bool whole = c[2] == ':';
    const char *u = whole ? c + 3 : strchr(c + 6, ':');
    u = u ? (whole ? u : u + 1) : "";
    int pos = whole ? 0 : atoi(c + 6);
    if (!strcmp(u, "liked")) {
      code = play_liked(pos);
    } else {
      String body = String("{\"context_uri\":\"") + u + "\"";
      if (!whole) body += String(",\"offset\":{\"position\":") + pos + "}";
      code = play_body(body + "}");
    }
    if (code >= 200 && code < 300) st_playing = true;
  } else if (!strcmp(c, "plown")) {   // własne playlisty -> "Dodaj do playlisty"
    stage(2);
    fetch_own_playlists();
    return;
  } else if (!strncmp(c, "addpl:", 6)) {   // dodaj bieżący utwór do playlisty
    if (!cur_uri.length()) return;
    HTTPClient http;
    code = request(http, "POST", String("https://api.spotify.com/v1/playlists/") + (c + 6) + "/items", "{\"uris\":[\"" + cur_uri + "\"]}", "application/json");
    if (code > 0) skip_body(http, code);
    http.end();
    if (code < 0) tls_reset();
    if (code == 401 || code == 403) { music_note(T("Brak uprawnień – zaloguj się ponownie (Menu → Ustawienia → Kod QR)", "No permission – log in again (Menu → Settings → QR code)")); return; }
    if (code >= 200 && code < 300) return;
  } else if (!strcmp(c, "skips")) {   // lista często pomijanych
    if (skips_dirty) { skips_dirty = false; skip_save(); }
    skip_list();
    return;
  } else if (!strncmp(c, "rmskip:", 7) || !strncmp(c, "unskip:", 7)) {   // usuń z playlisty / zapomnij
    int k = atoi(c + 7);
    if (!skip_load() || k < 0 || k >= SK_N || !skips[k].n) return;
    if (c[0] == 'r' && skips[k].pl[0] == '*') {   // z Polubionych: usuń z biblioteki
      String u = String("spotify:track:") + skips[k].tr;
      code = api("DELETE", "/me/library?uris=" + enc_uri(u));
      if (code < 200 || code >= 300) return;
      if (u == cur_uri) cur_liked = 0;
      ev_log(T("Usunięto z Polubionych: %s", "Removed from Liked Songs: %s"), skips[k].name);
    } else if (c[0] == 'r') {
      HTTPClient http;
      code = request(http, "DELETE", String("https://api.spotify.com/v1/playlists/") + skips[k].pl + "/items",
                     String("{\"items\":[{\"uri\":\"spotify:track:") + skips[k].tr + "\"}]}", "application/json");
      if (code > 0) skip_body(http, code);
      http.end();
      if (code < 0) tls_reset();
      if (code == 401 || code == 403) {
        music_note(T("Spotify pozwala usuwać tylko z Twoich playlist (lub zaloguj się ponownie)", "Spotify only allows removing from your own playlists (or log in again)"));
        return;
      }
      if (code < 200 || code >= 300) return;
      ev_log(T("Usunięto z playlisty: %s", "Removed from playlist: %s"), skips[k].name);
    }
    skips[k].n = 0;
    skip_save();
    skip_list();
    return;
  } else if (!strcmp(c, "like")) {   // dodaj/usuń z Polubionych
    if (!cur_uri.startsWith("spotify:track:")) return;
    bool add = cur_liked != 1;
    code = api(add ? "PUT" : "DELETE", "/me/library?uris=" + enc_uri(cur_uri));
    if (code >= 200 && code < 300) cur_liked = add ? 1 : 0;
    else if (code == 401 || code == 403) { music_note(T("Polubienia: zaloguj się ponownie (nowe uprawnienia)", "Likes: log in again (new permissions)")); return; }
  } else if (!strcmp(c, "pause")) {
    code = simple("PUT", "/pause");
    if (code >= 200 && code < 300) st_playing = false;
  } else if (!strncmp(c, "seek:", 5)) {
    code = simple("PUT", String("/seek?position_ms=") + strtoul(c + 5, NULL, 10));
  } else if (!strncmp(c, "repeat:", 7)) {
    code = simple("PUT", String("/repeat?state=") + (c + 7));
  } else if (!strcmp(c, "devs")) {
    stage(2);
    fetch_devices();
    return;
  } else if (!strncmp(c, "xfer:", 5)) {   // przenieś odtwarzanie na inne urządzenie
    code = play_json("", String("{\"device_ids\":[\"") + (c + 5) + "\"],\"play\":true}");
    if (code >= 200 && code < 300) st_playing = true;
  } else if (!strcmp(c, "recent")) {
    stage(2);
    fetch_recent();
    return;
  } else if (!strcmp(c, "queue")) {
    stage(2);
    fetch_queue();
    return;
  } else if (!strncmp(c, "uri:", 4)) {   // jeden utwór
    code = play_body(String("{\"uris\":[\"") + (c + 4) + "\"]}");
    if (code >= 200 && code < 300) st_playing = true;
  } else if (!strncmp(c, "addq:", 5)) {   // dodaj do kolejki
    code = simple("POST", "/queue?uri=" + enc_uri(c + 5));
  } else if (!strncmp(c, "shuffle:", 8)) {
    code = simple("PUT", String("/shuffle?state=") + (c[8] == '1' ? "true" : "false"));
  }
  diag("%s -> %d", c, code);
  if (code == 403) music_note(T("Spotify odrzucił polecenie (Premium?)", "Spotify rejected the command (Premium?)"));
  else if (code == 404) music_note(T("Brak aktywnego urządzenia Spotify", "No active Spotify device"));
  else if (code == 429) music_note(T("Za dużo poleceń – chwila przerwy", "Too many commands – short pause"));
  else if (code < 0) {
    char b[64];
    snprintf(b, sizeof(b), T("Błąd połączenia (RAM %u/%u KB)", "Connection error (RAM %u/%u KB)"), (unsigned)(ESP.getFreeHeap() / 1024),
             (unsigned)(ESP.getMaxAllocHeap() / 1024));
    music_note(b);
  } else if (code < 200 || code >= 300) {
    char b[48];
    snprintf(b, sizeof(b), T("Błąd Spotify (%d)", "Spotify error (%d)"), code);
    music_note(b);
  }
}

// ------------------------------------------------------------------ logowanie (kod z przeglądarki)

static String pending_code;
static String login_redirect = "http://127.0.0.1:8888/callback";
static volatile int login_state = 0;   // 0 brak, 1 w toku, 2 OK, 3 błąd
static String login_err;

static void do_login() {
  stage(9);
  HTTPClient http;
  String enc;
  for (unsigned char c : login_redirect) {   // URL-encode adresu przekierowania
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') enc += (char)c;
    else { char h[4]; sprintf(h, "%%%02X", c); enc += h; }
  }
  String body = "grant_type=authorization_code&code=" + pending_code + "&redirect_uri=" + enc;
  pending_code = "";
  int code = request(http, "POST", "https://accounts.spotify.com/api/token", body,
                     "application/x-www-form-urlencoded", true);
  JsonDocument doc;
  if (code != 200) {
    if (code > 0) skip_body(http, code);
    http.end();
    tls_reset();
    login_err = String(T("Spotify odpowiedział ", "Spotify replied ")) + code + ": " + (code > 0 ? err_txt : "");
    diag("logowanie: %s", login_err.c_str());
    login_state = 3;
    return;
  }
  parse_body(http, code, doc);
  http.end();
  tls_reset();
  String r = doc["refresh_token"] | "";
  if (!r.length()) { login_err = "brak refresh_token w odpowiedzi"; login_state = 3; return; }
  save_refresh(r);
  sp_refresh = r;
  sp_token = doc["access_token"] | "";
  token_until = millis() + ((doc["expires_in"] | 3600) - 120) * 1000UL;
  token_save((doc["expires_in"] | 3600) - 120);
  have_creds = true;
  need_auth = false;
  login_state = 2;
  diag("zalogowano do Spotify");
}

bool spotify_login_code(const char *code, String &err, const char *redirect_uri) {
  login_redirect = redirect_uri;
  if (!sp_id.length() || !sp_secret.length()) { err = T("Najpierw zapisz Client ID i Client secret", "Save the Client ID and Client secret first"); return false; }
  pending_code = code;
  login_state = 1;
  uint32_t t0 = millis();
  while (login_state == 1 && millis() - t0 < 25000) delay(50);
  if (login_state == 2) return true;
  err = login_state == 1 ? String(T("brak odpowiedzi (sprawdź Wi-Fi)", "no response (check Wi-Fi)")) : login_err;
  return false;
}

void spotify_save_app(const char *id, const char *secret) {
  Preferences p;
  p.begin("sp", false);
  if (p.getString("id", "") != id) p.putString("refresh", "");   // inna aplikacja – stare logowanie nieważne
  p.putString("id", id);
  if (secret && secret[0]) p.putString("secret", secret);
  p.end();
  load_creds();
  sp_token = "";
}

String spotify_client_id() { return sp_id; }
bool spotify_has_secret() { return sp_secret.length() > 0; }

// ------------------------------------------------------------------ podgląd następnego utworu
bool spotify_art_busy() { return bb_stage == 5 || bb_stage == 6; }
// okładka następnych utworów z wyprzedzeniem (tylko w bezczynności); false = spróbuj tę samą później
static bool prefetch_art(const String &url) {
  if (!url.length() || art_cache_has(url.c_str())) return true;
  // mało RAM przy otwartym połączeniu ze Spotify: zwolnij je (pilot i tak stoi bezczynnie, połączy się na nowo)
  if (ESP.getFreeHeap() < 100000 || ESP.getMaxAllocHeap() < MUSIC_ART_SIZE * MUSIC_ART_SIZE * 2 + 8000) tls_reset();
  if (art_plain == 0 && millis() - art_plain_t > 30 * 60000UL) art_plain = -1;
  if (art_plain != 0 && url.startsWith("https://i.scdn.co/")) {   // zwykłe HTTP – szybciej i mniej RAM
    WiFiClient plain;
    HTTPClient http;
    http.useHTTP10(true);
    http.setReuse(false);
    int code = -1;
    if (http.begin(plain, "http://" + url.substring(8))) {
      http.setTimeout(5000);
      code = http.GET();
      if (code == 200) { art_plain = 1; decode_art(http, plain, 0, url, true); }
    }
    http.end();
    if (code == 200) return true;
    if (code < 0) return false;            // chwilowy brak odpowiedzi – ponów w następnym cyklu
    art_plain = 0;                         // serwer nie chce HTTP – dalej przez HTTPS
    art_plain_t = millis();
  }
  tls_reset();                             // HTTPS: jedno połączenie szyfrowane naraz
  HTTPClient http;
  http.useHTTP10(true);
  tls_prepare();
  bool ok = false;
  if (http.begin(*tls, url)) {
    http.setTimeout(6000);
    int code = http.GET();
    if (code == 200) { decode_art(http, *tls, 0, url, true); ok = true; }
    else if (code > 0) ok = true;          // np. 404 – nie ponawiaj
  }
  http.end();
  tls_reset();
  return ok;
}
#define PF_N 5
static String pf_url[PF_N];   // okładki kolejnych utworów do pobrania w tle (po jednej na cykl)
static int pf_n = 0, pf_i = 0;
static bool next_preview() {
  HTTPClient http;
  int code = request(http, "GET", "https://api.spotify.com/v1/me/player/queue");
  if (code != 200) {
    if (code > 0) skip_body(http, code);
    http.end();
    if (code < 0) tls_reset();
    return code == 204 || code == 404;   // błąd sieci / 429 / 5xx – spróbuj ponownie później
  }
  JsonDocument f, d;
  f["queue"][0]["name"] = true;
  f["queue"][0]["duration_ms"] = true;
  f["queue"][0]["artists"][0]["name"] = true;
  f["queue"][0]["album"]["name"] = true;
  f["queue"][0]["album"]["images"][0]["url"] = true;
  f["queue"][0]["album"]["images"][0]["width"] = true;
  f["queue"][0]["show"]["name"] = true;
  f["queue"][0]["images"][0]["url"] = true;
  f["queue"][0]["images"][0]["width"] = true;
  parse_body(http, code, d, &f);
  http.end();
  music_queue_begin(cur_title_s.c_str());
  pf_n = pf_i = 0;
  for (JsonObject t : d["queue"].as<JsonArray>()) {
    if (pf_n >= PF_N) break;
    String title = t["name"] | "", artist, album = t["album"]["name"] | "";
    if (!title.length()) break;
    JsonArray arts = t["artists"];
    for (JsonObject a : arts) { if (artist.length()) artist += ", "; artist += a["name"] | ""; }
    if (!artist.length()) artist = t["show"]["name"] | "";
    JsonArray imgs = t["album"]["images"];
    if (imgs.isNull()) imgs = t["images"];   // odcinek podcastu
    String url;
    int best = 100000;
    for (JsonObject im : imgs) {
      int w = im["width"] | 0;
      if (w >= MUSIC_ART_SIZE && w < best) { best = w; url = im["url"] | ""; }
    }
    if (!url.length() && imgs.size()) url = imgs[0]["url"] | "";
    clean_field(title);
    clean_field(artist);
    clean_field(album);
    music_queue_add(title.c_str(), artist.c_str(), album.c_str(), url.c_str(), t["duration_ms"] | 0UL);
    bool dup = false;   // ten sam album kilka razy w kolejce – pobierz okładkę raz
    for (int k = 0; k < pf_n; k++) dup |= pf_url[k] == url;
    pf_url[pf_n++] = dup ? String() : url;
  }
  return true;
}

// ------------------------------------------------------------------ "Dodaj do playlisty": tylko własne i wspólne playlisty
static void fetch_own_playlists() {
  if (!user_id.length()) user_id = fetch_user_id();
  HTTPClient http;
  int code = request(http, "GET", "https://api.spotify.com/v1/me/playlists?limit=50");
  if (code != 200) {
    if (code > 0) skip_body(http, code);
    http.end();
    if (code < 0) tls_reset();
    music_own_error(T("Nie udało się pobrać playlist", "Could not load playlists"));
    return;
  }
  JsonDocument f, d;
  f["items"][0]["name"] = true;
  f["items"][0]["id"] = true;
  f["items"][0]["owner"]["id"] = true;
  f["items"][0]["collaborative"] = true;
  parse_body(http, code, d, &f);
  http.end();
  music_own_begin();
  int n = 0;
  for (JsonObject it : d["items"].as<JsonArray>()) {
    String owner = it["owner"]["id"] | "";
    if (owner != user_id && !(it["collaborative"] | false)) continue;   // do cudzych playlist nie da się dodawać
    music_own_add(it["name"] | "?", it["id"] | "");
    n++;
  }
  music_own_end(n);
}

// ------------------------------------------------------------------ często pomijane (pamięć NVS)
static bool skip_load() {
  if (skips) return true;
  skips = (SkipEnt *)calloc(SK_N, sizeof(SkipEnt));
  if (!skips) return false;
  Preferences p;
  p.begin("skips", true);
  p.getBytes("t", skips, SK_N * sizeof(SkipEnt));
  p.end();
  return true;
}
static void skip_save() {
  Preferences p;
  p.begin("skips", false);
  p.putBytes("t", skips, SK_N * sizeof(SkipEnt));
  p.end();
}
// Pominięcie = Spotify przeszedł do innego utworu z tej samej playlisty (albo Polubionych), zanim minęło 30 s,
// i nie było to nasze "poprzedni" / "graj X". Działa dla przeskoków z pilota, telefonu, komputera i głośnika.
static bool skip_ctx_ok(const String &ctx) {
  return ctx.startsWith("spotify:playlist:") || ctx.indexOf(":collection") > 0;   // playlista albo Polubione
}
static void skip_track(const String &uri, const String &ctx, const String &label) {
  if (!uri.startsWith("spotify:track:") || !skip_ctx_ok(ctx) || !skip_load()) return;
  String tr = uri.substring(14);
  String pl = ctx.startsWith("spotify:playlist:") ? ctx.substring(17) : String("*");   // "*" = Polubione
  int k = -1, low = 0;
  for (int i = 0; i < SK_N; i++) {
    if (skips[i].n && tr == skips[i].tr && pl == skips[i].pl) { k = i; break; }
    if (skips[i].n < skips[low].n) low = i;
  }
  if (k < 0) {   // nowy wpis w miejsce najrzadziej pomijanego
    k = low;
    memset(&skips[k], 0, sizeof(SkipEnt));
    strlcpy(skips[k].tr, tr.c_str(), sizeof(skips[k].tr));
    strlcpy(skips[k].pl, pl.c_str(), sizeof(skips[k].pl));
    size_t n = label.length() < sizeof(skips[k].name) - 1 ? label.length() : sizeof(skips[k].name) - 1;
    while (n > 0 && n < label.length() && ((uint8_t)label[n] & 0xC0) == 0x80) n--;   // nie tnij znaku UTF-8
    memcpy(skips[k].name, label.c_str(), n);
    skips[k].name[n] = 0;
  }
  if (skips[k].n < 255) skips[k].n++;
  skips_dirty = true;
  diag("pominięto: %s (%d×)", skips[k].name, skips[k].n);
}
static void skip_observe(const String &uri, const String &ctx, uint32_t pos, uint32_t dur, bool playing, const String &label) {
  static String s_uri, s_ctx, s_label, s_before;
  static uint32_t s_pos = 0, s_dur = 0, s_t = 0;
  static bool s_play = false;
  if (!uri.length()) return;
  if (s_uri.length() && uri != s_uri) {
    uint32_t est = s_pos + (s_play ? millis() - s_t : 0);   // pozycja poprzedniego utworu w chwili zmiany
    bool own = (int32_t)(millis() - sk_ignore_until) < 0;   // nasze "poprzedni" / "graj X"
    bool back = uri == s_before;                            // cofnięcie do wcześniejszego utworu
    if (!own && !back && s_play && ctx == s_ctx && est < 30000 && s_dur > 45000) skip_track(s_uri, s_ctx, s_label);
    s_before = s_uri;
  }
  s_uri = uri; s_ctx = ctx; s_label = label;
  s_pos = pos; s_dur = dur; s_t = millis(); s_play = playing;
}
static void skip_list() {
  if (!skip_load()) return;
  music_skip_begin();
  int n = 0;
  for (int cnt = 255; cnt >= 1; cnt--)   // od najczęściej pomijanych
    for (int i = 0; i < SK_N; i++)
      if (skips[i].n == cnt) { music_skip_add(i, skips[i].name, cnt); n++; }
  music_skip_end(n);
}

// ------------------------------------------------------------------ pogoda (Open-Meteo, bez klucza)
static volatile bool wx_en = false, wx_geo_pending = false;
static float wx_lat = 0, wx_lon = 0;
static String wx_city;
static uint32_t wx_last = 0;
static bool wx_have = false;
static void wx_load() {
  Preferences p;
  p.begin("wx", true);
  wx_en = p.getBool("en", false);
  wx_city = p.getString("city", "");
  wx_lat = p.getFloat("lat", 0);
  wx_lon = p.getFloat("lon", 0);
  p.end();
}
void spotify_weather_set(bool en, const char *city) {
  Preferences p;
  p.begin("wx", false);
  p.putBool("en", en);
  if (String(city) != wx_city) { p.putString("city", city); wx_geo_pending = city[0] != 0; }
  p.end();
  wx_load();
  wx_last = 0;
  wx_have = false;
  if (!en) music_set_weather(false, 0, 0);
}
bool spotify_weather_enabled() { return wx_en; }
String spotify_weather_city() { return wx_city; }
bool spotify_weather_located() { return wx_lat != 0 || wx_lon != 0; }

static String url_enc(const String &s) {
  String o;
  for (unsigned char c : s) {
    if (isalnum(c) || c == '-' || c == '_' || c == '.') o += (char)c;
    else { char b[4]; snprintf(b, sizeof(b), "%%%02X", c); o += b; }
  }
  return o;
}
static void wx_geocode() {
  wx_geo_pending = false;
  HTTPClient http;
  int code = request(http, "GET", "https://geocoding-api.open-meteo.com/v1/search?count=1&language=" + String(T("pl", "en")) + "&name=" + url_enc(wx_city));
  JsonDocument f, d;
  f["results"][0]["latitude"] = true;
  f["results"][0]["longitude"] = true;
  if (code == 200) parse_body(http, code, d, &f); else if (code > 0) skip_body(http, code);
  http.end();
  if (code < 0) tls_reset();
  float la = d["results"][0]["latitude"] | 0.0f, lo = d["results"][0]["longitude"] | 0.0f;
  Preferences p;
  p.begin("wx", false);
  p.putFloat("lat", la);
  p.putFloat("lon", lo);
  p.end();
  wx_lat = la;
  wx_lon = lo;
  ev_log(la || lo ? T("Pogoda: znaleziono %s", "Weather: found %s") : T("Pogoda: nie znaleziono %s", "Weather: %s not found"), wx_city.c_str());
}
static void wx_fetch() {
  wx_last = millis();
  HTTPClient http;
  char url[200];
  snprintf(url, sizeof(url), "https://api.open-meteo.com/v1/forecast?latitude=%.3f&longitude=%.3f&current=temperature_2m,weather_code",
           wx_lat, wx_lon);
  int code = request(http, "GET", url);
  JsonDocument f, d;
  f["current"]["temperature_2m"] = true;
  f["current"]["weather_code"] = true;
  if (code == 200) parse_body(http, code, d, &f); else if (code > 0) skip_body(http, code);
  http.end();
  if (code < 0) tls_reset();
  if (code == 200 && d["current"]["weather_code"].is<int>()) {
    wx_have = true;
    music_set_weather(true, lroundf(d["current"]["temperature_2m"] | 0.0f), d["current"]["weather_code"] | 0);
  } else {
    wx_last = millis() - 25 * 60000UL;   // błąd: spróbuj ponownie za 5 min
  }
}
// co 30 min (gdy włączona); wołane z pętli zadania
static void wx_tick() {
  if (!wx_en || WiFi.status() != WL_CONNECTED) return;
  static uint32_t geo_try = 0;
  bool need_geo = wx_geo_pending || (wx_city.length() && !spotify_weather_located());
  if (need_geo && (wx_geo_pending || !geo_try || millis() - geo_try > 5 * 60000UL)) {   // także po restarcie / błędzie sieci
    geo_try = millis();
    wx_geocode();
    wx_last = 0;
  }
  if (!spotify_weather_located()) return;
  if (!wx_have || !wx_last || millis() - wx_last > 30 * 60000UL) wx_fetch();
}

// ------------------------------------------------------------------ zadanie

static void sp_task(void *) {
  bb_stack_min = 0;
  stage(0);
  tls = new TlsClient();
  tls->setCACertBundle(x509_crt_bundle_start, x509_crt_bundle_end - x509_crt_bundle_start);
  tls->setHandshakeTimeout(8);
  vTaskDelay(pdMS_TO_TICKS(100));   // dawniej 3 s – niepotrzebne czekanie przy starcie
  diag("start pilota, RAM wolne %u, najwiekszy blok %u", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  uint32_t art_shown = 0;
  uint32_t backoff_until = 0;
  wx_load();
  diag("pamiec okladek: %s", art_cache_begin() ? "OK" : "brak partycji");
  for (;;) {
    stage(0);
    wx_tick();
    if (login_state == 1 && pending_code.length() && WiFi.status() == WL_CONNECTED) { do_login(); continue; }
    if (!have_creds || WiFi.status() != WL_CONNECTED || need_auth) {
      vTaskDelay(pdMS_TO_TICKS(300));
      continue;
    }
    if (!sp_token.length() || (int32_t)(millis() - token_until) > 0) {
      if (!refresh_token()) { vTaskDelay(pdMS_TO_TICKS(5000)); continue; }
    }

    // czekaj na polecenie albo do następnego odczytu
    uint32_t interval = standby ? 20000 : st_playing ? 2000 : 4000;
    if (track_wait_until) {   // po "następny" itp.: pytaj co 0,3 s, aż Spotify pokaże nowy utwór (max 4 s)
      if (cur_uri != track_wait_from || (int32_t)(millis() - track_wait_until) > 0) track_wait_until = 0;
      else interval = 300;
    }
    char c[64];
    bool had_cmd = false;
    if (xQueueReceive(q, c, pdMS_TO_TICKS(interval)) == pdTRUE && c[0]) {
      do_cmd(c);
      had_cmd = true;
      // kolejne kliknięcia wykonaj od razu (np. kilka razy "następny"), potem chwila na odczyt
      for (;;) {
        while (xQueueReceive(q, c, 0) == pdTRUE) do_cmd(c);
        if (xQueueReceive(q, c, pdMS_TO_TICKS(350)) != pdTRUE) break;
        do_cmd(c);
      }
    }
    if (!had_cmd && (int32_t)(millis() - backoff_until) < 0) continue;

    static uint32_t last_mem = 0;
    if (millis() - last_mem > 300000) {
      last_mem = millis();
      diag("RAM wolne %u, najwiekszy blok %u", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    }
    int code = poll();
    if (code == 401) { sp_token = ""; continue; }
    if (code == 429) { backoff_until = millis() + 15000; ev_log(T("Spotify: za dużo zapytań (429)", "Spotify: too many requests (429)")); continue; }
    static int last_logged = 0;
    if ((code < 0 || code >= 500) && code != last_logged) ev_log(T("Spotify: błąd odczytu %d", "Spotify: read error %d"), code);
    last_logged = code < 0 || code >= 500 ? code : 0;
    static int fails = 0;
    fails = code < 0 ? fails + 1 : 0;
    if (code < 0 && fails >= 3) {
      static uint32_t last_note = 0;
      if (millis() - last_note > 10000) {
        last_note = millis();
        char b[64];
        snprintf(b, sizeof(b), T("Błąd połączenia (RAM %u/%u KB)", "Connection error (RAM %u/%u KB)"), (unsigned)(ESP.getFreeHeap() / 1024),
                 (unsigned)(ESP.getMaxAllocHeap() / 1024));
        music_note(b);
      }
    }

    if (art_id && (art_id != art_shown || art_aborted) && art_url.length() && uxQueueMessagesWaiting(q) == 0) {
      art_aborted = false;
      uint32_t col;
      stage(5);   // najpierw "zajęte" – ekran nie czyta wtedy okładki z pamięci flash do tego samego bufora
      music_art_begin(art_url.c_str());
      if (art_cache_get(art_url.c_str(), (uint16_t *)music_art_buffer(), col)) {   // już była – z flasha, bez internetu
        music_art_commit(art_id, col, art_url.c_str());
      } else {
        fetch_art(art_url, art_id);
      }
      if (!art_aborted) art_shown = art_id;
      stage(0);
    }
    // podgląd następnego utworu (kolejka) + jego okładka do pamięci flash – "następny" pokaże się od razu
    static String next_for_uri;
    static uint32_t next_try_t = 0;
    if (cur_uri.length() && cur_uri != next_for_uri && art_shown == art_id && uxQueueMessagesWaiting(q) == 0 &&
        (!next_try_t || millis() - next_try_t > 15000)) {
      if (next_preview()) { next_for_uri = cur_uri; next_try_t = 0; }
      else next_try_t = millis();   // nieudane – ponów za 15 s zamiast czekać na następny utwór
      stage(0);
    }
    // okładki kolejnych utworów: po jednej na cykl, żeby nie blokować sterowania (przerywane przez polecenia)
    // zaległy zapis pokazanej okładki – tylko w bezczynności i tylko jeśli bufor nadal ją zawiera
    if (skips_dirty && uxQueueMessagesWaiting(q) == 0 && music_idle_ms() >= FLASH_IDLE_MS) {
      skips_dirty = false;
      skip_save();
    }
    if (pend_url.length() && uxQueueMessagesWaiting(q) == 0 && music_idle_ms() >= FLASH_IDLE_MS) {
      stage(5);   // ekran nie podmieni bufora w trakcie zapisu
      if (music_art_shown_is(pend_url.c_str()) && !art_cache_has(pend_url.c_str()))
        art_cache_put(pend_url.c_str(), (uint16_t *)music_art_buffer(), pend_col);
      pend_url = "";
      stage(0);
    }
    while (pf_i < pf_n && uxQueueMessagesWaiting(q) == 0 && !pend_url.length() && music_idle_ms() >= FLASH_IDLE_MS) {
      String u = pf_url[pf_i];
      if (!u.length() || art_cache_has(u.c_str())) { pf_i++; continue; }
      static uint8_t tries = 0;
      stage(5);
      if (prefetch_art(u) || ++tries >= 3) { pf_i++; tries = 0; }   // chwilowy błąd: do 3 prób
      stage(0);
      break;
    }
  }
}

void spotify_begin() {
  if (!cache_mux) cache_mux = xSemaphoreCreateMutex();
  if (!q) q = xQueueCreate(8, 64);
  load_creds();
  if (!task) xTaskCreate(sp_task, "spotify", 10240, NULL, 3, &task);
}
