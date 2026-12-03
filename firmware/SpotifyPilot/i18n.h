#pragma once
#include <stdint.h>
// Język interfejsu: 0 = polski, 1 = angielski (ustawienie "lang" w NVS, zmiana wymaga restartu)
extern volatile uint8_t g_lang;
#define T(pl, en) (g_lang ? (en) : (pl))
