#pragma once
#include <stdint.h>
#include <stddef.h>
#include "lvgl.h"

LV_FONT_DECLARE(font_pl_22)
LV_FONT_DECLARE(font_pl_30)

#define MUSIC_ART_SIZE 144   // okładka wyświetlana 1:1 (bez skalowania – oszczędza RAM)

// Ekran pilota Spotify: okładka, tytuł, wykonawca, postęp, sterowanie dotykiem, głośność.
void music_ui_init();

// Stan: playing\tpos_ms\tdur_ms\tvol\ttitle\tartist\tapp\tart_id
void music_set_state(const char *body);

bool music_art_shown_is(const char *url);   // czy w buforze jest ta okładka
uint8_t *music_art_buffer();          // MUSIC_ART_SIZE^2 pikseli RGB565
void music_art_begin(const char *url);   // zaczynam pisać do bufora okładki (ta sama okładka – bez chowania)
void music_art_commit(uint32_t id, uint32_t avg_rgb, const char *url);   // pokaż nową okładkę (+ średni kolor na tło)
void music_set_artbg(bool on);        // tło w kolorze okładki

void music_note(const char *msg);     // krótki komunikat (np. błąd) w nagłówku, ~4 s
void music_message(const char *title, const char *body);   // pełny ekran z instrukcją; title=NULL chowa
void music_set_hint(const char *text);   // podpowiedź, gdy nic nie gra (np. adres ustawień)

// Kod QR na pełnym ekranie (title=NULL chowa). closable: dotknięcie zamyka.
void music_qr(const char *title, const char *data, const char *caption, bool closable);
void music_set_qr_cb(void (*cb)());
void music_set_twist_cb(bool (*get)(), void (*toggle)());   // menu: blokada pokrętła głośności
void music_set_settings_cb(int (*count)(), String (*label)(int), void (*act)(int));   // menu "Ustawienia": przełączniki
void music_set_info_cb(String (*cb)());   // pozycja menu "Informacje": zwraca linie "etykieta\twartość\n"   // pozycja menu "Kod QR do ustawień"   // przytrzymanie palca na ekranie (np. pokaż QR ustawień)

// Górny pasek: status połączenia (środek), sygnał Wi-Fi (lewo), bateria (prawo)
void music_set_status(const char *text, uint32_t color);
void music_set_indicators(int rssi, bool wifi_ok, int batt_pct, bool charging, bool usb);

// Ekran "Playlisty" (wywołania z wątku Spotify)
void music_pl_begin();
void music_pl_add(const char *name, const char *uri, int tracks);
void music_pl_end(int count);
void music_pl_error(const char *msg);
void music_tr_begin(int offset, int total);   // utwory wybranej playlisty
void music_tr_add(int pos, const char *name, const char *artist, const char *uri);
void music_tr_end();
void music_tr_error(const char *msg);
void music_set_online(bool online);   // pokaż przycisk playlist tylko po połączeniu ze Spotify

// Czuwanie
uint32_t music_idle_ms();                              // ile ms bez dotyku
void music_wake();                                     // jak dotknięcie (np. przycisk BOOT)
void music_set_level(uint8_t level, bool block_touch, bool clock); // jasność 0–100; block_touch: 1. dotknięcie tylko budzi; clock: zegar

// Ostatnio słuchane / kolejka (z wątku Spotify)
void music_items_begin();
void music_item_add(const char *name, const char *artist, const char *uri, bool playable);
void music_items_end(const char *empty_msg);
void music_items_error(const char *msg);
// Urządzenia Spotify Connect
void music_dev_begin();
void music_dev_add(const char *name, const char *id, const char *type, bool active);
void music_dev_end(int count);
void music_dev_error(const char *msg);

// Budzik: pełny ekran z godziną, "Drzemka" i "Stop"
void music_alarm_show(const char *time_txt);
void music_alarm_hide();
int music_alarm_action();   // 0 nic, 1 stop, 2 drzemka (odczyt zeruje)
void music_set_night(bool on);   // tryb nocny: czerwonawy zegar
void music_open_shortcuts();   // ekran skrótów (przycisk sprzętowy)
void music_open_menu();        // menu (przycisk sprzętowy)
void music_set_weather(bool valid, int temp_c, int code);   // pogoda pod zegarem (kod WMO)

// "Dodaj do playlisty" (własne playlisty) i "Często pomijane"
void music_own_begin();
void music_own_add(const char *name, const char *id);
void music_own_end(int count);
void music_own_error(const char *msg);
void music_skip_begin();
void music_skip_add(int idx, const char *name, int count);
void music_skip_end(int count);
void music_vol_step(int delta);   // pokrętło: zmiana głośności o delta + pierścień na ekranie
void music_splash_status(const char *text);   // ekran startowy: opis etapu ładowania
void music_splash_done();                     // ekran startowy: płynnie schowaj
bool music_splash_visible();
void music_skip(bool fwd);   // następny/poprzedni z natychmiastową zmianą na ekranie
void music_queue_begin(const char *for_title);   // następne utwory z kolejki Spotify (do 5)
void music_queue_add(const char *title, const char *artist, const char *album, const char *art, uint32_t dur);
