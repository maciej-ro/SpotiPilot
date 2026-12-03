#pragma once
#include <Arduino.h>
// Dziennik zdarzeń (ostatnie 48), przetrwa restart programowy i awarię (pamięć RTC)
void ev_log(const char *fmt, ...);
String ev_html();   // wpisy od najnowszego, gotowe do wstawienia w stronę
