#pragma once
#include <time.h>
#include "src/port_bsp/i2c_bsp.h"
// Zegar sprzętowy PCF85063 (podtrzymywany) – czas UTC
bool rtc_begin(I2cMasterBus &bus);
bool rtc_read(time_t &utc);    // false, gdy zegar był zatrzymany (czas nieważny)
bool rtc_write(time_t utc);
