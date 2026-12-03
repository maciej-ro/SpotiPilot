#include "evlog.h"
#include <time.h>
#include <stdarg.h>
#include "i18n.h"

#define EV_N 48
#define EV_LEN 60
struct Ev { uint32_t t; uint32_t up; char txt[EV_LEN]; };
RTC_NOINIT_ATTR static Ev evs[EV_N];
RTC_NOINIT_ATTR static uint32_t ev_head, ev_magic;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

void ev_log(const char *fmt, ...) {
  char b[EV_LEN];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof(b), fmt, ap);
  va_end(ap);
  time_t now = time(NULL);
  portENTER_CRITICAL(&mux);
  if (ev_magic != 0xE7106) { memset(evs, 0, sizeof(evs)); ev_head = 0; ev_magic = 0xE7106; }
  Ev &e = evs[ev_head % EV_N];
  e.t = now > 1700000000 ? (uint32_t)now : 0;
  e.up = millis() / 1000;
  memcpy(e.txt, b, EV_LEN);
  ev_head++;
  portEXIT_CRITICAL(&mux);
  Serial.printf("[dziennik] %s\n", b);
}

static String esc_html(const char *s) {
  String o;
  for (; *s; s++) {
    if (*s == '<') o += "&lt;"; else if (*s == '>') o += "&gt;"; else if (*s == '&') o += "&amp;"; else o += *s;
  }
  return o;
}

String ev_html() {
  if (ev_magic != 0xE7106 || !ev_head) return "";
  String h;
  uint32_t n = ev_head < EV_N ? ev_head : EV_N;
  for (uint32_t k = 0; k < n; k++) {
    Ev e;
    portENTER_CRITICAL(&mux);
    e = evs[(ev_head - 1 - k) % EV_N];
    portEXIT_CRITICAL(&mux);
    e.txt[EV_LEN - 1] = 0;
    char when[32];
    if (e.t) {
      time_t tt = e.t;
      struct tm t;
      localtime_r(&tt, &t);
      strftime(when, sizeof(when), "%d.%m %H:%M:%S", &t);
    } else {
      snprintf(when, sizeof(when), T("%lu s po starcie", "%lu s after boot"), (unsigned long)e.up);
    }
    h += String("<div class=ev><span>") + when + "</span>" + esc_html(e.txt) + "</div>";
  }
  return h;
}
