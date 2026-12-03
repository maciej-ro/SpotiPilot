#pragma once
#include <stdint.h>
#include <Arduino.h>

// Pilot Spotify Connect działający bezpośrednio na płytce (Spotify Web API przez HTTPS).
// Dane logowania (client id/secret + refresh token) są w pamięci flash płytki.
// Logowanie: strona ustawień płytki (http://<IP płytki>/).

void spotify_begin();                       // start (jeśli są zapisane dane logowania)
bool spotify_has_creds();
bool spotify_needs_auth();                  // refresh token odrzucony – trzeba zalogować ponownie
void spotify_cmd(const char *cmd);          // "toggle" | "next" | "prev" | "vol:NN"
bool spotify_login_code(const char *code, String &err, const char *redirect_uri);   // wymiana kodu na token (blokuje do 25 s)
void spotify_save_app(const char *id, const char *secret);  // Client ID / secret aplikacji Spotify
String spotify_client_id();
bool spotify_has_secret();
String spotify_crash_info();   // etap pracy w chwili ostatniej awarii (z "czarnej skrzynki")
uint32_t spotify_busy_ms();               // ile ms wątek Spotify tkwi w jednym etapie
void spotify_mark_hang(uint32_t which);   // zapisz w czarnej skrzynce przyczynę restartu (10 ekran, 11 połączenie)
bool spotify_online();   // czy ostatnio udało się połączyć ze Spotify
void spotify_set_standby(bool on);   // wygaszony ekran: odczyt stanu rzadziej (co 20 s)
bool spotify_is_playing();
bool spotify_missing_scopes();        // token bez nowych uprawnień (polubienia, historia) – trzeba zalogować ponownie
String spotify_playlists_cache();   // "nazwa\turi\n…" ostatnio pobranych playlist (dla strony ustawień)
String spotify_devices_cache();     // "nazwa\tid\n…" ostatnio widzianych urządzeń
void spotify_alarm(const char *uri, const char *dev, int start_vol);   // budzik: włącz playlistę na urządzeniu
void spotify_weather_set(bool en, const char *city);   // pogoda przy zegarze: włącz/wyłącz, miasto (wyszukiwane w tle)
bool spotify_weather_enabled();
String spotify_weather_city();
bool spotify_weather_located();
bool spotify_art_busy();   // wątek Spotify zapisuje teraz do bufora okładki
