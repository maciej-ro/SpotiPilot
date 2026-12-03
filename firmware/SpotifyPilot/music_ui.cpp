#include <Arduino.h>
#include <string.h>
#include <time.h>
#include <Preferences.h>
#include "lvgl.h"
#include "music_ui.h"
#include "bsp_lvgl_port.h"
#include "spotify_client.h"
#include "i18n.h"
#include "artcache.h"

volatile uint8_t g_lang = 0;   // 0 = polski, 1 = angielski

LV_FONT_DECLARE(lv_font_montserrat_32)
LV_FONT_DECLARE(lv_font_montserrat_48)
LV_FONT_DECLARE(lv_font_montserrat_16)

#define ART MUSIC_ART_SIZE
#define COL_ACCENT 0x1DB954
#define COL_TEXT   0xF2F2F2
#define COL_DIM    0x9A9AA0
#define COL_ERR    0xE5484D

static lv_obj_t *scr, *img_art, *art_ph, *lbl_title, *lbl_artist, *lbl_app, *bar, *lbl_pos, *lbl_dur;
static lv_obj_t *lbl_play, *overlay, *ov_title, *ov_body;
static lv_obj_t *qr_box, *qr, *qr_title, *qr_cap;
static bool qr_closable = false;
static void (*qr_cb)() = nullptr;   // "Kod QR do ustawień" z menu
static bool (*twist_get_cb)() = nullptr;   // menu: pokrętło głośności włączone?
static void (*twist_toggle_cb)() = nullptr;
// menu "Ustawienia": lista przełączników z programu głównego (te same co w panelu WWW)
static int (*set_count_cb)() = nullptr;
static String (*set_label_cb)(int) = nullptr;
static void (*set_act_cb)(int) = nullptr;
#define M_SETITEM 100   // pozycje ustawień: 100 + numer
static String (*info_cb)() = nullptr;   // "Informacje": linie "etykieta\twartość\n"
static uint8_t art_buf[ART * ART * 2] __attribute__((aligned(4)));
static uint32_t art_shown_id = 0, art_wanted_id = 0;
static lv_image_dsc_t art_dsc;
static String hint = "Włącz muzykę w Spotify";
static String status_text = "Łączenie…";
static uint32_t status_color = COL_DIM;
static lv_obj_t *wifi_bar[4], *bat_body, *bat_fill, *bat_nub, *lbl_bat, *lbl_chg, *pl_btn;
// ekran Playlisty
#define PL_MAX 40
static lv_obj_t *pl_box, *pl_list, *pl_info, *pl_shuffle, *pl_shuffle_lbl;
static String pl_uri[PL_MAX], pl_name[PL_MAX];
static int pl_tracks[PL_MAX];
static lv_style_t st_row, st_row_pr, st_txt, st_dim, st_num;   // wspólne style wierszy (oszczędzają RAM LVGL)
static void make_pl_row(int i);
static int pl_count = 0;
// widok utworów playlisty
#define TR_PAGE 30
static lv_obj_t *tr_list, *pl_title;
static int cur_pl = -1, tr_offset = 0, tr_total = 0, tr_count = 0;
static String tr_name[TR_PAGE];
static String tr_uri[TR_PAGE];
static bool shuffle_on = false;
static int repeat_mode = 0;          // 0 wył., 1 playlista, 2 utwór
static int liked = -1;               // -1 nie dotyczy, 0/1
static uint32_t like_cmd_t = 0, rep_cmd_t = 0, seek_cmd_t = 0;
static lv_obj_t *vol_btn;   // przycisk głośności po prawej stronie okładki (zamiast serca)
static bool seeking = false;
// menu i jego ekrany (jeden panel, jedna lista naraz – oszczędność RAM)
enum View { V_MENU, V_PL, V_TR, V_RECENT, V_QUEUE, V_DEV, V_TIMER, V_INFO, V_ADDPL, V_SKIPS };
static View view = V_MENU;
// grupa menu: 0 = główne, 1 = Teraz gra, 2 = Biblioteka, 3 = Ustawienia, 4 = Odtwarzanie (podmenu to też widok V_MENU)
static int mgrp = 0;
enum { M_NOW = 20, M_LIB = 21, M_SET = 22, M_PLAY = 23, M_LIKE = 15 };
static uint32_t sleep_until = 0;     // wyłącznik czasowy (0 = wył.)
#define DEV_MAX 10
static String dev_id[DEV_MAX], dev_name[DEV_MAX];
static int dev_count = 0;
// tło z koloru okładki
static bool artbg_on = true;
static uint32_t art_color = 0;
static void apply_bg();
static String cur_album_name, cur_artist_name;
static String np_text;   // "teraz gra" pod zegarem
// natychmiastowa zmiana utworu na ekranie: następny (z kolejki Spotify) i poprzedni (zapamiętany)
struct TrackInfo { String title, artist, album, art; uint32_t dur = 0; bool valid = false; };
#define UPC 5
static String cur_dev_label;   // nazwa urządzenia, na którym gra Spotify (ekran głośności)
static TrackInfo upc[UPC], hist[UPC];        // kolejne utwory (kolejka Spotify) i historia (do "« Poprzedni")
static int upc_n = 0, upc_pos = 0, hist_n = 0;
static String upc_for;                       // dla którego utworu upc[upc_pos] jest następnym
static String cur_title, cur_artist_full, cur_art_url, art_shown_url;
static uint32_t opt_until = 0;               // do kiedy ignorować spóźnione odczyty utworów już przeskoczonych
static String stale[8];
static int stale_n = 0;
static void ui_skip(bool fwd);
static TrackInfo current_track();
static void hist_push(const TrackInfo &t);
static void splash_hide_now();
static void splash_create();
static lv_obj_t *vol_bar, *vol_lbl;
static uint32_t vol_show_until = 0;
// skróty (przypięte playlisty)
#define SC_MAX 4
static String sc_name[SC_MAX], sc_uri[SC_MAX];
static lv_obj_t *sc_box = nullptr, *sc_grid;
// budzik
static lv_obj_t *al_box = nullptr;
static volatile int al_action = 0;
static bool night_on = false;
static bool music_night_apply_pending = false;
LV_FONT_DECLARE(font_clock)
LV_FONT_DECLARE(font_heart)
#define SYM_HEART "\xEF\x80\x84"

static volatile bool playing = false;
static volatile uint32_t pos_ms = 0, dur_ms = 0, pos_base_t = 0;
static uint32_t vol_cmd_t = 0, note_until = 0;

struct Lock {
  bool ok;
  Lock() { ok = bsp_lvgl_lock(1000); }
  ~Lock() { if (ok) bsp_lvgl_unlock(); }
};

