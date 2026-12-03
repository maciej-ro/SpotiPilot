#include "artcache.h"
#include <Arduino.h>
#include <LittleFS.h>
#include "music_ui.h"

// Stałe "szuflady" na okładki nadpisywane po kolei (najstarsza ustępuje nowej) – bez fragmentacji,
// a indeks (skróty adresów) mieści się w RAM i przeszukuje w mikrosekundach.
#define CAP 105
#define IMG_BYTES (MUSIC_ART_SIZE * MUSIC_ART_SIZE * 2)
static uint32_t hashes[CAP];
static uint16_t head = 0;
static bool ok = false;
static SemaphoreHandle_t mux;

static uint32_t fnv(const char *s) {   // skrót adresu obrazka
  uint32_t h = 2166136261u;
  for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
  return h ? h : 1;
}
static void slot_path(char *p, int i) { snprintf(p, 16, "/s%03d", i); }
static void save_index() {
  File f = LittleFS.open("/idx", "w");
  if (!f) return;
  f.write((const uint8_t *)&head, sizeof(head));
  f.write((const uint8_t *)hashes, sizeof(hashes));
  f.close();
}

bool art_cache_begin() {
  mux = xSemaphoreCreateMutex();
  ok = LittleFS.begin(true, "/covers", 4, "covers");   // pierwsze uruchomienie: sformatuj partycję
  if (!ok) return false;
  memset(hashes, 0, sizeof(hashes));
  File f = LittleFS.open("/idx", "r");
  if (f) {
    if (f.read((uint8_t *)&head, sizeof(head)) != sizeof(head) || f.read((uint8_t *)hashes, sizeof(hashes)) != sizeof(hashes) || head >= CAP) {
      memset(hashes, 0, sizeof(hashes));
      head = 0;
    }
    f.close();
  }
  return true;
}
bool art_cache_ok() { return ok; }
int art_cache_capacity() { return CAP; }
int art_cache_count() {
  int n = 0;
  for (int i = 0; i < CAP; i++) n += hashes[i] != 0;
  return n;
}

bool art_cache_has(const char *url) {
  if (!ok) return false;
  uint32_t h = fnv(url);
  for (int i = 0; i < CAP; i++) if (hashes[i] == h) return true;
  return false;
}

bool art_cache_get(const char *url, uint16_t *buf, uint32_t &color) {
  if (!ok || !xSemaphoreTake(mux, pdMS_TO_TICKS(500))) return false;
  uint32_t h = fnv(url);
  bool hit = false;
  for (int i = 0; i < CAP && !hit; i++) {
    if (hashes[i] != h) continue;
    char p[16];
    slot_path(p, i);
    File f = LittleFS.open(p, "r");
    if (f) {
      uint32_t chk = 0;
      hit = f.read((uint8_t *)&chk, 4) == 4 && chk == h && f.read((uint8_t *)&color, 4) == 4 &&
            f.read((uint8_t *)buf, IMG_BYTES) == IMG_BYTES;
      f.close();
    }
    if (!hit) hashes[i] = 0;   // uszkodzony wpis
  }
  xSemaphoreGive(mux);
  return hit;
}

void art_cache_put(const char *url, const uint16_t *buf, uint32_t color) {
  if (!ok || !xSemaphoreTake(mux, pdMS_TO_TICKS(500))) return;
  uint32_t h = fnv(url);
  int slot = head;
  for (int i = 0; i < CAP; i++) if (hashes[i] == h) { slot = i; break; }   // już jest – odśwież w miejscu
  char p[16];
  slot_path(p, slot);
  File f = LittleFS.open(p, "w");
  if (f) {
    bool good = f.write((const uint8_t *)&h, 4) == 4 && f.write((const uint8_t *)&color, 4) == 4 &&
                f.write((const uint8_t *)buf, IMG_BYTES) == IMG_BYTES;
    f.close();
    hashes[slot] = good ? h : 0;
    if (slot == head) head = (head + 1) % CAP;
    save_index();
  }
  xSemaphoreGive(mux);
}

void art_cache_clear() {
  if (!ok || !xSemaphoreTake(mux, pdMS_TO_TICKS(2000))) return;
  for (int i = 0; i < CAP; i++) {
    if (!hashes[i]) continue;
    char p[16];
    slot_path(p, i);
    LittleFS.remove(p);
  }
  memset(hashes, 0, sizeof(hashes));
  head = 0;
  save_index();
  xSemaphoreGive(mux);
}
