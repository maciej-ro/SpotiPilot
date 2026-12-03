#pragma once
#include <stdint.h>
// Pamięć okładek w flashu (5 MB, ~110 okładek już przetworzonych do wyświetlenia)
bool art_cache_begin();                                     // false = brak partycji (wymaga wgrania kablem)
bool art_cache_get(const char *url, uint16_t *buf, uint32_t &color);
void art_cache_put(const char *url, const uint16_t *buf, uint32_t color);
bool art_cache_has(const char *url);
int art_cache_count();
int art_cache_capacity();
bool art_cache_ok();
void art_cache_clear();