static void fmt_time(char *out, uint32_t ms) {
  uint32_t s = ms / 1000;
  sprintf(out, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}

// ------------------------------------------------------------------ zdarzenia (wątek LVGL)

static void ev_prev(lv_event_t *) { ui_skip(false); }
static void ev_next(lv_event_t *) { ui_skip(true); }
static void ev_play(lv_event_t *) {
  spotify_cmd("toggle");
  playing = !playing;  // od razu zmień ikonę, odczyt ze Spotify potwierdzi
  pos_base_t = millis();
  lv_label_set_text(lbl_play, playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
}

static int cur_vol = -1;   // ostatnia znana głośność urządzenia Spotify

// ---- dymek z komunikatem (jak na stronie projektu): ciemna "pigułka" u góry ekranu, nad wszystkim
static lv_obj_t *bub = nullptr, *bub_lbl;
static uint32_t bub_until = 0;
static void bubble(const char *msg, uint32_t ms) {   // wątek LVGL
  if (!bub) {
    bub = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(bub);
    lv_obj_set_size(bub, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(bub, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_bg_opa(bub, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(bub, lv_color_hex(0x3A3A3C), 0);
    lv_obj_set_style_border_width(bub, 2, 0);
    lv_obj_set_style_radius(bub, 18, 0);
    lv_obj_set_style_min_width(bub, 290, 0);     // jak na stronie: szeroka pigułka na pasku stanu
    lv_obj_set_style_min_height(bub, 36, 0);
    lv_obj_set_style_pad_hor(bub, 22, 0);
    lv_obj_set_style_pad_ver(bub, 3, 0);
    lv_obj_set_layout(bub, LV_LAYOUT_FLEX);
    lv_obj_set_flex_align(bub, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(bub, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(bub, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(bub, LV_OBJ_FLAG_IGNORE_LAYOUT);
    bub_lbl = lv_label_create(bub);
    lv_obj_set_style_text_font(bub_lbl, &font_pl_22, 0);
    lv_obj_set_style_text_color(bub_lbl, lv_color_hex(COL_TEXT), 0);
    lv_obj_set_style_text_align(bub_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_max_width(bub_lbl, 360, 0);
    lv_label_set_long_mode(bub_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_add_flag(bub, LV_OBJ_FLAG_HIDDEN);
  }
  lv_label_set_text(bub_lbl, msg);
  lv_obj_update_layout(bub);
  lv_obj_align(bub, LV_ALIGN_TOP_MID, 0, 7);   // środek na wysokości napisu stanu, między Wi-Fi a baterią
  bool was_hidden = lv_obj_has_flag(bub, LV_OBJ_FLAG_HIDDEN);
  lv_anim_delete(bub, NULL);
  lv_obj_clear_flag(bub, LV_OBJ_FLAG_HIDDEN);
  if (was_hidden) { lv_obj_set_style_opa(bub, LV_OPA_TRANSP, 0); lv_obj_fade_in(bub, 160, 0); }
  else lv_obj_set_style_opa(bub, LV_OPA_COVER, 0);
  lv_obj_move_foreground(bub);
  bub_until = millis() + ms;
}
static void bub_hidden(lv_anim_t *a) { lv_obj_add_flag((lv_obj_t *)a->var, LV_OBJ_FLAG_HIDDEN); }
static void bubble_tick() {
  if (!bub_until || (int32_t)(millis() - bub_until) < 0) return;
  bub_until = 0;
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, bub);
  lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
  lv_anim_set_duration(&a, 220);
  lv_anim_set_exec_cb(&a, [](void *o, int32_t v) { lv_obj_set_style_opa((lv_obj_t *)o, (lv_opa_t)v, 0); });
  lv_anim_set_completed_cb(&a, bub_hidden);
  lv_anim_start(&a);
}
static void toast(const char *msg) { bubble(msg, 1800); }

// ---- małe serduszko w rogu okładki, gdy utwór jest w Polubionych
static const uint8_t heart_a8[16 * 15] = {0,0,4,96,151,143,76,0,0,76,143,151,96,4,0,0,0,12,195,255,255,255,255,183,183,255,255,255,255,195,12,0,0,139,255,255,255,255,255,255,255,255,255,255,255,255,139,0,0,227,255,255,255,255,255,255,255,255,255,255,255,255,227,0,0,255,255,255,255,255,255,255,255,255,255,255,255,255,255,0,0,239,255,255,255,255,255,255,255,255,255,255,255,255,239,0,0,187,255,255,255,255,255,255,255,255,255,255,255,255,187,0,0,92,255,255,255,255,255,255,255,255,255,255,255,255,92,0,0,4,215,255,255,255,255,255,255,255,255,255,255,215,4,0,0,0,52,251,255,255,255,255,255,255,255,255,251,52,0,0,0,0,0,84,251,255,255,255,255,255,255,251,84,0,0,0,0,0,0,0,80,243,255,255,255,255,243,80,0,0,0,0,0,0,0,0,0,40,207,255,255,207,40,0,0,0,0,0,0,0,0,0,0,0,4,139,139,4,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
static const lv_image_dsc_t heart_dsc = {
    .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .flags = 0, .w = 16, .h = 15, .stride = 16, .reserved_2 = 0},
    .data_size = sizeof(heart_a8),
    .data = heart_a8,
    .reserved = NULL,
    .reserved_2 = NULL};
static lv_obj_t *like_badge = nullptr;
static void like_badge_update() {
  if (!like_badge) return;
  if (liked == 1) lv_obj_clear_flag(like_badge, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(like_badge, LV_OBJ_FLAG_HIDDEN);
}   // krótki komunikat (wątek LVGL)
static void ev_vol_btn(lv_event_t *);

static void show_tracks_view(bool on);
static void ev_qr_close(lv_event_t *) { if (qr_closable) lv_obj_add_flag(qr_box, LV_OBJ_FLAG_HIDDEN); }

static void shuffle_style() {
  lv_obj_set_style_bg_color(pl_shuffle, lv_color_hex(shuffle_on ? COL_ACCENT : 0x2C2C2E), 0);
  lv_obj_set_style_text_color(pl_shuffle_lbl, lv_color_hex(shuffle_on ? 0x000000 : COL_TEXT), 0);
}
static void build_menu();
// dane z wątku Spotify trafiają tylko do ekranu, który na nie czeka (panel otwarty)
static bool view_is(View v) { return view == v && !lv_obj_has_flag(pl_box, LV_OBJ_FLAG_HIDDEN); }
static void show_view(View v, const char *title, bool use_tr, const char *loading) {
  view = v;
  cur_pl = -1;
  lv_label_set_text(pl_title, title);
  bool shuf = v == V_PL || v == V_TR;
  lv_obj_set_width(pl_title, shuf ? 210 : 350);   // bez przycisku "Losowo" tytuł może być szerszy
  if (shuf) lv_obj_clear_flag(pl_shuffle, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(pl_shuffle, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(use_tr ? pl_list : tr_list, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(use_tr ? tr_list : pl_list, LV_OBJ_FLAG_HIDDEN);
  if (loading) {
    lv_label_set_text(pl_info, loading);
    lv_obj_clear_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
  }
}
// przebudowa listy poza obsługą kliknięcia (nie wolno kasować wiersza w trakcie jego zdarzenia)
static void menu_async(void *) {
  lv_obj_clean(tr_list);
  lv_obj_clean(pl_list);
  static const char *const GT_PL[] = {"Menu", "Teraz gra", "Biblioteka", "Ustawienia", "Odtwarzanie"};
  static const char *const GT_EN[] = {"Menu", "Now playing", "Library", "Settings", "Playback"};
  show_view(V_MENU, T(GT_PL[mgrp], GT_EN[mgrp]), false, NULL);
  build_menu();
}
// "Informacje": wersja, adres IP, Wi-Fi, bateria… (dane z programu głównego) + autor
static lv_obj_t *row_btn(lv_obj_t *parent, int h, uint32_t bg);
static void build_info() {
  String s = info_cb ? info_cb() : String();
  for (int a = 0, b; (b = s.indexOf('\n', a)) >= 0; a = b + 1) {
    String line = s.substring(a, b);
    int t = line.indexOf('\t');
    lv_obj_t *r = row_btn(pl_list, 64, 0x1C1C1E);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *k = lv_label_create(r);
    lv_obj_add_style(k, &st_dim, 0);
    lv_label_set_text(k, line.substring(0, t).c_str());
    lv_obj_align(k, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *v = lv_label_create(r);
    lv_obj_add_style(v, &st_txt, 0);
    lv_obj_set_width(v, 250);
    lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_text(v, line.substring(t + 1).c_str());
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
  }
  lv_obj_t *by = lv_label_create(pl_list);   // podpis autora
  lv_obj_set_width(by, LV_PCT(100));
  lv_obj_set_style_text_font(by, &font_pl_22, 0);
  lv_obj_set_style_text_color(by, lv_color_hex(COL_ACCENT), 0);
  lv_obj_set_style_text_align(by, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_pad_ver(by, 18, 0);
  lv_label_set_text(by, "Created by Maciej Rogacki");
}
static void open_list_async(void *v) {
  View w = (View)(intptr_t)v;
  lv_obj_clean(pl_list);
  lv_obj_clean(tr_list);
  pl_count = 0;
  if (w == V_PL) { show_view(V_PL, T("Playlisty", "Playlists"), false, T("Wczytuję playlisty…", "Loading playlists…")); shuffle_style(); spotify_cmd("plist"); }
  else if (w == V_RECENT) { show_view(V_RECENT, T("Ostatnio słuchane", "Recently played"), true, T("Wczytuję…", "Loading…")); spotify_cmd("recent"); }
  else if (w == V_QUEUE) { show_view(V_QUEUE, T("Kolejka", "Queue"), true, T("Wczytuję…", "Loading…")); spotify_cmd("queue"); }
  else if (w == V_DEV) { show_view(V_DEV, T("Urządzenia", "Devices"), false, T("Szukam urządzeń…", "Looking for devices…")); spotify_cmd("devs"); }
  else if (w == V_TIMER) { show_view(V_TIMER, T("Wyłącznik czasowy", "Sleep timer"), false, NULL); build_menu(); }
  else if (w == V_INFO) { show_view(V_INFO, T("Informacje", "About"), false, NULL); build_info(); }
  else if (w == V_ADDPL) { show_view(V_ADDPL, T("Dodaj do playlisty", "Add to playlist"), false, T("Wczytuję playlisty…", "Loading playlists…")); spotify_cmd("plown"); }
  else if (w == V_SKIPS) { show_view(V_SKIPS, T("Często pomijane", "Often skipped"), false, T("Wczytuję…", "Loading…")); spotify_cmd("skips"); }
}
static void ev_pl_open(lv_event_t *) {   // przycisk menu na głównym ekranie
  mgrp = 0;
  lv_obj_clear_flag(pl_box, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(pl_box);
  menu_async(NULL);
}
static void free_lists_async(void *) {   // panel zamknięty – zwolnij pamięć list
  if (!lv_obj_has_flag(pl_box, LV_OBJ_FLAG_HIDDEN)) return;
  lv_obj_clean(pl_list);
  lv_obj_clean(tr_list);
}
static void close_pl_box() {
  lv_obj_add_flag(pl_box, LV_OBJ_FLAG_HIDDEN);
  cur_pl = -1;
  lv_async_call(free_lists_async, NULL);
}
static void ev_pl_close(lv_event_t *) {
  if (view == V_TR) show_tracks_view(false);   // z utworów wróć do listy playlist
  else if (view == V_MENU && mgrp) { mgrp = 0; lv_async_call(menu_async, NULL); }   // z podmenu do menu głównego
  else if (view == V_MENU) close_pl_box();
  else lv_async_call(menu_async, NULL);        // z pozostałych ekranów wróć do grupy, z której weszliśmy
}
static void ev_pl_gesture(lv_event_t *e) {
  if (lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_RIGHT) ev_pl_close(e);
}
static void ev_shuffle(lv_event_t *) {
  shuffle_on = !shuffle_on;
  shuffle_style();
  spotify_cmd(shuffle_on ? "shuffle:1" : "shuffle:0");
}
static void toast(const char *msg);
// usuwanie list dopiero po obsłużeniu kliknięcia (nie wolno kasować obiektu w trakcie jego zdarzenia)
static void clean_pl_async(void *) { lv_obj_clean(pl_list); }
static void clean_tr_async(void *) { lv_obj_clean(tr_list); }
static void rebuild_pl_async(void *) {
  lv_obj_clean(pl_list);
  for (int i = 0; i < pl_count; i++) make_pl_row(i);
}

static void show_tracks_view(bool on) {
  view = on ? V_TR : V_PL;
  if (on) {
    lv_obj_add_flag(pl_list, LV_OBJ_FLAG_HIDDEN);
    lv_async_call(clean_pl_async, NULL);          // w pamięci tylko jedna lista naraz
    lv_obj_clear_flag(tr_list, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(tr_list, LV_OBJ_FLAG_HIDDEN);
    lv_async_call(clean_tr_async, NULL);
    if (cur_pl >= 0) lv_async_call(rebuild_pl_async, NULL);   // odbuduj listę playlist z zapamiętanych danych
    lv_obj_clear_flag(pl_list, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(pl_title, T("Playlisty", "Playlists"));
    lv_obj_add_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
    cur_pl = -1;
  }
}
static void load_tracks(int offset) {
  // listę wyczyści music_tr_begin (z wątku Spotify) – tu tylko komunikat
  lv_label_set_text(pl_info, T("Wczytuję utwory…", "Loading tracks…"));
  lv_obj_clear_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
  String cmd = "pltr:" + String(offset) + ":" + pl_uri[cur_pl];
  spotify_cmd(cmd.c_str());
}
static void ev_pl_item(lv_event_t *e) {   // wejście w playlistę
  int i = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_target(e));
  if (i < 0 || i >= pl_count) return;
  cur_pl = i;
  lv_label_set_text(pl_title, pl_name[i].c_str());
  show_tracks_view(true);
  load_tracks(0);
}
static void ev_play_all(lv_event_t *) {
  if (cur_pl < 0) return;
  String cmd = "pl:" + pl_uri[cur_pl];
  spotify_cmd(cmd.c_str());
  String t = T("Odtwarzam: ", "Playing: ") + pl_name[cur_pl];
  toast(t.c_str());
  close_pl_box();
}
static void ev_addq(lv_event_t *e) {   // przytrzymanie utworu: dodaj do kolejki
  int k = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_target(e));
  if (view == V_TR) k -= tr_offset;
  if (k < 0 || k >= TR_PAGE || !tr_uri[k].length()) return;
  String c = "addq:" + tr_uri[k];
  spotify_cmd(c.c_str());
  toast(T("Dodano do kolejki", "Added to queue"));
}
static void ev_item(lv_event_t *e) {   // ostatnio słuchane: odtwórz utwór
  int k = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_target(e));
  if (k < 0 || k >= TR_PAGE || !tr_uri[k].length()) return;
  String c = "uri:" + tr_uri[k];
  spotify_cmd(c.c_str());
  String t = T("Odtwarzam: ", "Playing: ") + tr_name[k];
  toast(t.c_str());
  close_pl_box();
}
static void ev_dev(lv_event_t *e) {   // urządzenie: przenieś odtwarzanie
  int k = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_target(e));
  if (k < 0 || k >= dev_count) return;
  String c = "xfer:" + dev_id[k];
  spotify_cmd(c.c_str());
  String t = T("Gra na: ", "Playing on: ") + dev_name[k];
  toast(t.c_str());
  close_pl_box();
}
static void ev_track(lv_event_t *e) {   // utwór: odtwarzaj playlistę od tego miejsca
  int pos = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_target(e));
  if (cur_pl < 0) return;
  String cmd = "plpos:" + String(pos) + ":" + pl_uri[cur_pl];
  spotify_cmd(cmd.c_str());
  int k = pos - tr_offset;
  String t = T("Odtwarzam: ", "Playing: ") + (k >= 0 && k < TR_PAGE ? tr_name[k] : pl_name[cur_pl]);
  toast(t.c_str());
  close_pl_box();
}
static lv_obj_t *row_btn(lv_obj_t *parent, int h, uint32_t bg);
static void row_text(lv_obj_t *b, const char *txt, uint32_t col, int y, int w = 390);
static const char *REP_PL[] = {"wyłączone", "playlista", "jeden utwór"}, *REP_EN[] = {"off", "playlist", "one track"};
#define REP_TXT (g_lang ? REP_EN : REP_PL)
static String menu_label(int a) {
  if (a >= M_SETITEM) return set_label_cb ? set_label_cb(a - M_SETITEM) : String();
  switch (a) {
    case 0: return T("Playlisty", "Playlists");
    case 1: return T("Ostatnio słuchane", "Recently played");
    case 2: return T("Kolejka", "Queue");
    case 3: return T("Urządzenia", "Devices");
    case 4: {
      if (!sleep_until) return T("Wyłącznik czasowy: wył.", "Sleep timer: off");
      uint32_t left = (sleep_until - millis()) / 60000 + 1;
      return T("Wyłącznik czasowy: ", "Sleep timer: ") + String(left) + " min";
    }
    case 5: return String(T("Powtarzanie: ", "Repeat: ")) + REP_TXT[repeat_mode];
    case 6: return String(T("Losowo: ", "Shuffle: ")) + (shuffle_on ? T("włączone", "on") : T("wyłączone", "off"));
    case 7: return T("Album: ", "Album: ") + cur_album_name;
    case 8: return T("Wykonawca: ", "Artist: ") + cur_artist_name;
    case 9: return T("Kod QR do ustawień", "Settings QR code");
    case 10: return T("Informacje", "About");
    case 11: return T("Dodaj do playlisty", "Add to playlist");
    case 12: return T("Często pomijane", "Often skipped");
    case 14: return T("Radio: ", "Radio: ") + cur_artist_name;
    case M_NOW: return cur_title.length() ? String(T("Teraz gra: ", "Now playing: ")) + cur_title : String(T("Teraz gra", "Now playing"));
    case M_LIB: return T("Biblioteka", "Library");
    case M_SET: return T("Ustawienia", "Settings");
    case M_PLAY: return T("Odtwarzanie", "Playback");
    case M_LIKE: return liked == 1 ? T("Usuń z polubionych", "Remove from Liked Songs") : T("Dodaj do polubionych", "Add to Liked Songs");
    case 13: return String(T("Pokrętło głośności: ", "Volume dial: ")) + (twist_get_cb && twist_get_cb() ? T("włączone", "on") : T("zablokowane", "locked"));
  }
  return "";
}
static const int TIMER_MIN[] = {0, 15, 30, 45, 60, 90};
static void ev_menu(lv_event_t *e) {
  lv_obj_t *b = (lv_obj_t *)lv_event_get_target(e);
  int a = (int)(intptr_t)lv_obj_get_user_data(b);
  if (view == V_TIMER) {   // wybór czasu wyłącznika
    int m = TIMER_MIN[a];
    sleep_until = m ? millis() + m * 60000UL : 0;
    char t[48];
    if (m) snprintf(t, sizeof(t), T("Pauza za %d min", "Pause in %d min"), m); else strcpy(t, T("Wyłącznik czasowy wyłączony", "Sleep timer off"));
    toast(t);
    lv_async_call(menu_async, NULL);
    return;
  }
  if (a >= M_SETITEM) {   // ustawienie: przełącz w miejscu (zapis i zastosowanie robi program główny)
    if (set_act_cb) set_act_cb(a - M_SETITEM);
    lv_label_set_text(lv_obj_get_child(b, 0), menu_label(a).c_str());
    return;
  }
  if (a == M_NOW || a == M_LIB || a == M_SET || a == M_PLAY) { mgrp = a - M_NOW + 1; lv_async_call(menu_async, NULL); return; }
  if (a == M_LIKE) {
    if (liked < 0) return;
    liked = !liked;
    like_cmd_t = millis();
    like_badge_update();
    spotify_cmd("like");
    toast(liked ? T("Dodano do polubionych", "Added to Liked Songs") : T("Usunięto z polubionych", "Removed from Liked Songs"));
    lv_label_set_text(lv_obj_get_child(b, 0), menu_label(a).c_str());
    return;
  }
  if (a == 10) { lv_async_call(open_list_async, (void *)(intptr_t)V_INFO); return; }
  if (a == 11) { lv_async_call(open_list_async, (void *)(intptr_t)V_ADDPL); return; }
  if (a == 12) { lv_async_call(open_list_async, (void *)(intptr_t)V_SKIPS); return; }
  if (a <= 4) { lv_async_call(open_list_async, (void *)(intptr_t)(a == 0 ? V_PL : a == 1 ? V_RECENT : a == 2 ? V_QUEUE : a == 3 ? V_DEV : V_TIMER)); return; }
  if (a == 9) {   // kod QR z adresem strony ustawień
    close_pl_box();
    if (qr_cb) qr_cb();
    return;
  }
  if (a == 14) {   // radio artysty: jego utwory losowo, potem Autoodtwarzanie Spotify
    spotify_cmd("radio");
    shuffle_on = true;
    String t = T("Radio: ", "Radio: ") + cur_artist_name + T(" (losowo)", " (shuffled)");
    toast(t.c_str());
    close_pl_box();
    return;
  }
  if (a == 7 || a == 8) {
    spotify_cmd(a == 7 ? "album" : "artist");
    String t = T("Odtwarzam: ", "Playing: ") + (a == 7 ? cur_album_name : cur_artist_name);
    toast(t.c_str());
    close_pl_box();
    return;
  }
  if (a == 5) {
    repeat_mode = (repeat_mode + 1) % 3;
    rep_cmd_t = millis();
    static const char *RS[] = {"repeat:off", "repeat:context", "repeat:track"};
    spotify_cmd(RS[repeat_mode]);
  } else if (a == 6) {
    shuffle_on = !shuffle_on;
    spotify_cmd(shuffle_on ? "shuffle:1" : "shuffle:0");  } else if (a == 13) {
    if (twist_toggle_cb) twist_toggle_cb();
  }
  lv_label_set_text(lv_obj_get_child(b, 0), menu_label(a).c_str());   // zmiana w miejscu
}
static void build_menu() {
  if (view == V_TIMER) {
    for (int i = 0; i < 6; i++) {
      lv_obj_t *b = row_btn(pl_list, 68, 0x1C1C1E);
      lv_obj_set_user_data(b, (void *)(intptr_t)i);
      lv_obj_add_event_cb(b, ev_menu, LV_EVENT_CLICKED, NULL);
      String t = TIMER_MIN[i] ? String(TIMER_MIN[i]) + " min" : String(T("Wyłącz", "Off"));
      row_text(b, t.c_str(), COL_TEXT, 0);
    }
    return;
  }
  // menu w grupach: najpierw krótka lista, dodatkowe opcje dopiero po wejściu w grupę
  static const int G_MAIN[] = {M_NOW, M_LIB, M_PLAY, 3, M_SET, 10, -1};
  static const int G_NOW[] = {7, 8, 14, 11, M_LIKE, -1};   // bieżący utwór
  static const int G_PLAY[] = {6, 5, 4, -1};                // losowo, powtarzanie, wyłącznik czasowy
  static const int G_LIB[] = {0, 1, 2, 12, -1};
  static int G_SET[24];   // ustawienia z programu głównego + kod QR
  {
    int n = 0, cnt = set_count_cb ? set_count_cb() : 0;
    if (!set_count_cb && twist_get_cb) G_SET[n++] = 13;
    for (int k = 0; k < cnt && n < 22; k++) G_SET[n++] = M_SETITEM + k;
    G_SET[n++] = 9;
    G_SET[n] = -1;
  }
  static const int *const G[] = {G_MAIN, G_NOW, G_LIB, G_SET, G_PLAY};
  for (const int *p = G[mgrp]; *p >= 0; p++) {
    int i = *p;
    if ((i == 7 && !cur_album_name.length()) || ((i == 8 || i == 14) && !cur_artist_name.length()) || ((i == 11 || i == M_LIKE) && liked < 0) || (i == 13 && !twist_get_cb)) continue;
    bool grp = i == M_NOW || i == M_LIB || i == M_SET || i == M_PLAY;
    bool track = i == M_NOW || i == 7 || i == 8 || i == 11 || i == 14 || i == M_LIKE;   // dotyczy bieżącego utworu – zielone tło
    lv_obj_t *b = row_btn(pl_list, 68, track ? 0x14301F : 0x1C1C1E);
    lv_obj_set_user_data(b, (void *)(intptr_t)i);
    lv_obj_add_event_cb(b, ev_menu, LV_EVENT_CLICKED, NULL);
    row_text(b, menu_label(i).c_str(), COL_TEXT, 0, grp ? 340 : 390);
    if (grp) {   // strzałka: ta pozycja otwiera podmenu
      lv_obj_t *ar = lv_label_create(b);
      lv_obj_set_style_text_font(ar, &lv_font_montserrat_32, 0);
      lv_obj_set_style_text_color(ar, lv_color_hex(0x6E6E73), 0);
      lv_label_set_text(ar, LV_SYMBOL_RIGHT);
      lv_obj_align(ar, LV_ALIGN_RIGHT_MID, 0, 0);
    }
  }
}


// ---- skróty: do 4 przypiętych playlist, otwierane dotknięciem okładki
static void sc_load() {
  Preferences p;
  p.begin("sc", true);
  for (int i = 0; i < SC_MAX; i++) {
    sc_name[i] = p.getString(("n" + String(i)).c_str(), "");
    sc_uri[i] = p.getString(("u" + String(i)).c_str(), "");
  }
  p.end();
}
static void sc_save() {
  Preferences p;
  p.begin("sc", false);
  for (int i = 0; i < SC_MAX; i++) {
    p.putString(("n" + String(i)).c_str(), sc_name[i]);
    p.putString(("u" + String(i)).c_str(), sc_uri[i]);
  }
  p.end();
}
static void sc_build();
static void sc_rebuild_async(void *) { sc_build(); }
static void sc_close_async(void *) {
  if (sc_box) { lv_obj_delete(sc_box); sc_box = nullptr; }   // panel tylko na czas używania – RAM
}
static void ev_sc_tile(lv_event_t *e) {
  if (lv_indev_get_gesture_dir(lv_indev_active()) != LV_DIR_NONE) return;
  int k = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_target(e));
  if (k < 0 || k >= SC_MAX || !sc_uri[k].length()) return;
  String c = "pl:" + sc_uri[k];
  spotify_cmd(c.c_str());
  String t = T("Odtwarzam: ", "Playing: ") + sc_name[k];
  toast(t.c_str());
  lv_async_call(sc_close_async, NULL);
}
static void ev_sc_unpin(lv_event_t *e) {
  int k = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_target(e));
  if (k < 0 || k >= SC_MAX) return;
  for (int i = k; i < SC_MAX - 1; i++) { sc_name[i] = sc_name[i + 1]; sc_uri[i] = sc_uri[i + 1]; }
  sc_name[SC_MAX - 1] = sc_uri[SC_MAX - 1] = "";
  sc_save();
  toast(T("Odpięto skrót", "Shortcut removed"));
  lv_async_call(sc_rebuild_async, NULL);
}
static void ev_sc_close(lv_event_t *) { lv_async_call(sc_close_async, NULL); }
static void sc_build() {
  if (!sc_box) return;
  lv_obj_clean(sc_grid);
  int n = 0;
  static const uint32_t COLS[] = {0x1DB954, 0x2D46B9, 0xB02E78, 0xE8791E};
  for (int i = 0; i < SC_MAX; i++) {
    if (!sc_uri[i].length()) continue;
    lv_obj_t *b = lv_button_create(sc_grid);
    lv_obj_set_size(b, 196, 150);
    lv_obj_set_style_radius(b, 18, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(COLS[i]), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
    lv_obj_set_style_pad_all(b, 14, 0);
    lv_obj_set_user_data(b, (void *)(intptr_t)i);
    lv_obj_add_event_cb(b, ev_sc_tile, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(b, ev_sc_unpin, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_t *t = lv_label_create(b);
    lv_obj_set_width(t, LV_PCT(100));
    lv_obj_set_style_text_font(t, &font_pl_22, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0xFFFFFF), 0);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_label_set_text(t, sc_name[i].c_str());
    lv_obj_align(t, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    n++;
  }
  if (!n) {
    lv_obj_t *t = lv_label_create(sc_grid);
    lv_obj_set_width(t, 400);
    lv_obj_add_style(t, &st_dim, 0);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_label_set_text(t, T("Brak skrótów.\n\nOtwórz Menu → Playlisty i przytrzymaj playlistę, aby ją tu przypiąć.", "No shortcuts yet.\n\nOpen Menu → Playlists and hold a playlist to pin it here."));
  }
}
static void sc_open() {
  if (sc_box) return;
  sc_box = lv_obj_create(scr);
  lv_obj_set_size(sc_box, 480, 480);
  lv_obj_center(sc_box);
  lv_obj_set_style_bg_color(sc_box, lv_color_hex(0x000000), 0);
  lv_obj_set_style_border_width(sc_box, 0, 0);
  lv_obj_set_style_radius(sc_box, 0, 0);
  lv_obj_set_style_pad_all(sc_box, 0, 0);
  lv_obj_clear_flag(sc_box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(sc_box, LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_add_event_cb(sc_box, ev_sc_close, LV_EVENT_GESTURE, NULL);   // dowolny ruch palcem zamyka
  lv_obj_t *t = lv_label_create(sc_box);
  lv_obj_set_style_text_font(t, &font_pl_30, 0);
  lv_obj_set_style_text_color(t, lv_color_hex(COL_TEXT), 0);
  lv_label_set_text(t, T("Skróty", "Shortcuts"));
  lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 22);
  lv_obj_t *x = lv_button_create(sc_box);
  lv_obj_set_size(x, 64, 64);
  lv_obj_align(x, LV_ALIGN_TOP_LEFT, 16, 10);
  lv_obj_set_style_radius(x, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(x, lv_color_hex(0x1C1C1E), 0);
  lv_obj_set_style_shadow_width(x, 0, 0);
  lv_obj_add_event_cb(x, ev_sc_close, LV_EVENT_CLICKED, NULL);
  lv_obj_t *xl = lv_label_create(x);
  lv_obj_set_style_text_font(xl, &lv_font_montserrat_32, 0);
  lv_obj_set_style_text_color(xl, lv_color_hex(COL_TEXT), 0);
  lv_label_set_text(xl, LV_SYMBOL_LEFT);
  lv_obj_center(xl);
  sc_grid = lv_obj_create(sc_box);
  lv_obj_set_size(sc_grid, 440, 340);
  lv_obj_align(sc_grid, LV_ALIGN_TOP_MID, 0, 96);
  lv_obj_set_style_bg_opa(sc_grid, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(sc_grid, 0, 0);
  lv_obj_set_style_pad_all(sc_grid, 6, 0);
  lv_obj_set_style_pad_gap(sc_grid, 16, 0);
  lv_obj_set_flex_flow(sc_grid, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_flex_align(sc_grid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_clear_flag(sc_grid, LV_OBJ_FLAG_SCROLLABLE);
  sc_build();
}
// podwójne stuknięcie w okładkę: polub + serce; pojedyncze (po chwili): skróty
static lv_timer_t *art_tap_tm = nullptr;
static void art_single(lv_timer_t *) { art_tap_tm = nullptr; sc_open(); }
static void heart_anim_scale(void *o, int32_t v) { lv_obj_set_style_transform_scale((lv_obj_t *)o, v, 0); }
static void heart_anim_opa(void *o, int32_t v) { lv_obj_set_style_opa((lv_obj_t *)o, v, 0); }
static void heart_anim_done(lv_anim_t *a) { lv_obj_delete_async((lv_obj_t *)a->var); }
static void heart_burst() {
  lv_obj_t *h = lv_label_create(scr);
  lv_obj_set_style_text_font(h, &font_heart, 0);
  lv_obj_set_style_text_color(h, lv_color_hex(COL_ACCENT), 0);
  lv_label_set_text(h, SYM_HEART);
  lv_obj_align(h, LV_ALIGN_TOP_MID, 0, 46 + MUSIC_ART_SIZE / 2 - 18);
  lv_obj_set_style_transform_pivot_x(h, LV_PCT(50), 0);
  lv_obj_set_style_transform_pivot_y(h, LV_PCT(50), 0);
  lv_obj_clear_flag(h, LV_OBJ_FLAG_CLICKABLE);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, h);
  lv_anim_set_values(&a, 128, 700);
  lv_anim_set_duration(&a, 650);
  lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
  lv_anim_set_exec_cb(&a, heart_anim_scale);
  lv_anim_start(&a);
  lv_anim_set_values(&a, 255, 0);
  lv_anim_set_delay(&a, 250);
  lv_anim_set_duration(&a, 450);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
  lv_anim_set_exec_cb(&a, heart_anim_opa);
  lv_anim_set_completed_cb(&a, heart_anim_done);
  lv_anim_start(&a);
}
static void ev_art(lv_event_t *) {
  if (lv_indev_get_gesture_dir(lv_indev_active()) != LV_DIR_NONE) return;   // to był gest, nie dotknięcie
  if (art_tap_tm) {   // drugie stuknięcie
    lv_timer_delete(art_tap_tm);
    art_tap_tm = nullptr;
    if (liked < 0) return;   // odcinek podcastu / nic nie gra
    // podwójne stuknięcie przełącza polubienie (serce po prawej zastąpił przycisk głośności)
    liked = !liked;
    like_cmd_t = millis();
    if (liked) heart_burst();
    like_badge_update();
    spotify_cmd("like");
    toast(liked ? T("Dodano do polubionych", "Added to Liked Songs") : T("Usunięto z polubionych", "Removed from Liked Songs"));
    return;
  }
  art_tap_tm = lv_timer_create(art_single, 330, NULL);
  lv_timer_set_repeat_count(art_tap_tm, 1);
}
static void ev_pl_pin(lv_event_t *e) {   // przytrzymanie playlisty: przypnij do skrótów
  int i = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_target(e));
  if (i < 0 || i >= pl_count) return;
  for (int k = 0; k < SC_MAX; k++)
    if (sc_uri[k] == pl_uri[i]) { toast(T("Ta playlista już jest w skrótach", "This playlist is already pinned")); return; }
  int k = 0;
  while (k < SC_MAX && sc_uri[k].length()) k++;
  if (k == SC_MAX) { toast(T("Masz już 4 skróty – odepnij któryś", "You already have 4 shortcuts – unpin one")); return; }
  sc_name[k] = pl_name[i];
  sc_uri[k] = pl_uri[i];
  sc_save();
  toast(T("Przypięto do skrótów (dotknij okładki)", "Pinned to shortcuts (tap the cover)"));
}

// przewijanie utworu: przeciągnij lub dotknij pasek postępu
static uint32_t bar_pos_from_touch() {
  lv_point_t pt;
  lv_indev_get_point(lv_indev_active(), &pt);
  lv_area_t a;
  lv_obj_get_coords(bar, &a);
  int32_t x = pt.x - a.x1, w = lv_area_get_width(&a);
  if (x < 0) x = 0;
  if (x > w) x = w;
  return (uint64_t)dur_ms * x / (w ? w : 1);
}
static void ev_bar(lv_event_t *e) {
  if (!dur_ms) return;
  lv_event_code_t c = lv_event_get_code(e);
  uint32_t p = bar_pos_from_touch();
  char b[24];
  if (c == LV_EVENT_PRESSING) {
    seeking = true;
    lv_bar_set_value(bar, (int32_t)(p / 1000), LV_ANIM_OFF);
    fmt_time(b, p);
    lv_label_set_text(lbl_pos, b);
  } else if (c == LV_EVENT_RELEASED) {
    seeking = false;
    pos_ms = p;
    pos_base_t = millis();
    seek_cmd_t = millis();
    snprintf(b, sizeof(b), "seek:%lu", (unsigned long)p);
    spotify_cmd(b);
  }
}

static void ev_more(lv_event_t *e) {
  int off = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_target(e));
  if (cur_pl >= 0) load_tracks(off);
}

// gesty: lewo = następny, prawo = poprzedni, góra/dół = głośność ±10 %
static int sc_cur = -1;   // ostatnio włączony skrót (gest po okładce)
static void ev_gesture(lv_event_t *) {
  lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
  lv_obj_t *from = lv_indev_get_active_obj();
  bool on_art = from == img_art || from == art_ph;
  int nsc = 0;
  for (int i = 0; i < SC_MAX; i++) if (sc_uri[i].length()) nsc++;
  if (on_art && nsc && (d == LV_DIR_LEFT || d == LV_DIR_RIGHT)) {   // gest po okładce: przełącz skrót
    sc_cur = (sc_cur + (d == LV_DIR_LEFT ? 1 : nsc - 1)) % nsc;
    if (sc_cur < 0) sc_cur = 0;
    String c = "pl:" + sc_uri[sc_cur];
    spotify_cmd(c.c_str());
    String t = String(d == LV_DIR_LEFT ? "» " : "« ") + sc_name[sc_cur] + "  (" + (sc_cur + 1) + "/" + nsc + ")";
    toast(t.c_str());
    return;
  }
  if (d == LV_DIR_LEFT) { ui_skip(true); toast(T("Następny »", "Next »")); }
  else if (d == LV_DIR_RIGHT) { ui_skip(false); toast(T("« Poprzedni", "« Previous")); }
  else if (d == LV_DIR_TOP || d == LV_DIR_BOTTOM) {
    if (cur_vol < 0) { toast(T("Tego urządzenia nie da się ściszać", "This device has no volume control")); return; }
    cur_vol += d == LV_DIR_TOP ? 10 : -10;
    if (cur_vol > 100) cur_vol = 100;
    if (cur_vol < 0) cur_vol = 0;
    vol_cmd_t = millis();
    char b[24];
    sprintf(b, "vol:%d", cur_vol);
    spotify_cmd(b);
    sprintf(b, "%d%%", cur_vol);
    lv_bar_set_value(vol_bar, cur_vol, LV_ANIM_OFF);
    lv_label_set_text(vol_lbl, b);
    lv_obj_clear_flag(vol_bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(vol_lbl, LV_OBJ_FLAG_HIDDEN);
    vol_show_until = millis() + 1600;
  }
}

static void clock_update();
static void vol_arc_tick();
static void tick_cb(lv_timer_t *) {
  vol_arc_tick();
  bubble_tick();
  if (sleep_until && (int32_t)(millis() - sleep_until) >= 0) {   // wyłącznik czasowy
    sleep_until = 0;
    spotify_cmd("pause");
    toast(T("Wyłącznik czasowy – pauza", "Sleep timer – paused"));
  }
  clock_update();
  if (vol_show_until && (int32_t)(millis() - vol_show_until) >= 0) {
    vol_show_until = 0;
    lv_obj_add_flag(vol_bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(vol_lbl, LV_OBJ_FLAG_HIDDEN);
  }
  String st = status_text;
  if (sleep_until) st += "  · " + String((sleep_until - millis()) / 60000 + 1) + " min";
  if ((int32_t)(millis() - note_until) >= 0 && strcmp(lv_label_get_text(lbl_app), st.c_str()) != 0) {
    lv_label_set_text(lbl_app, st.c_str());
    lv_obj_set_style_text_color(lbl_app, lv_color_hex(status_color), 0);
  }
  if (dur_ms == 0 || seeking) return;
  uint32_t p = pos_ms + (playing ? millis() - pos_base_t : 0);
  if (p > dur_ms) p = dur_ms;
  lv_bar_set_value(bar, (int32_t)(p / 1000), LV_ANIM_OFF);
  char b[12];
  fmt_time(b, p);
  if (strcmp(lv_label_get_text(lbl_pos), b)) lv_label_set_text(lbl_pos, b);   // co 500 ms, ale tekst zmienia się co 1 s
}

// ------------------------------------------------------------------ budowa ekranu

static lv_obj_t *round_btn(int size, const char *sym, uint32_t bg, lv_event_cb_t cb, lv_obj_t **lbl_out) {
  // duże okrągłe przyciski z ikonami 48 px
  lv_obj_t *b = lv_button_create(scr);
  lv_obj_set_size(b, size, size);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_ext_click_area(b, 10);
  lv_obj_set_style_bg_color(b, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
  lv_obj_t *l = lv_label_create(b);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
  lv_label_set_text(l, sym);
  lv_obj_center(l);
  if (lbl_out) *lbl_out = l;
  return b;
}

static lv_obj_t *label(const lv_font_t *f, uint32_t col, int w) {
  lv_obj_t *l = lv_label_create(scr);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
  if (w) {
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  }
  lv_label_set_text(l, "");
  return l;
}

static void init_styles() {
  lv_style_init(&st_row);
  lv_style_set_radius(&st_row, 14);
  lv_style_set_bg_color(&st_row, lv_color_hex(0x1C1C1E));
  lv_style_set_shadow_width(&st_row, 0);
  lv_style_set_pad_hor(&st_row, 16);
  lv_style_init(&st_row_pr);
  lv_style_set_bg_color(&st_row_pr, lv_color_hex(0x3A3A3C));
  lv_style_init(&st_txt);
  lv_style_set_text_font(&st_txt, &font_pl_22);
  lv_style_set_text_color(&st_txt, lv_color_hex(COL_TEXT));
  lv_style_init(&st_dim);
  lv_style_set_text_font(&st_dim, &font_pl_22);
  lv_style_set_text_color(&st_dim, lv_color_hex(COL_DIM));
  lv_style_init(&st_num);
  lv_style_set_text_font(&st_num, &font_pl_22);
  lv_style_set_text_color(&st_num, lv_color_hex(0x5A5A5E));
}

void music_ui_init() {
  Lock l;
  hint = T("Włącz muzykę w Spotify", "Play something on Spotify");
  status_text = T("Łączenie…", "Connecting…");
  init_styles();
  sc_load();
  scr = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(scr, ev_gesture, LV_EVENT_GESTURE, NULL);

  lbl_app = label(&font_pl_22, COL_DIM, 250);
  lv_obj_set_height(lbl_app, 30);                       // jedna linia – nie wchodzi pod okładkę
  lv_label_set_long_mode(lbl_app, LV_LABEL_LONG_SCROLL_CIRCULAR);
  lv_obj_align(lbl_app, LV_ALIGN_TOP_MID, 0, 12);
  lv_label_set_text(lbl_app, status_text.c_str());

  // sygnał Wi-Fi: 4 słupki
  for (int i = 0; i < 4; i++) {
    wifi_bar[i] = lv_obj_create(scr);
    lv_obj_set_size(wifi_bar[i], 6, 6 + i * 5);
    lv_obj_align(wifi_bar[i], LV_ALIGN_TOP_LEFT, 30 + i * 9, 36 - (6 + i * 5));
    lv_obj_set_style_radius(wifi_bar[i], 2, 0);
    lv_obj_set_style_border_width(wifi_bar[i], 0, 0);
    lv_obj_set_style_bg_color(wifi_bar[i], lv_color_hex(0x3A3A3C), 0);
    lv_obj_clear_flag(wifi_bar[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(wifi_bar[i], LV_OBJ_FLAG_SCROLLABLE);
  }

  // bateria: procent + ikonka
  lbl_bat = label(&font_pl_22, COL_TEXT, 0);
  lv_obj_align(lbl_bat, LV_ALIGN_TOP_RIGHT, -26, 12);
  bat_body = lv_obj_create(scr);
  lv_obj_set_size(bat_body, 30, 16);
  lv_obj_set_style_radius(bat_body, 3, 0);
  lv_obj_set_style_bg_opa(bat_body, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(bat_body, 2, 0);
  lv_obj_set_style_border_color(bat_body, lv_color_hex(COL_DIM), 0);
  lv_obj_set_style_pad_all(bat_body, 2, 0);
  lv_obj_clear_flag(bat_body, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(bat_body, LV_OBJ_FLAG_SCROLLABLE);
  bat_fill = lv_obj_create(bat_body);
  lv_obj_set_style_radius(bat_fill, 1, 0);
  lv_obj_set_style_border_width(bat_fill, 0, 0);
  lv_obj_set_size(bat_fill, 0, LV_PCT(100));
  lv_obj_align(bat_fill, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_clear_flag(bat_fill, LV_OBJ_FLAG_CLICKABLE);
  bat_nub = lv_obj_create(scr);
  lv_obj_set_size(bat_nub, 3, 7);
  lv_obj_set_style_radius(bat_nub, 1, 0);
  lv_obj_set_style_border_width(bat_nub, 0, 0);
  lv_obj_set_style_bg_color(bat_nub, lv_color_hex(COL_DIM), 0);
  lv_obj_clear_flag(bat_nub, LV_OBJ_FLAG_CLICKABLE);
  lbl_chg = lv_label_create(scr);
  lv_obj_set_style_text_font(lbl_chg, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(lbl_chg, lv_color_hex(0xF5C542), 0);
  lv_label_set_text(lbl_chg, LV_SYMBOL_CHARGE);
  lv_obj_add_flag(lbl_chg, LV_OBJ_FLAG_HIDDEN);

  // okładka 192x192, 1:1
  art_ph = lv_obj_create(scr);
  lv_obj_set_size(art_ph, ART, ART);
  lv_obj_align(art_ph, LV_ALIGN_TOP_MID, 0, 46);
  lv_obj_set_style_radius(art_ph, 14, 0);
  lv_obj_set_style_bg_color(art_ph, lv_color_hex(0x1C1C1E), 0);
  lv_obj_set_style_border_width(art_ph, 0, 0);
  lv_obj_clear_flag(art_ph, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(art_ph, ev_art, LV_EVENT_SHORT_CLICKED, NULL);   // dotknięcie: skróty; gesty idą dalej do ekranu
  lv_obj_t *note = lv_label_create(art_ph);
  lv_obj_set_style_text_font(note, &lv_font_montserrat_32, 0);
  lv_obj_set_style_text_color(note, lv_color_hex(0x5A5A5E), 0);
  lv_label_set_text(note, LV_SYMBOL_AUDIO);
  lv_obj_center(note);

  memset(&art_dsc, 0, sizeof(art_dsc));
  art_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
  art_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
  art_dsc.header.w = ART;
  art_dsc.header.h = ART;
  art_dsc.header.stride = ART * 2;
  art_dsc.data_size = sizeof(art_buf);
  art_dsc.data = art_buf;
  img_art = lv_image_create(scr);
  lv_obj_align(img_art, LV_ALIGN_TOP_MID, 0, 46);
  lv_obj_add_flag(img_art, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(img_art, ev_art, LV_EVENT_SHORT_CLICKED, NULL);
  lv_obj_add_flag(img_art, LV_OBJ_FLAG_HIDDEN);
  like_badge = lv_obj_create(img_art);   // dziecko okładki: chowa się i przesuwa razem z nią
  lv_obj_remove_style_all(like_badge);
  lv_obj_set_size(like_badge, 26, 26);
  lv_obj_set_style_radius(like_badge, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(like_badge, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(like_badge, LV_OPA_60, 0);
  lv_obj_clear_flag(like_badge, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(like_badge, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_align(like_badge, LV_ALIGN_BOTTOM_RIGHT, -5, -5);
  lv_obj_t *hi = lv_image_create(like_badge);
  lv_image_set_src(hi, &heart_dsc);
  lv_obj_set_style_image_recolor(hi, lv_color_hex(COL_ACCENT), 0);
  lv_obj_set_style_image_recolor_opa(hi, LV_OPA_COVER, 0);
  lv_obj_clear_flag(hi, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_align(hi, LV_ALIGN_CENTER, 0, 1);
  lv_obj_add_flag(like_badge, LV_OBJ_FLAG_HIDDEN);

  lbl_title = label(&font_pl_30, COL_TEXT, 420);
  lv_label_set_long_mode(lbl_title, LV_LABEL_LONG_SCROLL_CIRCULAR);
  lv_obj_align(lbl_title, LV_ALIGN_TOP_MID, 0, 202);
  lv_label_set_text(lbl_title, T("Nic nie gra", "Nothing playing"));

  lbl_artist = label(&font_pl_22, COL_DIM, 420);
  lv_label_set_long_mode(lbl_artist, LV_LABEL_LONG_DOT);
  lv_obj_align(lbl_artist, LV_ALIGN_TOP_MID, 0, 240);
  lv_label_set_text(lbl_artist, hint.c_str());

  bar = lv_bar_create(scr);
  lv_obj_set_size(bar, 280, 6);
  lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 290);
  lv_obj_set_style_bg_color(bar, lv_color_hex(0x2C2C2E), LV_PART_MAIN);
  lv_obj_set_style_bg_color(bar, lv_color_hex(COL_TEXT), LV_PART_INDICATOR);
  lv_bar_set_range(bar, 0, 1);
  lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(bar, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(bar, LV_OBJ_FLAG_GESTURE_BUBBLE);   // przeciąganie paska nie zmienia utworu
  lv_obj_set_ext_click_area(bar, 22);
  lv_obj_add_event_cb(bar, ev_bar, LV_EVENT_PRESSING, NULL);
  lv_obj_add_event_cb(bar, ev_bar, LV_EVENT_RELEASED, NULL);
  // liczniki czasu o stałej szerokości po obu stronach paska (nie nachodzą na niego)
  lbl_pos = label(&font_pl_22, COL_DIM, 0);
  lv_obj_set_width(lbl_pos, 64);
  lv_obj_set_style_text_align(lbl_pos, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_align_to(lbl_pos, bar, LV_ALIGN_OUT_LEFT_MID, -10, 0);
  lbl_dur = label(&font_pl_22, COL_DIM, 0);
  lv_obj_set_width(lbl_dur, 64);
  lv_obj_set_style_text_align(lbl_dur, LV_TEXT_ALIGN_LEFT, 0);
  lv_obj_align_to(lbl_dur, bar, LV_ALIGN_OUT_RIGHT_MID, 10, 0);

  lv_obj_t *prev = round_btn(104, LV_SYMBOL_PREV, 0x1C1C1E, ev_prev, NULL);
  lv_obj_align(prev, LV_ALIGN_BOTTOM_MID, -146, -30);
  lv_obj_t *play = round_btn(128, LV_SYMBOL_PLAY, COL_ACCENT, ev_play, &lbl_play);
  lv_obj_align(play, LV_ALIGN_BOTTOM_MID, 0, -18);
  lv_obj_t *next = round_btn(104, LV_SYMBOL_NEXT, 0x1C1C1E, ev_next, NULL);
  lv_obj_align(next, LV_ALIGN_BOTTOM_MID, 146, -30);

  // pełnoekranowa instrukcja (konfiguracja, logowanie)
  overlay = lv_obj_create(scr);
  lv_obj_set_size(overlay, 480, 480);
  lv_obj_center(overlay);
  lv_obj_set_style_bg_color(overlay, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(overlay, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(overlay, 0, 0);
  lv_obj_set_style_radius(overlay, 0, 0);
  lv_obj_set_style_pad_all(overlay, 30, 0);
  lv_obj_clear_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(overlay, LV_OBJ_FLAG_GESTURE_BUBBLE);
  ov_title = lv_label_create(overlay);
  lv_obj_set_style_text_font(ov_title, &font_pl_30, 0);
  lv_obj_set_style_text_color(ov_title, lv_color_hex(COL_ACCENT), 0);
  lv_obj_set_width(ov_title, LV_PCT(100));
  lv_obj_align(ov_title, LV_ALIGN_TOP_LEFT, 0, 20);
  ov_body = lv_label_create(overlay);
  lv_obj_set_style_text_font(ov_body, &font_pl_22, 0);
  lv_obj_set_style_text_color(ov_body, lv_color_hex(COL_TEXT), 0);
  lv_obj_set_width(ov_body, LV_PCT(100));
  lv_label_set_long_mode(ov_body, LV_LABEL_LONG_WRAP);
  lv_obj_align(ov_body, LV_ALIGN_TOP_LEFT, 0, 76);
  lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);

  // przycisk "Playlisty" po lewej stronie okładki
  lv_obj_t *plb = pl_btn = lv_button_create(scr);
  lv_obj_set_size(plb, 72, 72);
  lv_obj_align(plb, LV_ALIGN_TOP_LEFT, 52, 82);
  lv_obj_set_style_radius(plb, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(plb, lv_color_hex(0x1C1C1E), 0);
  lv_obj_set_style_bg_color(plb, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
  lv_obj_set_style_shadow_width(plb, 0, 0);
  lv_obj_set_ext_click_area(plb, 10);
  lv_obj_add_event_cb(plb, ev_pl_open, LV_EVENT_CLICKED, NULL);
  lv_obj_t *pll = lv_label_create(plb);
  lv_obj_set_style_text_font(pll, &lv_font_montserrat_32, 0);
  lv_obj_set_style_text_color(pll, lv_color_hex(COL_ACCENT), 0);
  lv_label_set_text(pll, LV_SYMBOL_LIST);
  lv_obj_center(pll);
  lv_obj_add_flag(plb, LV_OBJ_FLAG_HIDDEN);   // widoczny dopiero po połączeniu ze Spotify (menu)

  // suwak głośności pokazywany przy geście góra/dół
  vol_bar = lv_bar_create(scr);
  lv_obj_set_size(vol_bar, 16, 220);
  lv_obj_align(vol_bar, LV_ALIGN_RIGHT_MID, -20, 0);
  lv_bar_set_range(vol_bar, 0, 100);
  lv_obj_set_style_bg_color(vol_bar, lv_color_hex(0x2C2C2E), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(vol_bar, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(vol_bar, lv_color_hex(COL_ACCENT), LV_PART_INDICATOR);
  lv_obj_add_flag(vol_bar, LV_OBJ_FLAG_HIDDEN);
  vol_lbl = label(&font_pl_22, COL_TEXT, 0);
  lv_obj_align(vol_lbl, LV_ALIGN_RIGHT_MID, -10, -136);
  lv_obj_add_flag(vol_lbl, LV_OBJ_FLAG_HIDDEN);

  // głośność po prawej stronie okładki: dotknięcie otwiera duży suwak z procentem
  vol_btn = lv_button_create(scr);
  lv_obj_set_size(vol_btn, 72, 72);
  lv_obj_align(vol_btn, LV_ALIGN_TOP_RIGHT, -52, 82);
  lv_obj_set_style_radius(vol_btn, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(vol_btn, lv_color_hex(0x1C1C1E), 0);
  lv_obj_set_style_bg_color(vol_btn, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
  lv_obj_set_style_shadow_width(vol_btn, 0, 0);
  lv_obj_set_ext_click_area(vol_btn, 10);
  lv_obj_add_event_cb(vol_btn, ev_vol_btn, LV_EVENT_CLICKED, NULL);
  lv_obj_t *vbl = lv_label_create(vol_btn);
  lv_obj_set_style_text_font(vbl, &lv_font_montserrat_32, 0);
  lv_obj_set_style_text_color(vbl, lv_color_hex(COL_TEXT), 0);
  lv_label_set_text(vbl, LV_SYMBOL_VOLUME_MAX);
  lv_obj_center(vbl);
  lv_obj_add_flag(vol_btn, LV_OBJ_FLAG_HIDDEN);   // jak menu: widoczny po połączeniu ze Spotify

  // panel menu (Playlisty, historia, kolejka, urządzenia…)
  pl_box = lv_obj_create(scr);
  lv_obj_set_size(pl_box, 480, 480);
  lv_obj_center(pl_box);
  lv_obj_set_style_bg_color(pl_box, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(pl_box, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(pl_box, 0, 0);
  lv_obj_set_style_radius(pl_box, 0, 0);
  lv_obj_set_style_pad_all(pl_box, 0, 0);
  lv_obj_clear_flag(pl_box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(pl_box, LV_OBJ_FLAG_GESTURE_BUBBLE);   // przewijanie listy nie zmienia głośności
  lv_obj_add_event_cb(pl_box, ev_pl_gesture, LV_EVENT_GESTURE, NULL);
  lv_obj_t *back = lv_button_create(pl_box);
  lv_obj_set_size(back, 64, 64);
  lv_obj_align(back, LV_ALIGN_TOP_LEFT, 16, 10);
  lv_obj_set_style_radius(back, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(back, lv_color_hex(0x1C1C1E), 0);
  lv_obj_set_style_shadow_width(back, 0, 0);
  lv_obj_set_ext_click_area(back, 12);
  lv_obj_add_event_cb(back, ev_pl_close, LV_EVENT_CLICKED, NULL);
  lv_obj_t *bl = lv_label_create(back);
  lv_obj_set_style_text_font(bl, &lv_font_montserrat_32, 0);
  lv_obj_set_style_text_color(bl, lv_color_hex(COL_TEXT), 0);
  lv_label_set_text(bl, LV_SYMBOL_LEFT);
  lv_obj_center(bl);
  pl_title = lv_label_create(pl_box);
  lv_obj_set_size(pl_title, 210, 30);   // stała wysokość: długi tytuł skraca się "…", zamiast łamać na dwie linie
  lv_label_set_long_mode(pl_title, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_font(pl_title, &font_pl_22, 0);
  lv_obj_set_style_text_color(pl_title, lv_color_hex(COL_TEXT), 0);
  lv_label_set_text(pl_title, T("Playlisty", "Playlists"));
  lv_obj_align(pl_title, LV_ALIGN_TOP_LEFT, 96, 33);
  pl_shuffle = lv_button_create(pl_box);
  lv_obj_set_size(pl_shuffle, 140, 52);
  lv_obj_align(pl_shuffle, LV_ALIGN_TOP_RIGHT, -16, 16);
  lv_obj_set_style_radius(pl_shuffle, 26, 0);
  lv_obj_set_style_shadow_width(pl_shuffle, 0, 0);
  lv_obj_add_event_cb(pl_shuffle, ev_shuffle, LV_EVENT_CLICKED, NULL);
  pl_shuffle_lbl = lv_label_create(pl_shuffle);
  lv_obj_set_style_text_font(pl_shuffle_lbl, &font_pl_22, 0);
  lv_label_set_text(pl_shuffle_lbl, T("Losowo", "Shuffle"));
  lv_obj_center(pl_shuffle_lbl);
  pl_list = lv_obj_create(pl_box);
  lv_obj_set_size(pl_list, 456, 392);
  lv_obj_align(pl_list, LV_ALIGN_TOP_MID, 0, 84);
  lv_obj_set_style_bg_opa(pl_list, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(pl_list, 0, 0);
  lv_obj_set_style_pad_all(pl_list, 4, 0);
  lv_obj_set_style_pad_row(pl_list, 8, 0);
  lv_obj_set_flex_flow(pl_list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_scroll_dir(pl_list, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(pl_list, LV_SCROLLBAR_MODE_ACTIVE);
  lv_obj_clear_flag(pl_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
  tr_list = lv_obj_create(pl_box);
  lv_obj_set_size(tr_list, 456, 392);
  lv_obj_align(tr_list, LV_ALIGN_TOP_MID, 0, 84);
  lv_obj_set_style_bg_opa(tr_list, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(tr_list, 0, 0);
  lv_obj_set_style_pad_all(tr_list, 4, 0);
  lv_obj_set_style_pad_row(tr_list, 6, 0);
  lv_obj_set_flex_flow(tr_list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_scroll_dir(tr_list, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(tr_list, LV_SCROLLBAR_MODE_ACTIVE);
  lv_obj_clear_flag(tr_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_add_flag(tr_list, LV_OBJ_FLAG_HIDDEN);

  pl_info = lv_label_create(pl_box);
  lv_obj_set_width(pl_info, 420);
  lv_obj_set_style_text_font(pl_info, &font_pl_22, 0);
  lv_obj_set_style_text_color(pl_info, lv_color_hex(COL_DIM), 0);
  lv_obj_set_style_text_align(pl_info, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(pl_info, LV_LABEL_LONG_WRAP);
  lv_obj_align(pl_info, LV_ALIGN_TOP_MID, 0, 200);
  lv_obj_add_flag(pl_box, LV_OBJ_FLAG_HIDDEN);

  // ekran z kodem QR (logowanie / ustawienia)
  qr_box = lv_obj_create(scr);
  lv_obj_set_size(qr_box, 480, 480);
  lv_obj_center(qr_box);
  lv_obj_set_style_bg_color(qr_box, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(qr_box, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(qr_box, 0, 0);
  lv_obj_set_style_radius(qr_box, 0, 0);
  lv_obj_set_style_pad_all(qr_box, 0, 0);
  lv_obj_clear_flag(qr_box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(qr_box, ev_qr_close, LV_EVENT_CLICKED, NULL);
  lv_obj_clear_flag(qr_box, LV_OBJ_FLAG_GESTURE_BUBBLE);
  qr_title = lv_label_create(qr_box);
  lv_obj_set_style_text_font(qr_title, &font_pl_30, 0);
  lv_obj_set_style_text_color(qr_title, lv_color_hex(COL_ACCENT), 0);
  lv_obj_align(qr_title, LV_ALIGN_TOP_MID, 0, 18);
  // biała ramka wokół kodu – telefony czytają go wtedy pewniej
  lv_obj_t *qr_bg = lv_obj_create(qr_box);
  lv_obj_set_size(qr_bg, 300, 300);
  lv_obj_align(qr_bg, LV_ALIGN_TOP_MID, 0, 62);
  lv_obj_set_style_bg_color(qr_bg, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_border_width(qr_bg, 0, 0);
  lv_obj_set_style_radius(qr_bg, 12, 0);
  lv_obj_clear_flag(qr_bg, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(qr_bg, LV_OBJ_FLAG_CLICKABLE);
  qr = lv_qrcode_create(qr_bg);
  lv_qrcode_set_size(qr, 276);
  lv_qrcode_set_dark_color(qr, lv_color_hex(0x000000));
  lv_qrcode_set_light_color(qr, lv_color_hex(0xFFFFFF));
  lv_obj_center(qr);
  qr_cap = lv_label_create(qr_box);
  lv_obj_set_width(qr_cap, 420);
  lv_obj_set_style_text_font(qr_cap, &font_pl_22, 0);
  lv_obj_set_style_text_color(qr_cap, lv_color_hex(COL_TEXT), 0);
  lv_obj_set_style_text_align(qr_cap, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(qr_cap, LV_LABEL_LONG_WRAP);
  lv_obj_align(qr_cap, LV_ALIGN_TOP_MID, 0, 372);
  lv_obj_add_flag(qr_box, LV_OBJ_FLAG_HIDDEN);

  lv_timer_create(tick_cb, 500, NULL);
  lv_screen_load(scr);
  splash_create();
}

// ------------------------------------------------------------------ dane (dowolny wątek)

void music_set_state(const char *body) {
  char buf[600];
  strncpy(buf, body, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = 0;
  char *f[13] = {0};
  int n = 0;
  char *p = buf;
  while (n < 13) {
    f[n++] = p;
    char *t = strchr(p, '\t');
    if (!t) break;
    *t = 0;
    p = t + 1;
  }
  if (n < 8) return;

  bool pl = atoi(f[0]);
  uint32_t pos = strtoul(f[1], NULL, 10), dur = strtoul(f[2], NULL, 10);
  int vol = atoi(f[3]);
  const char *title = f[4], *artist = f[5], *app = f[6];
  uint32_t art_id = strtoul(f[7], NULL, 10);
  bool shuf = n >= 9 && f[8] && atoi(f[8]);
  int rep = n >= 10 ? atoi(f[9]) : 0;
  int lk = n >= 11 ? atoi(f[10]) : -1;
  const char *alb = n >= 12 ? f[11] : "";
  const char *art_url_in = n >= 13 ? f[12] : "";

  Lock l;
  if (!l.ok) return;
  if (opt_until) {   // ekran już pokazuje nowy utwór – Spotify przez chwilę może jeszcze zgłaszać przeskoczone
    bool old = false;
    for (int i = 0; i < stale_n; i++) old |= stale[i] == title;
    if (old && (int32_t)(millis() - opt_until) < 0) return;
    opt_until = 0;
    stale_n = 0;
  }
  if (title[0] && cur_title != title) {   // zmiana utworu z innego źródła: zapamiętaj poprzedni
    if (cur_title.length()) hist_push(current_track());
    cur_title = title;
  }
  cur_artist_full = artist;
  cur_art_url = art_url_in;
  playing = pl;
  if (n >= 9 && lv_obj_has_flag(pl_box, LV_OBJ_FLAG_HIDDEN)) shuffle_on = shuf;   // nie nadpisuj w trakcie klikania
  if (millis() - rep_cmd_t > 4000) repeat_mode = rep;
  cur_album_name = title[0] ? alb : "";
  np_text = pl && title[0] ? String(title) + (artist[0] ? String("  ·  ") + artist : String("")) : String("");
  cur_artist_name = title[0] && alb[0] ? artist : "";   // odcinki podcastów nie mają wykonawcy
  int cm = cur_artist_name.indexOf(", ");
  if (cm > 0) cur_artist_name = cur_artist_name.substring(0, cm);
  if (millis() - like_cmd_t > 4000) liked = lk;   // nie nadpisuj świeżego kliknięcia
  like_badge_update();
  dur_ms = dur;
  if (!seeking && millis() - seek_cmd_t > 2500) {   // po przewinięciu poczekaj, aż Spotify to odnotuje
    pos_ms = pos;
    pos_base_t = millis();
  } else {
    pos = pos_ms + (pl ? millis() - pos_base_t : 0);
  }

  bool any = title[0] != 0;
  const char *t_new = any ? title : T("Nic nie gra", "Nothing playing");
  if (strcmp(lv_label_get_text(lbl_title), t_new) != 0) lv_label_set_text(lbl_title, t_new);
  const char *a_new = any ? artist : hint.c_str();
  if (strcmp(lv_label_get_text(lbl_artist), a_new) != 0) lv_label_set_text(lbl_artist, a_new);
  {   // nazwa urządzenia – tylko do ekranu głośności: "Spotify · Głośnik" -> "Głośnik"
    const char *d = strstr(app, " · ");
    cur_dev_label = d ? d + strlen(" · ") : "";
  }
  const char *pp = pl ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY;
  if (strcmp(lv_label_get_text(lbl_play), pp)) lv_label_set_text(lbl_play, pp);   // przerysuj tylko przy zmianie

  if (dur > 0 && any) {
    int32_t mx = (int32_t)(dur / 1000) > 0 ? (int32_t)(dur / 1000) : 1;
    if (lv_bar_get_max_value(bar) != mx) lv_bar_set_range(bar, 0, mx);
    lv_bar_set_value(bar, (int32_t)(pos / 1000), LV_ANIM_OFF);
    char b[12];
    fmt_time(b, pos);
    if (strcmp(lv_label_get_text(lbl_pos), b)) lv_label_set_text(lbl_pos, b);
    fmt_time(b, dur);
    if (strcmp(lv_label_get_text(lbl_dur), b)) lv_label_set_text(lbl_dur, b);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_label_set_text(lbl_pos, "");
    lv_label_set_text(lbl_dur, "");
    lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
  }

  if (millis() - vol_cmd_t > 3000) cur_vol = vol;   // nie nadpisuj świeżo ustawionej gestem

  art_wanted_id = art_id;
  if (art_id != art_shown_id && art_url_in[0] && art_shown_url == art_url_in && !lv_obj_has_flag(img_art, LV_OBJ_FLAG_HIDDEN)) {
    art_shown_id = art_id;   // ta okładka już jest na ekranie (natychmiastowa zmiana z pamięci flash)
  } else if (art_id == 0 || !any) {
    lv_obj_add_flag(img_art, LV_OBJ_FLAG_HIDDEN);
    if (art_color) { art_color = 0; apply_bg(); }
  } else if (art_id == art_shown_id && lv_obj_has_flag(img_art, LV_OBJ_FLAG_HIDDEN)) {
    lv_image_set_src(img_art, &art_dsc);
    lv_obj_clear_flag(img_art, LV_OBJ_FLAG_HIDDEN);
  } else if (art_id != art_shown_id) {
    lv_obj_add_flag(img_art, LV_OBJ_FLAG_HIDDEN);  // nowa okładka jeszcze się pobiera
  }
}

uint8_t *music_art_buffer() { return art_buf; }
bool music_art_shown_is(const char *url) { Lock l; return l.ok && url && art_shown_url == url; }

void music_art_begin(const char *url) {
  Lock l;
  if (!url || art_shown_url != url) lv_obj_add_flag(img_art, LV_OBJ_FLAG_HIDDEN);   // ta sama okładka – nie chowaj
}

// ciemny odcień średniego koloru okładki jako tło ekranu (gradient do czerni)
static void apply_bg() {
  if (!artbg_on || !art_color) {
    lv_obj_set_style_bg_grad_dir(scr, LV_GRAD_DIR_NONE, 0);
    return;
  }
  int R = art_color >> 16 & 255, G = art_color >> 8 & 255, B = art_color & 255;
  int mx = R > G ? (R > B ? R : B) : (G > B ? G : B);
  if (mx < 1) mx = 1;
  R = R * 96 / mx; G = G * 96 / mx; B = B * 96 / mx;   // ten sam odcień, stała (niska) jasność
  lv_obj_set_style_bg_color(scr, lv_color_make(R, G, B), 0);
  lv_obj_set_style_bg_grad_color(scr, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_main_stop(scr, 0, 0);
  lv_obj_set_style_bg_grad_stop(scr, 220, 0);
  lv_obj_set_style_bg_grad_dir(scr, LV_GRAD_DIR_VER, 0);
}
void music_set_artbg(bool on) {
  Lock l;
  if (!l.ok) return;
  artbg_on = on;
  apply_bg();
}

void music_art_commit(uint32_t id, uint32_t color, const char *url) {
  Lock l;
  if (!l.ok) return;
  art_shown_id = id;
  art_shown_url = url ? url : "";
  if (id == art_wanted_id) { art_color = color; apply_bg(); }
  if (id != art_wanted_id) return;
  lv_image_cache_drop(&art_dsc);
  lv_image_set_src(img_art, &art_dsc);
  lv_obj_clear_flag(img_art, LV_OBJ_FLAG_HIDDEN);
  lv_obj_invalidate(img_art);
}

void music_note(const char *msg) {
  Lock l;
  if (!l.ok) return;
  bubble(msg, strlen(msg) > 32 ? 4000 : 2000);
}

// ---------------------------------------------------- ekran startowy / ładowania: "SpotiPilot by Maciej Rogacki"
static lv_obj_t *splash = nullptr, *splash_status;
static void splash_hide_now() {
  if (splash) { lv_obj_delete(splash); splash = nullptr; }
}
static void splash_opa(void *o, int32_t v) { lv_obj_set_style_opa((lv_obj_t *)o, v, 0); }
static void splash_bar(void *o, int32_t v) { lv_bar_set_value((lv_obj_t *)o, v, LV_ANIM_OFF); }
static void splash_faded(lv_anim_t *) { splash_hide_now(); }
static void splash_create() {
  splash = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(splash);
  lv_obj_set_size(splash, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(splash, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(splash, LV_OPA_COVER, 0);
  lv_obj_add_flag(splash, LV_OBJ_FLAG_CLICKABLE);   // dotyk w trakcie startu nic nie klika pod spodem
  // logo: zielony pierścień z symbolem odtwarzania
  lv_obj_t *ring = lv_obj_create(splash);
  lv_obj_remove_style_all(ring);
  lv_obj_set_size(ring, 136, 136);
  lv_obj_align(ring, LV_ALIGN_CENTER, 0, -70);
  lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(ring, 7, 0);
  lv_obj_set_style_border_color(ring, lv_color_hex(COL_ACCENT), 0);
  lv_obj_t *pl = lv_label_create(ring);
  lv_obj_set_style_text_font(pl, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(pl, lv_color_hex(COL_ACCENT), 0);
  lv_label_set_text(pl, LV_SYMBOL_PLAY);
  lv_obj_align(pl, LV_ALIGN_CENTER, 6, 0);
  lv_obj_t *name = lv_label_create(splash);
  lv_obj_set_style_text_font(name, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(name, lv_color_hex(0xFFFFFF), 0);
  lv_label_set_text(name, "SpotiPilot");
  lv_obj_align(name, LV_ALIGN_CENTER, 0, 46);
  lv_obj_t *by = lv_label_create(splash);
  lv_obj_set_style_text_font(by, &font_pl_22, 0);
  lv_obj_set_style_text_color(by, lv_color_hex(COL_DIM), 0);
  lv_label_set_text(by, "by Maciej Rogacki");
  lv_obj_align(by, LV_ALIGN_CENTER, 0, 92);
  // ładowanie: przesuwający się pasek + opis etapu
  lv_obj_t *bar = lv_bar_create(splash);
  lv_obj_set_size(bar, 140, 4);
  lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, -78);
  lv_bar_set_range(bar, 0, 100);
  lv_obj_set_style_bg_color(bar, lv_color_hex(0x2C2C2E), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(bar, lv_color_hex(COL_ACCENT), LV_PART_INDICATOR);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, bar);
  lv_anim_set_values(&a, 0, 100);
  lv_anim_set_duration(&a, 900);
  lv_anim_set_reverse_duration(&a, 900);
  lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
  lv_anim_set_exec_cb(&a, splash_bar);
  lv_anim_start(&a);
  splash_status = lv_label_create(splash);
  lv_obj_set_width(splash_status, 400);
  lv_obj_set_style_text_align(splash_status, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(splash_status, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_font(splash_status, &font_pl_22, 0);
  lv_obj_set_style_text_color(splash_status, lv_color_hex(0x6E6E73), 0);
  lv_label_set_text(splash_status, T("Uruchamianie…", "Starting…"));
  lv_obj_align(splash_status, LV_ALIGN_BOTTOM_MID, 0, -40);
  lv_anim_init(&a);   // płynne pojawienie się
  lv_anim_set_var(&a, splash);
  lv_anim_set_values(&a, 0, 255);
  lv_anim_set_duration(&a, 500);
  lv_anim_set_exec_cb(&a, splash_opa);
  lv_anim_start(&a);
}
void music_splash_status(const char *text) {
  Lock l;
  if (l.ok && splash) lv_label_set_text(splash_status, text);
}
void music_splash_done() {   // płynne zniknięcie
  Lock l;
  if (!l.ok || !splash || lv_obj_get_user_data(splash)) return;
  lv_obj_set_user_data(splash, (void *)1);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, splash);
  lv_anim_set_values(&a, 255, 0);
  lv_anim_set_duration(&a, 400);
  lv_anim_set_exec_cb(&a, splash_opa);
  lv_anim_set_completed_cb(&a, splash_faded);
  lv_anim_start(&a);
}
bool music_splash_visible() { return splash != nullptr; }

void music_message(const char *title, const char *body) {
  Lock l;
  if (!l.ok) return;
  if (!title) {
    lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  splash_hide_now();   // komunikat (konfiguracja, błąd, aktualizacja) ważniejszy niż ekran startowy
  lv_label_set_text(ov_title, title);
  lv_label_set_text(ov_body, body ? body : "");
  lv_obj_clear_flag(overlay, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(overlay);   // nad przyciskami (serce, menu) i panelami
}

void music_set_hint(const char *text) {
  Lock l;
  if (!l.ok) return;
  hint = text;
  if (strcmp(lv_label_get_text(lbl_title), T("Nic nie gra", "Nothing playing")) == 0) lv_label_set_text(lbl_artist, text);
}

void music_qr(const char *title, const char *data, const char *caption, bool closable) {
  Lock l;
  if (!l.ok) return;
  if (!title) {
    lv_obj_add_flag(qr_box, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  splash_hide_now();
  qr_closable = closable;
  lv_label_set_text(qr_title, title);
  lv_label_set_text(qr_cap, caption ? caption : "");
  lv_qrcode_update(qr, data, strlen(data));
  lv_obj_clear_flag(qr_box, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(qr_box);
}

void music_set_qr_cb(void (*cb)()) { qr_cb = cb; }
void music_set_twist_cb(bool (*get)(), void (*toggle)()) { twist_get_cb = get; twist_toggle_cb = toggle; }
void music_set_settings_cb(int (*count)(), String (*label)(int), void (*act)(int)) { set_count_cb = count; set_label_cb = label; set_act_cb = act; }
void music_set_info_cb(String (*cb)()) { info_cb = cb; }

void music_set_status(const char *text, uint32_t color) {
  Lock l;
  if (!l.ok) return;
  status_text = text;
  status_color = color;
  if ((int32_t)(millis() - note_until) >= 0) {
    lv_label_set_text(lbl_app, text);
    lv_obj_set_style_text_color(lbl_app, lv_color_hex(color), 0);
  }
}

void music_set_indicators(int rssi, bool wifi_ok, int batt, bool charging, bool usb) {
  Lock l;
  if (!l.ok) return;
  int bars = !wifi_ok ? 0 : rssi > -55 ? 4 : rssi > -65 ? 3 : rssi > -75 ? 2 : rssi > -85 ? 1 : 0;
  uint32_t on = !wifi_ok ? COL_ERR : bars >= 2 ? COL_TEXT : 0xF5C542;
  for (int i = 0; i < 4; i++)
    lv_obj_set_style_bg_color(wifi_bar[i], lv_color_hex(i < bars ? on : (wifi_ok ? 0x3A3A3C : 0x5A2A2A)), 0);

  if (batt < 0) {   // brak baterii – zasilanie z USB
    lv_label_set_text(lbl_bat, usb ? "USB" : "—");
    lv_obj_set_style_text_color(lbl_bat, lv_color_hex(COL_DIM), 0);
    lv_obj_add_flag(bat_body, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(bat_nub, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(lbl_chg, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  char b[12];
  sprintf(b, "%d%%", batt);
  lv_label_set_text(lbl_bat, b);
  uint32_t col = charging ? COL_ACCENT : batt <= 15 ? COL_ERR : batt <= 30 ? 0xF5C542 : COL_TEXT;
  lv_obj_set_style_text_color(lbl_bat, lv_color_hex(col), 0);
  lv_obj_clear_flag(bat_body, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(bat_nub, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_width(bat_fill, (22 * batt) / 100 < 2 ? 2 : (22 * batt) / 100);
  lv_obj_set_style_bg_color(bat_fill, lv_color_hex(col), 0);
  lv_obj_update_layout(lbl_bat);
  // ikonka baterii na lewo od procentów, "piorun" przy ładowaniu
  lv_obj_align_to(bat_nub, lbl_bat, LV_ALIGN_OUT_LEFT_MID, -6, 0);
  lv_obj_align_to(bat_body, bat_nub, LV_ALIGN_OUT_LEFT_MID, 0, 0);
  if (charging) {
    lv_obj_clear_flag(lbl_chg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align_to(lbl_chg, bat_body, LV_ALIGN_OUT_LEFT_MID, -4, 0);
  } else {
    lv_obj_add_flag(lbl_chg, LV_OBJ_FLAG_HIDDEN);
  }
}

// ------------------------------------------------------------------ Playlisty (z wątku Spotify)

void music_pl_begin() {
  Lock l;
  if (!l.ok || !view_is(V_PL)) return;
  lv_obj_clean(pl_list);
  pl_count = 0;
}

static void make_pl_row(int i) {
  lv_obj_t *b = lv_button_create(pl_list);
  lv_obj_set_size(b, LV_PCT(100), 68);
  lv_obj_add_style(b, &st_row, 0);
  lv_obj_add_style(b, &st_row_pr, LV_STATE_PRESSED);
  lv_obj_set_user_data(b, (void *)(intptr_t)i);
  lv_obj_add_event_cb(b, ev_pl_item, LV_EVENT_SHORT_CLICKED, NULL);
  lv_obj_add_event_cb(b, ev_pl_pin, LV_EVENT_LONG_PRESSED, NULL);
  lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_t *t = lv_label_create(b);
  lv_obj_set_width(t, 330);
  lv_obj_add_style(t, &st_txt, 0);
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
  lv_label_set_text(t, pl_name[i].c_str());
  lv_obj_align(t, LV_ALIGN_LEFT_MID, 0, 0);
  if (pl_uri[i] == "liked") {   // Polubione utwory – wyróżnione
    lv_obj_set_style_text_color(t, lv_color_hex(COL_ACCENT), 0);
    lv_obj_set_style_border_color(b, lv_color_hex(COL_ACCENT), 0);
    lv_obj_set_style_border_width(b, 2, 0);
  }
  if (pl_tracks[i] >= 0) {
    lv_obj_t *c = lv_label_create(b);
    lv_obj_add_style(c, &st_dim, 0);
    lv_label_set_text_fmt(c, "%d", pl_tracks[i]);
    lv_obj_align(c, LV_ALIGN_RIGHT_MID, 0, 0);
  }
}

void music_pl_add(const char *name, const char *uri, int tracks) {
  if (pl_count >= PL_MAX) return;
  Lock l;
  if (!l.ok || !view_is(V_PL)) return;
  int i = pl_count++;
  pl_uri[i] = uri;
  pl_name[i] = name[0] ? name : T("(bez nazwy)", "(untitled)");
  pl_tracks[i] = tracks;
  make_pl_row(i);
}

void music_pl_end(int count) {
  Lock l;
  if (!l.ok || !view_is(V_PL)) return;
  if (count == 0) {
    lv_label_set_text(pl_info, T("Brak playlist. Jeśli masz prywatne – zaloguj się ponownie na stronie ustawień (Menu → Ustawienia → Kod QR).", "No playlists. If you have private ones, log in again on the settings page (Menu → Settings → QR code)."));
    lv_obj_clear_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
  }
}

void music_pl_error(const char *msg) {
  Lock l;
  if (!l.ok || !view_is(V_PL)) return;
  lv_label_set_text(pl_info, msg);
  lv_obj_clear_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
}

// ------------------------------------------------------------------ utwory playlisty (z wątku Spotify)

static lv_obj_t *row_btn(lv_obj_t *parent, int h, uint32_t bg) {
  lv_obj_t *b = lv_button_create(parent);
  lv_obj_set_size(b, LV_PCT(100), h);
  lv_obj_add_style(b, &st_row, 0);
  lv_obj_add_style(b, &st_row_pr, LV_STATE_PRESSED);
  if (bg != 0x1C1C1E) lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
  lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
  return b;
}

static void row_text(lv_obj_t *b, const char *txt, uint32_t col, int y, int w) {
  lv_obj_t *t = lv_label_create(b);
  lv_obj_set_width(t, w);
  lv_obj_add_style(t, col == COL_TEXT ? &st_txt : &st_dim, 0);
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
  lv_label_set_text(t, txt);
  lv_obj_align(t, LV_ALIGN_LEFT_MID, 0, y);
}

void music_tr_begin(int offset, int total) {
  Lock l;
  if (!l.ok || !view_is(V_TR)) return;
  lv_obj_clean(tr_list);
  tr_count = 0;
  tr_offset = offset;
  tr_total = total;
  lv_obj_add_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
  lv_obj_t *all = row_btn(tr_list, 60, COL_ACCENT);
  lv_obj_add_event_cb(all, ev_play_all, LV_EVENT_CLICKED, NULL);
  lv_obj_t *t = lv_label_create(all);
  lv_obj_set_style_text_font(t, &font_pl_22, 0);
  lv_obj_set_style_text_color(t, lv_color_hex(0x000000), 0);
  lv_label_set_text(t, cur_pl >= 0 && pl_uri[cur_pl] == "liked" ? T("Odtwarzaj wszystkie polubione", "Play all liked songs") : T("Odtwarzaj całą playlistę", "Play whole playlist"));
  lv_obj_center(t);
  if (offset > 0) {
    lv_obj_t *prev = row_btn(tr_list, 52, 0x2C2C2E);
    lv_obj_set_user_data(prev, (void *)(intptr_t)(offset - TR_PAGE < 0 ? 0 : offset - TR_PAGE));
    lv_obj_add_event_cb(prev, ev_more, LV_EVENT_CLICKED, NULL);
    row_text(prev, T("« Poprzednie utwory", "« Previous tracks"), COL_DIM, 0);
  }
}

static lv_obj_t *two_line_row(int idx_data, const char *num, const char *name, const char *artist) {
  lv_obj_t *b = row_btn(tr_list, 76, 0x1C1C1E);
  lv_obj_set_user_data(b, (void *)(intptr_t)idx_data);
  int x = 0;
  if (num) {
    lv_obj_t *nl = lv_label_create(b);
    lv_obj_add_style(nl, &st_num, 0);
    lv_label_set_text(nl, num);
    lv_obj_align(nl, LV_ALIGN_LEFT_MID, 0, 0);
    x = 46;
  }
  lv_obj_t *t1 = lv_label_create(b);
  lv_obj_set_width(t1, 396 - x);
  lv_obj_add_style(t1, &st_txt, 0);
  lv_label_set_long_mode(t1, LV_LABEL_LONG_DOT);
  lv_label_set_text(t1, name);
  lv_obj_align(t1, LV_ALIGN_LEFT_MID, x, -15);
  lv_obj_t *t2 = lv_label_create(b);
  lv_obj_set_width(t2, 396 - x);
  lv_obj_add_style(t2, &st_dim, 0);
  lv_label_set_long_mode(t2, LV_LABEL_LONG_DOT);
  lv_label_set_text(t2, artist);
  lv_obj_align(t2, LV_ALIGN_LEFT_MID, x, 15);
  return b;
}

void music_tr_add(int pos, const char *name, const char *artist, const char *uri) {
  if (tr_count >= TR_PAGE) return;
  Lock l;
  if (!l.ok || !view_is(V_TR)) return;
  tr_uri[tr_count] = uri;
  tr_name[tr_count++] = name;
  char num[12];
  sprintf(num, "%d", pos + 1);
  lv_obj_t *b = two_line_row(pos, num, name, artist);
  lv_obj_add_event_cb(b, ev_track, LV_EVENT_SHORT_CLICKED, NULL);
  if (uri[0]) lv_obj_add_event_cb(b, ev_addq, LV_EVENT_LONG_PRESSED, NULL);
}
void music_tr_end() {
  Lock l;
  if (!l.ok || !view_is(V_TR)) return;
  if (tr_offset + tr_count < tr_total) {
    lv_obj_t *more = row_btn(tr_list, 52, 0x2C2C2E);
    lv_obj_set_user_data(more, (void *)(intptr_t)(tr_offset + TR_PAGE));
    lv_obj_add_event_cb(more, ev_more, LV_EVENT_CLICKED, NULL);
    char b[48];
    snprintf(b, sizeof(b), T("Kolejne utwory »  (%d–%d z %d)", "More tracks »  (%d–%d of %d)"), tr_offset + TR_PAGE + 1,
             min(tr_offset + 2 * TR_PAGE, tr_total), tr_total);
    row_text(more, b, COL_DIM, 0);
  }
  if (tr_count == 0) {
    lv_label_set_text(pl_info, T("Ta playlista jest pusta", "This playlist is empty"));
    lv_obj_clear_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
  }
  lv_obj_scroll_to_y(tr_list, 0, LV_ANIM_OFF);
}

void music_tr_error(const char *msg) {
  Lock l;
  if (!l.ok || !view_is(V_TR)) return;
  lv_obj_clean(tr_list);
  // nawet bez listy utworów można włączyć całą playlistę
  lv_obj_t *all = row_btn(tr_list, 60, COL_ACCENT);
  lv_obj_add_event_cb(all, ev_play_all, LV_EVENT_CLICKED, NULL);
  lv_obj_t *t = lv_label_create(all);
  lv_obj_set_style_text_font(t, &font_pl_22, 0);
  lv_obj_set_style_text_color(t, lv_color_hex(0x000000), 0);
  lv_label_set_text(t, T("Odtwarzaj całą playlistę", "Play whole playlist"));
  lv_obj_center(t);
  lv_label_set_text(pl_info, msg);
  lv_obj_clear_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
}

void music_set_online(bool online) {
  Lock l;
  if (!l.ok) return;
  if (online) { lv_obj_clear_flag(pl_btn, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(vol_btn, LV_OBJ_FLAG_HIDDEN); }
  else { lv_obj_add_flag(pl_btn, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(vol_btn, LV_OBJ_FLAG_HIDDEN); }
}

// ---------------------------------------------------- lista utworów: ostatnio słuchane / kolejka
static bool items_view() { return view_is(V_RECENT) || view_is(V_QUEUE); }
void music_items_begin() {
  Lock l;
  if (!l.ok || !items_view()) return;
  lv_obj_clean(tr_list);
  tr_count = 0;
  lv_obj_add_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
}
void music_item_add(const char *name, const char *artist, const char *uri, bool playable) {
  if (tr_count >= TR_PAGE) return;
  Lock l;
  if (!l.ok || !items_view()) return;
  int k = tr_count++;
  tr_uri[k] = uri;
  tr_name[k] = name;
  char num[12];
  sprintf(num, "%d", k + 1);
  lv_obj_t *b = two_line_row(k, view == V_QUEUE ? num : NULL, name, artist);
  if (playable) lv_obj_add_event_cb(b, ev_item, LV_EVENT_SHORT_CLICKED, NULL);
  if (playable && uri[0]) lv_obj_add_event_cb(b, ev_addq, LV_EVENT_LONG_PRESSED, NULL);
}
void music_items_end(const char *empty_msg) {
  Lock l;
  if (!l.ok || !items_view()) return;
  if (tr_count == 0) {
    lv_label_set_text(pl_info, empty_msg);
    lv_obj_clear_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
  } else if (view == V_RECENT) {
    lv_label_set_text(pl_info, "");
    lv_obj_add_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
    toast(T("Przytrzymaj utwór, aby dodać do kolejki", "Hold a track to add it to the queue"));
  }
  lv_obj_scroll_to_y(tr_list, 0, LV_ANIM_OFF);
}
void music_items_error(const char *msg) {
  Lock l;
  if (!l.ok || !(items_view() || view_is(V_DEV))) return;
  lv_label_set_text(pl_info, msg);
  lv_obj_clear_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
}

// ---------------------------------------------------- urządzenia Spotify Connect
void music_dev_begin() {
  Lock l;
  if (!l.ok) return;
  if (!view_is(V_DEV)) return;
  lv_obj_clean(pl_list);
  dev_count = 0;
}
void music_dev_add(const char *name, const char *id, const char *type, bool active) {
  if (dev_count >= DEV_MAX) return;
  Lock l;
  if (!l.ok || !view_is(V_DEV)) return;
  int k = dev_count++;
  dev_id[k] = id;
  dev_name[k] = name;
  lv_obj_t *b = row_btn(pl_list, 76, 0x1C1C1E);
  lv_obj_set_user_data(b, (void *)(intptr_t)k);
  lv_obj_add_event_cb(b, ev_dev, LV_EVENT_CLICKED, NULL);
  lv_obj_t *t1 = lv_label_create(b);
  lv_obj_set_width(t1, 396);
  lv_obj_add_style(t1, &st_txt, 0);
  lv_label_set_long_mode(t1, LV_LABEL_LONG_DOT);
  lv_label_set_text(t1, name);
  lv_obj_align(t1, LV_ALIGN_LEFT_MID, 0, -15);
  lv_obj_t *t2 = lv_label_create(b);
  lv_obj_add_style(t2, &st_dim, 0);
  String sub = String(!strcmp(type, "Computer") ? T("Komputer", "Computer") : !strcmp(type, "Smartphone") ? T("Telefon", "Phone")
                    : !strcmp(type, "Speaker") ? T("Głośnik", "Speaker") : !strcmp(type, "TV") ? T("Telewizor", "TV") : type);
  if (active) sub += T("  · gra teraz", "  · playing now");
  lv_label_set_text(t2, sub.c_str());
  lv_obj_align(t2, LV_ALIGN_LEFT_MID, 0, 15);
  if (active) {
    lv_obj_set_style_border_color(b, lv_color_hex(COL_ACCENT), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_text_color(t1, lv_color_hex(COL_ACCENT), 0);
  }
}
void music_dev_end(int count) {
  Lock l;
  if (!l.ok || !view_is(V_DEV)) return;
  if (count == 0) {
    lv_label_set_text(pl_info, T("Brak urządzeń. Otwórz Spotify na telefonie, komputerze lub głośniku.", "No devices. Open Spotify on your phone, computer or speaker."));
    lv_obj_clear_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
  }
}
void music_dev_error(const char *msg) { music_items_error(msg); }

// ---------------------------------------------------- czuwanie: jasność, zegar, pierwsze dotknięcie tylko budzi
static lv_obj_t *blocker = nullptr, *clk_time, *clk_date, *clk_wx = nullptr, *clk_np = nullptr;
static String wx_text;   // pogoda pod zegarem
static uint8_t cur_level = 255;
static bool clock_on = false;
static void ev_blocker(lv_event_t *) {
  lv_display_trigger_activity(NULL);
  lv_obj_add_flag(blocker, LV_OBJ_FLAG_HIDDEN);   // obudź, ale nie przekazuj dotknięcia dalej
}
static void clock_update() {
  if (!clock_on || !blocker || lv_obj_has_flag(blocker, LV_OBJ_FLAG_HIDDEN)) return;
  time_t now = time(NULL);
  struct tm t;
  localtime_r(&now, &t);
  char b[48];
  if (t.tm_year < 124) strcpy(b, "--:--");   // czas jeszcze nieustawiony (brak internetu)
  else strftime(b, sizeof(b), "%H:%M", &t);
  if (strcmp(lv_label_get_text(clk_time), b)) lv_label_set_text(clk_time, b);
  static const char *DAYS[] = {"niedziela", "poniedziałek", "wtorek", "środa", "czwartek", "piątek", "sobota"};
  static const char *MON[] = {"stycznia", "lutego", "marca", "kwietnia", "maja", "czerwca", "lipca",
                              "sierpnia", "września", "października", "listopada", "grudnia"};
  static const char *DAYS_EN[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
  static const char *MON_EN[] = {"January", "February", "March", "April", "May", "June", "July",
                                 "August", "September", "October", "November", "December"};
  if (t.tm_year < 124) b[0] = 0;
  else if (g_lang) snprintf(b, sizeof(b), "%s, %s %d", DAYS_EN[t.tm_wday], MON_EN[t.tm_mon], t.tm_mday);
  else snprintf(b, sizeof(b), "%s, %d %s", DAYS[t.tm_wday], t.tm_mday, MON[t.tm_mon]);
  if (strcmp(lv_label_get_text(clk_date), b)) lv_label_set_text(clk_date, b);
  if (clk_np && strcmp(lv_label_get_text(clk_np), np_text.c_str())) lv_label_set_text(clk_np, np_text.c_str());
}
uint32_t music_idle_ms() {
  Lock l;
  return l.ok ? lv_display_get_inactive_time(NULL) : 0;
}
void music_wake() {
  Lock l;
  if (l.ok) lv_display_trigger_activity(NULL);
}
void music_set_level(uint8_t level, bool block_touch, bool clock) {
  Lock l;
  if (!l.ok) return;
  if (!blocker) {
    blocker = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(blocker);
    lv_obj_set_size(blocker, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(blocker, lv_color_hex(0x000000), 0);
    lv_obj_clear_flag(blocker, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(blocker, ev_blocker, LV_EVENT_PRESSED, NULL);
    clk_time = lv_label_create(blocker);
    lv_obj_set_style_text_font(clk_time, &font_clock, 0);
    lv_obj_set_style_text_color(clk_time, lv_color_hex(0xD0D0D0), 0);
    lv_obj_align(clk_time, LV_ALIGN_CENTER, 0, -20);
    lv_label_set_text(clk_time, "");
    clk_date = lv_label_create(blocker);
    lv_obj_set_style_text_font(clk_date, &font_pl_22, 0);
    lv_obj_set_style_text_color(clk_date, lv_color_hex(COL_DIM), 0);
    lv_obj_align(clk_date, LV_ALIGN_CENTER, 0, 70);
    lv_label_set_text(clk_date, "");
    clk_wx = lv_label_create(blocker);
    lv_obj_set_style_text_font(clk_wx, &font_pl_22, 0);
    lv_obj_set_style_text_color(clk_wx, lv_color_hex(COL_DIM), 0);
    lv_obj_align(clk_wx, LV_ALIGN_CENTER, 0, 106);
    lv_label_set_text(clk_wx, wx_text.c_str());
    clk_np = lv_label_create(blocker);
    lv_obj_set_width(clk_np, 400);
    lv_label_set_long_mode(clk_np, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(clk_np, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(clk_np, &font_pl_22, 0);
    lv_obj_set_style_text_color(clk_np, lv_color_hex(0x1A7F3C), 0);
    lv_obj_align(clk_np, LV_ALIGN_BOTTOM_MID, 0, -40);
    lv_label_set_text(clk_np, "");
    lv_obj_add_flag(blocker, LV_OBJ_FLAG_HIDDEN);
    if (night_on) { night_on = false; music_night_apply_pending = true; }
  }
  if (music_night_apply_pending) {   // tryb nocny włączono, zanim powstał zegar
    music_night_apply_pending = false;
    night_on = true;
    lv_obj_set_style_text_color(clk_time, lv_color_hex(0x8A1E1E), 0);
    lv_obj_set_style_text_color(clk_date, lv_color_hex(0x5A1414), 0);
    lv_obj_set_style_text_color(clk_wx, lv_color_hex(0x5A1414), 0);
  }
  clock_on = clock && block_touch;
  lv_obj_set_style_bg_opa(blocker, clock_on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  if (clock_on) { lv_obj_clear_flag(clk_time, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(clk_date, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(clk_wx, LV_OBJ_FLAG_HIDDEN); }
  else { lv_obj_add_flag(clk_time, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(clk_date, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(clk_wx, LV_OBJ_FLAG_HIDDEN); }
  if (block_touch) lv_obj_clear_flag(blocker, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(blocker, LV_OBJ_FLAG_HIDDEN);
  clock_update();
  if (level != cur_level) { cur_level = level; Lcd_SetBacklight(level); }
}

// ---------------------------------------------------- budzik: ekran ze "Stop" i "Drzemka"
static void ev_alarm_btn(lv_event_t *e) {
  al_action = (int)(intptr_t)lv_event_get_user_data(e);
  lv_display_trigger_activity(NULL);
}
void music_alarm_show(const char *time_txt) {
  Lock l;
  if (!l.ok) return;
  if (al_box) lv_obj_delete(al_box);
  al_action = 0;
  al_box = lv_obj_create(lv_layer_top());
  lv_obj_set_size(al_box, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(al_box, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(al_box, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(al_box, 0, 0);
  lv_obj_set_style_radius(al_box, 0, 0);
  lv_obj_clear_flag(al_box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t *t = lv_label_create(al_box);
  lv_obj_set_style_text_font(t, &font_clock, 0);
  lv_obj_set_style_text_color(t, lv_color_hex(COL_TEXT), 0);
  lv_label_set_text(t, time_txt);
  lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 40);
  lv_obj_t *sub = lv_label_create(al_box);
  lv_obj_add_style(sub, &st_dim, 0);
  lv_label_set_text(sub, T("Budzik", "Alarm"));
  lv_obj_align(sub, LV_ALIGN_TOP_MID, 0, 190);
  const char *TX[] = {T("Drzemka 9 min", "Snooze 9 min"), T("Stop", "Stop")};
  for (int i = 0; i < 2; i++) {
    lv_obj_t *b = lv_button_create(al_box);
    lv_obj_set_size(b, 190, 110);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, i ? 104 : -104, -50);
    lv_obj_set_style_radius(b, 26, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(i ? COL_ACCENT : 0x2C2C2E), 0);
    lv_obj_add_event_cb(b, ev_alarm_btn, LV_EVENT_CLICKED, (void *)(intptr_t)(i ? 1 : 2));
    lv_obj_t *bl = lv_label_create(b);
    lv_obj_set_style_text_font(bl, &font_pl_22, 0);
    lv_obj_set_style_text_color(bl, lv_color_hex(i ? 0x000000 : COL_TEXT), 0);
    lv_label_set_text(bl, TX[i]);
    lv_obj_center(bl);
  }
}
void music_alarm_hide() {
  Lock l;
  if (l.ok && al_box) { lv_obj_delete(al_box); al_box = nullptr; }
}
int music_alarm_action() { int a = al_action; al_action = 0; return a; }

// ---------------------------------------------------- tryb nocny: czerwonawy, przygaszony zegar
void music_set_night(bool on) {
  Lock l;
  if (!l.ok || night_on == on) return;
  night_on = on;
  if (clk_time) {
    lv_obj_set_style_text_color(clk_time, lv_color_hex(on ? 0x8A1E1E : 0xD0D0D0), 0);
    lv_obj_set_style_text_color(clk_date, lv_color_hex(on ? 0x5A1414 : COL_DIM), 0);
    lv_obj_set_style_text_color(clk_wx, lv_color_hex(on ? 0x5A1414 : COL_DIM), 0);
  }
}

// otwarcie skrótów / menu z przycisków sprzętowych (dowolny wątek)
void music_open_shortcuts() {
  Lock l;
  if (l.ok) sc_open();
}
void music_open_menu() {
  Lock l;
  if (l.ok) ev_pl_open(NULL);
}

// pogoda pod zegarem: kody WMO (Open-Meteo)
void music_set_weather(bool valid, int temp_c, int code) {
  Lock l;
  if (!l.ok) return;
  if (!valid) {
    wx_text = "";
  } else {
    const char *d = code == 0 ? T("bezchmurnie", "clear") : code <= 2 ? T("małe zachmurzenie", "partly cloudy")
                  : code == 3 ? T("pochmurno", "cloudy") : code <= 48 ? T("mgła", "fog") : code <= 57 ? T("mżawka", "drizzle")
                  : code <= 67 ? T("deszcz", "rain") : code <= 77 ? T("śnieg", "snow") : code <= 82 ? T("przelotny deszcz", "showers")
                  : code <= 86 ? T("przelotny śnieg", "snow showers") : T("burza", "thunderstorm");
    char b[64];
    snprintf(b, sizeof(b), "%d°C · %s", temp_c, d);
    wx_text = b;
  }
  if (clk_wx) lv_label_set_text(clk_wx, wx_text.c_str());
}

// ---------------------------------------------------- "Dodaj do playlisty"
#define OWN_MAX 30
static String own_id[OWN_MAX], own_name[OWN_MAX];
static int own_n = 0;
static void ev_own(lv_event_t *e) {
  int k = (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_target(e));
  if (k < 0 || k >= own_n) return;
  String c = "addpl:" + own_id[k];
  spotify_cmd(c.c_str());
  String t = T("Dodano do: ", "Added to: ") + own_name[k];
  toast(t.c_str());
  close_pl_box();
}
void music_own_begin() {
  Lock l;
  if (!l.ok || !view_is(V_ADDPL)) return;
  lv_obj_clean(pl_list);
  own_n = 0;
}
void music_own_add(const char *name, const char *id) {
  if (own_n >= OWN_MAX) return;
  Lock l;
  if (!l.ok || !view_is(V_ADDPL)) return;
  int k = own_n++;
  own_id[k] = id;
  own_name[k] = name;
  lv_obj_t *b = row_btn(pl_list, 68, 0x1C1C1E);
  lv_obj_set_user_data(b, (void *)(intptr_t)k);
  lv_obj_add_event_cb(b, ev_own, LV_EVENT_CLICKED, NULL);
  row_text(b, name, COL_TEXT, 0);
}
void music_own_end(int count) {
  Lock l;
  if (!l.ok || !view_is(V_ADDPL)) return;
  if (!count) {
    lv_label_set_text(pl_info, T("Nie masz własnych playlist – utwór możesz polubić serduszkiem.", "You have no playlists of your own – you can like the track with the heart."));
    lv_obj_clear_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
  }
}
void music_own_error(const char *msg) {
  Lock l;
  if (!l.ok || !view_is(V_ADDPL)) return;
  lv_label_set_text(pl_info, msg);
  lv_obj_clear_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
}

// ---------------------------------------------------- "Często pomijane": "Usuń" = z playlisty, przytrzymanie wiersza = zapomnij
static void ev_skip_rm(lv_event_t *e) {
  char c[16];
  snprintf(c, sizeof(c), "rmskip:%d", (int)(intptr_t)lv_event_get_user_data(e));
  spotify_cmd(c);
  toast(T("Usuwam z playlisty…", "Removing from playlist…"));
}
static void ev_skip_forget(lv_event_t *e) {
  char c[16];
  snprintf(c, sizeof(c), "unskip:%d", (int)(intptr_t)lv_event_get_user_data(e));
  spotify_cmd(c);
  toast(T("Zapomniano", "Forgotten"));
}
void music_skip_begin() {
  Lock l;
  if (!l.ok || !view_is(V_SKIPS)) return;
  lv_obj_clean(pl_list);
}
void music_skip_add(int idx, const char *name, int count) {
  Lock l;
  if (!l.ok || !view_is(V_SKIPS)) return;
  lv_obj_t *b = row_btn(pl_list, 76, 0x1C1C1E);
  lv_obj_add_event_cb(b, ev_skip_forget, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)idx);
  lv_obj_t *t1 = lv_label_create(b);
  lv_obj_set_width(t1, 290);
  lv_obj_add_style(t1, &st_txt, 0);
  lv_label_set_long_mode(t1, LV_LABEL_LONG_DOT);
  lv_label_set_text(t1, name);
  lv_obj_align(t1, LV_ALIGN_LEFT_MID, 0, -15);
  lv_obj_t *t2 = lv_label_create(b);
  lv_obj_add_style(t2, &st_dim, 0);
  char c[40];
  snprintf(c, sizeof(c), T("pominięto %d×", "skipped %d×"), count);
  lv_label_set_text(t2, c);
  lv_obj_align(t2, LV_ALIGN_LEFT_MID, 0, 15);
  lv_obj_t *rm = lv_button_create(b);   // "Usuń" z playlisty
  lv_obj_set_size(rm, 96, 48);
  lv_obj_align(rm, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_obj_set_style_radius(rm, 24, 0);
  lv_obj_set_style_shadow_width(rm, 0, 0);
  lv_obj_set_style_bg_color(rm, lv_color_hex(0x5A1E1E), 0);
  lv_obj_set_style_bg_color(rm, lv_color_hex(0x8A2A2A), LV_STATE_PRESSED);
  lv_obj_add_event_cb(rm, ev_skip_rm, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
  lv_obj_t *rl = lv_label_create(rm);
  lv_obj_set_style_text_font(rl, &font_pl_22, 0);
  lv_obj_set_style_text_color(rl, lv_color_hex(0xFFB4B4), 0);
  lv_label_set_text(rl, T("Usuń", "Remove"));
  lv_obj_center(rl);
}
void music_skip_end(int count) {
  Lock l;
  if (!l.ok || !view_is(V_SKIPS)) return;
  if (!count) {
    lv_label_set_text(pl_info, T("Nic tu jeszcze nie ma. Pilot zapamiętuje utwory z playlist i Polubionych przeskoczone w pierwszych 30 s – także na telefonie czy komputerze.",
                                 "Nothing here yet. The remote remembers playlist and Liked Songs tracks skipped within the first 30 s – also on your phone or computer."));
    lv_obj_clear_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(pl_info, LV_OBJ_FLAG_HIDDEN);
    toast(T("„Usuń” – wyrzuca z playlisty lub Polubionych · przytrzymaj wiersz – zapomnij", "“Remove” – takes it off the playlist or Liked Songs · hold the row – forget"));
  }
}

// ---------------------------------------------------- pokrętło: ekran głośności (czarne tło, pierścień, duża liczba)
// Wygląd jak na stronie projektu: zasłania okładkę i przyciski, pokazuje tylko pierścień, procent i nazwę głośnika.
static lv_obj_t *vol_ov = nullptr, *vol_arc, *vol_num, *vol_pct, *vol_cap;
static uint32_t vol_arc_until = 0;
static void vol_ov_hide() {
  vol_arc_until = 0;
  if (vol_ov) lv_obj_add_flag(vol_ov, LV_OBJ_FLAG_HIDDEN);
}
static void ev_vol_ov(lv_event_t *) { vol_ov_hide(); }   // dotknięcie zamyka ekran głośności od razu
static void vol_ov_create() {
  vol_ov = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(vol_ov);
  lv_obj_set_size(vol_ov, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(vol_ov, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(vol_ov, LV_OPA_COVER, 0);
  lv_obj_clear_flag(vol_ov, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(vol_ov, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(vol_ov, ev_vol_ov, LV_EVENT_CLICKED, NULL);

  vol_arc = lv_arc_create(vol_ov);
  lv_obj_set_size(vol_arc, 404, 404);
  lv_obj_center(vol_arc);
  lv_arc_set_rotation(vol_arc, 270);           // start u góry, pełne koło
  lv_arc_set_bg_angles(vol_arc, 0, 360);
  lv_arc_set_range(vol_arc, 0, 100);
  lv_obj_remove_style(vol_arc, NULL, LV_PART_KNOB);
  lv_obj_clear_flag(vol_arc, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_width(vol_arc, 18, LV_PART_MAIN);
  lv_obj_set_style_arc_width(vol_arc, 18, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(vol_arc, lv_color_hex(0x2C2C2E), LV_PART_MAIN);
  lv_obj_set_style_arc_color(vol_arc, lv_color_hex(COL_ACCENT), LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(vol_arc, true, LV_PART_INDICATOR);

  // liczba (czcionka zegara 120 px) i "%" obok, wyrównane do dołu cyfr
  lv_obj_t *row = lv_obj_create(vol_ov);
  lv_obj_remove_style_all(row);
  lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lv_obj_set_style_pad_column(row, 4, 0);
  lv_obj_align(row, LV_ALIGN_CENTER, 0, -14);
  lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
  vol_num = lv_label_create(row);
  lv_obj_set_style_text_font(vol_num, &font_clock, 0);
  lv_obj_set_style_text_color(vol_num, lv_color_hex(COL_TEXT), 0);
  vol_pct = lv_label_create(row);
  lv_obj_set_style_text_font(vol_pct, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(vol_pct, lv_color_hex(COL_TEXT), 0);
  lv_obj_set_style_pad_bottom(vol_pct, 22, 0);
  lv_label_set_text(vol_pct, "%");

  vol_cap = lv_label_create(vol_ov);
  lv_obj_set_style_text_font(vol_cap, &font_pl_22, 0);
  lv_obj_set_style_text_color(vol_cap, lv_color_hex(0xA1A1A6), 0);
  lv_obj_set_width(vol_cap, 280);
  lv_obj_set_style_text_align(vol_cap, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(vol_cap, LV_LABEL_LONG_DOT);
  lv_obj_align(vol_cap, LV_ALIGN_CENTER, 0, 78);
}
void music_vol_step(int delta) {
  Lock l;
  if (!l.ok) return;
  lv_display_trigger_activity(NULL);
  if (cur_vol < 0) { toast(T("Tego urządzenia nie da się ściszać", "This device has no volume control")); return; }
  cur_vol += delta;
  if (cur_vol > 100) cur_vol = 100;
  if (cur_vol < 0) cur_vol = 0;
  vol_cmd_t = millis();
  char b[16];
  snprintf(b, sizeof(b), "vol:%d", cur_vol);
  spotify_cmd(b);
  if (!vol_ov) vol_ov_create();
  lv_arc_set_value(vol_arc, cur_vol);
  snprintf(b, sizeof(b), "%d", cur_vol);
  lv_label_set_text(vol_num, b);
  lv_label_set_text(vol_cap, cur_dev_label.length() ? cur_dev_label.c_str() : T("Głośność", "Volume"));
  lv_obj_clear_flag(vol_ov, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(vol_ov);
  vol_arc_until = millis() + 1500;
}
// ---------------------------------------------------- przycisk głośności: duży suwak i procent
// Czarny ekran jak przy pokrętle; przeciągnięcie suwaka zmienia głośność na bieżąco (co 300 ms i po puszczeniu).
static lv_obj_t *vs_ov = nullptr, *vs_slider, *vs_knob, *vs_num, *vs_cap;
static uint32_t vs_until = 0, vs_sent_t = 0;
static void vs_hide() {
  vs_until = 0;
  if (vs_ov) lv_obj_add_flag(vs_ov, LV_OBJ_FLAG_HIDDEN);
}
static void vs_send() {
  vol_cmd_t = vs_sent_t = millis();
  char b[16];
  snprintf(b, sizeof(b), "vol:%d", cur_vol);
  spotify_cmd(b);
}
static void ev_vs_bg(lv_event_t *) { vs_hide(); }   // dotknięcie poza suwakiem zamyka
static void vs_set(int v, bool anim) {   // pasek (lv_bar) + biała gałka przesuwana ręcznie
  lv_bar_set_value(vs_slider, v, anim ? LV_ANIM_ON : LV_ANIM_OFF);
  int w = lv_obj_get_width(vs_slider);
  lv_obj_align(vs_knob, LV_ALIGN_LEFT_MID, 4 + (w - 8 - 52) * v / 100, 0);
}
static void ev_vs_slider(lv_event_t *e) {   // przeciąganie po pasku
  lv_event_code_t c = lv_event_get_code(e);
  vs_until = millis() + 4000;
  lv_display_trigger_activity(NULL);
  lv_point_t p;
  lv_indev_get_point(lv_indev_active(), &p);
  lv_area_t a;
  lv_obj_get_coords(vs_slider, &a);
  int v = (p.x - a.x1 - 30) * 100 / (lv_area_get_width(&a) - 60);
  v = LV_CLAMP(0, v, 100);
  if (v != cur_vol) vs_set(v, false);
  cur_vol = v;
  char b[8];
  snprintf(b, sizeof(b), "%d", cur_vol);
  lv_label_set_text(vs_num, b);
  if (c == LV_EVENT_RELEASED || millis() - vs_sent_t > 300) vs_send();
}
static void vs_step(lv_event_t *e) {   // przyciski − / +
  int d = (int)(intptr_t)lv_event_get_user_data(e);
  cur_vol = LV_CLAMP(0, cur_vol + d, 100);
  vs_set(cur_vol, true);
  char b[8];
  snprintf(b, sizeof(b), "%d", cur_vol);
  lv_label_set_text(vs_num, b);
  vs_until = millis() + 4000;
  vs_send();
}
static lv_obj_t *vs_round_btn(lv_obj_t *par, const char *sym, int d, lv_align_t al, int x) {
  lv_obj_t *b = lv_button_create(par);
  lv_obj_set_size(b, 72, 72);
  lv_obj_align(b, al, x, 120);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(b, lv_color_hex(0x1C1C1E), 0);
  lv_obj_set_style_bg_color(b, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_add_event_cb(b, vs_step, LV_EVENT_CLICKED, (void *)(intptr_t)d);
  lv_obj_t *l = lv_label_create(b);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_32, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(COL_TEXT), 0);
  lv_label_set_text(l, sym);
  lv_obj_center(l);
  return b;
}
static void vs_create() {
  vs_ov = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(vs_ov);
  lv_obj_set_size(vs_ov, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(vs_ov, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(vs_ov, LV_OPA_COVER, 0);
  lv_obj_clear_flag(vs_ov, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(vs_ov, LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_add_flag(vs_ov, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(vs_ov, ev_vs_bg, LV_EVENT_CLICKED, NULL);

  vs_cap = lv_label_create(vs_ov);
  lv_obj_set_style_text_font(vs_cap, &font_pl_22, 0);
  lv_obj_set_style_text_color(vs_cap, lv_color_hex(0xA1A1A6), 0);
  lv_obj_set_width(vs_cap, 340);
  lv_obj_set_style_text_align(vs_cap, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(vs_cap, LV_LABEL_LONG_DOT);
  lv_obj_align(vs_cap, LV_ALIGN_TOP_MID, 0, 56);

  lv_obj_t *row = lv_obj_create(vs_ov);   // duża liczba + "%"
  lv_obj_remove_style_all(row);
  lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lv_obj_set_style_pad_column(row, 4, 0);
  lv_obj_align(row, LV_ALIGN_CENTER, 0, -60);
  lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
  vs_num = lv_label_create(row);
  lv_obj_set_style_text_font(vs_num, &font_clock, 0);
  lv_obj_set_style_text_color(vs_num, lv_color_hex(COL_TEXT), 0);
  lv_obj_t *pct = lv_label_create(row);
  lv_obj_set_style_text_font(pct, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(pct, lv_color_hex(COL_TEXT), 0);
  lv_obj_set_style_pad_bottom(pct, 22, 0);
  lv_label_set_text(pct, "%");

  vs_slider = lv_bar_create(vs_ov);   // gruby pasek na prawie całą szerokość, przeciągany palcem
  lv_obj_set_size(vs_slider, 392, 60);
  lv_obj_align(vs_slider, LV_ALIGN_CENTER, 0, 40);
  lv_bar_set_range(vs_slider, 0, 100);
  lv_obj_add_flag(vs_slider, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(vs_slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_set_ext_click_area(vs_slider, 24);
  lv_obj_set_style_radius(vs_slider, 30, LV_PART_MAIN);
  lv_obj_set_style_radius(vs_slider, 30, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(vs_slider, lv_color_hex(0x2C2C2E), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(vs_slider, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(vs_slider, lv_color_hex(COL_ACCENT), LV_PART_INDICATOR);
  lv_obj_set_style_anim_duration(vs_slider, 150, 0);
  lv_obj_add_event_cb(vs_slider, ev_vs_slider, LV_EVENT_PRESSED, NULL);
  lv_obj_add_event_cb(vs_slider, ev_vs_slider, LV_EVENT_PRESSING, NULL);
  lv_obj_add_event_cb(vs_slider, ev_vs_slider, LV_EVENT_RELEASED, NULL);
  vs_knob = lv_obj_create(vs_slider);
  lv_obj_remove_style_all(vs_knob);
  lv_obj_set_size(vs_knob, 52, 52);
  lv_obj_set_style_radius(vs_knob, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(vs_knob, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_bg_opa(vs_knob, LV_OPA_COVER, 0);
  lv_obj_clear_flag(vs_knob, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(vs_knob, LV_OBJ_FLAG_IGNORE_LAYOUT);

  vs_round_btn(vs_ov, LV_SYMBOL_MINUS, -5, LV_ALIGN_CENTER, -90);
  vs_round_btn(vs_ov, LV_SYMBOL_PLUS, 5, LV_ALIGN_CENTER, 90);
}
static void ev_vol_btn(lv_event_t *) {
  if (cur_vol < 0) { toast(T("Tego urządzenia nie da się ściszać", "This device has no volume control")); return; }
  if (!vs_ov) vs_create();
  lv_obj_clear_flag(vs_ov, LV_OBJ_FLAG_HIDDEN);
  lv_obj_update_layout(vs_ov);
  vs_set(cur_vol, false);
  char b[8];
  snprintf(b, sizeof(b), "%d", cur_vol);
  lv_label_set_text(vs_num, b);
  lv_label_set_text(vs_cap, cur_dev_label.length() ? cur_dev_label.c_str() : T("Głośność", "Volume"));
  lv_obj_clear_flag(vs_ov, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(vs_ov);
  vs_until = millis() + 4000;
}
static void vol_arc_tick() {
  if (vol_arc_until && (int32_t)(millis() - vol_arc_until) >= 0) vol_ov_hide();
  if (vs_until && (int32_t)(millis() - vs_until) >= 0) vs_hide();
  if (vs_until && cur_vol >= 0 && millis() - vol_cmd_t > 3000 && lv_bar_get_value(vs_slider) != cur_vol) {   // zmiana z innego urządzenia
    vs_set(cur_vol, true);
    char b[8];
    snprintf(b, sizeof(b), "%d", cur_vol);
    lv_label_set_text(vs_num, b);
  }
}

// ---------------------------------------------------- natychmiastowa zmiana utworu
// Spotify przełącza dźwięk od razu, ale swój stan zgłasza z 1–2 s opóźnieniem. Ekran pokazuje więc
// następny utwór z kolejki (pobrany zawczasu, okładka już w pamięci flash), a odczyt ze Spotify tylko to potwierdza.
static void render_track(const TrackInfo &t) {
  cur_title = t.title;
  cur_artist_full = t.artist;
  cur_art_url = t.art;
  cur_album_name = t.album;
  cur_artist_name = t.album.length() ? t.artist : String("");
  int cm = cur_artist_name.indexOf(", ");
  if (cm > 0) cur_artist_name = cur_artist_name.substring(0, cm);
  np_text = t.title + (t.artist.length() ? String("  ·  ") + t.artist : String(""));
  lv_label_set_text(lbl_title, t.title.c_str());
  lv_label_set_text(lbl_artist, t.artist.c_str());
  liked = -1;   // polubienie nowego utworu dopiero z odczytu
  like_badge_update();
  dur_ms = t.dur;
  pos_ms = 0;
  pos_base_t = millis();
  if (t.dur) {
    lv_bar_set_range(bar, 0, (int32_t)(t.dur / 1000) > 0 ? (int32_t)(t.dur / 1000) : 1);
    lv_bar_set_value(bar, 0, LV_ANIM_OFF);
    char b[12];
    fmt_time(b, 0);
    lv_label_set_text(lbl_pos, b);
    fmt_time(b, t.dur);
    lv_label_set_text(lbl_dur, b);
  }
  // okładka z pamięci flash – tylko gdy wątek Spotify akurat nie zapisuje do bufora okładki
  uint32_t col;
  if (t.art.length() && !spotify_art_busy() && art_cache_get(t.art.c_str(), (uint16_t *)art_buf, col)) {
    lv_image_cache_drop(&art_dsc);
    lv_image_set_src(img_art, &art_dsc);
    lv_obj_clear_flag(img_art, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(img_art);
    art_shown_url = t.art;
    art_color = col;
    apply_bg();
  } else {
    lv_obj_add_flag(img_art, LV_OBJ_FLAG_HIDDEN);
    art_shown_url = "";
  }
}
static TrackInfo current_track() {
  TrackInfo t;
  t.title = cur_title;
  t.artist = cur_artist_full;
  t.album = cur_album_name;
  t.art = cur_art_url;
  t.dur = dur_ms;
  t.valid = cur_title.length() > 0;
  return t;
}
static void hist_push(const TrackInfo &t) {
  if (!t.valid) return;
  if (hist_n == UPC) { for (int i = 1; i < UPC; i++) hist[i - 1] = hist[i]; hist_n--; }
  hist[hist_n++] = t;
}
static void stale_add(const String &t) {
  if (stale_n < 8) stale[stale_n++] = t;
}
static void ui_skip(bool fwd) {
  uint32_t now_pos = pos_ms + (playing ? millis() - pos_base_t : 0);
  if (fwd) {
    if (upc_pos < upc_n && upc_for == cur_title) {   // kolejny z kolejki – od razu
      hist_push(current_track());
      stale_add(cur_title);
      TrackInfo t = upc[upc_pos++];
      upc_for = t.title;
      render_track(t);
      opt_until = millis() + 4000;
    }
    spotify_cmd("next");
  } else {
    if (now_pos > 3000) {   // Spotify zacznie ten sam utwór od początku
      pos_ms = 0;
      pos_base_t = millis();
      lv_bar_set_value(bar, 0, LV_ANIM_OFF);
    } else if (hist_n > 0 && hist[hist_n - 1].title != cur_title) {   // poprzedni z historii – od razu
      TrackInfo back = hist[--hist_n];
      TrackInfo now = current_track();
      if (upc_pos > 0 && upc[upc_pos - 1].title == now.title) {
        upc_pos--;   // obecny wraca na początek kolejki
      } else {
        if (upc_n == UPC) upc_n--;
        for (int i = upc_n; i > upc_pos; i--) upc[i] = upc[i - 1];
        upc[upc_pos] = now;
        upc_n++;
      }
      upc_for = back.title;
      stale_add(cur_title);
      render_track(back);
      opt_until = millis() + 4000;
    }
    spotify_cmd("prev");
  }
}
void music_skip(bool fwd) {   // z przycisków sprzętowych / gestów obudową
  Lock l;
  if (l.ok) ui_skip(fwd);
}
// kolejka z wyprzedzeniem (z wątku Spotify): for_title = utwór, po którym te zagrają
void music_queue_begin(const char *for_title) {
  Lock l;
  if (!l.ok) return;
  upc_for = for_title;
  upc_n = upc_pos = 0;
}
void music_queue_add(const char *title, const char *artist, const char *album, const char *art, uint32_t dur) {
  Lock l;
  if (!l.ok || upc_n >= UPC || !title[0]) return;
  TrackInfo &t = upc[upc_n++];
  t.title = title;
  t.artist = artist;
  t.album = album;
  t.art = art;
  t.dur = dur;
  t.valid = true;
}
