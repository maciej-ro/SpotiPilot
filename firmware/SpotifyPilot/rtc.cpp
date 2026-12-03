#include "rtc.h"

static i2c_master_dev_handle_t dev = NULL;
static I2cMasterBus *bus_ = NULL;
static uint8_t bcd2(uint8_t v) { return (v >> 4) * 10 + (v & 15); }
static uint8_t tobcd(int v) { return (uint8_t)((v / 10) << 4 | (v % 10)); }

// dni od 1970-01-01 (algorytm "days from civil")
static long days_from_civil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  long era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (long)doe - 719468;
}

bool rtc_begin(I2cMasterBus &bus) {
  bus_ = &bus;
  if (i2c_master_probe(bus.Get_I2cBusHandle(), 0x51, 50) != ESP_OK) return false;
  i2c_device_config_t cfg = {};
  cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  cfg.device_address = 0x51;
  cfg.scl_speed_hz = 300000;
  return i2c_master_bus_add_device(bus.Get_I2cBusHandle(), &cfg, &dev) == ESP_OK;
}

bool rtc_read(time_t &utc) {
  if (!dev) return false;
  uint8_t b[7];
  if (bus_->i2c_read_buff(dev, 0x04, b, 7) != ESP_OK) return false;
  if (b[0] & 0x80) return false;   // OS: oscylator stał – czas nieważny
  int sec = bcd2(b[0] & 0x7F), min = bcd2(b[1] & 0x7F), hour = bcd2(b[2] & 0x3F);
  int day = bcd2(b[3] & 0x3F), mon = bcd2(b[5] & 0x1F), year = 2000 + bcd2(b[6]);
  if (mon < 1 || mon > 12 || day < 1 || day > 31 || year < 2024) return false;
  utc = (time_t)days_from_civil(year, mon, day) * 86400 + hour * 3600 + min * 60 + sec;
  return true;
}

bool rtc_write(time_t utc) {
  if (!dev) return false;
  struct tm t;
  gmtime_r(&utc, &t);
  uint8_t b[7] = {tobcd(t.tm_sec), tobcd(t.tm_min), tobcd(t.tm_hour), tobcd(t.tm_mday),
                  (uint8_t)t.tm_wday, tobcd(t.tm_mon + 1), tobcd(t.tm_year % 100)};   // zapis zeruje też flagę OS
  return bus_->i2c_write_buff(dev, 0x04, b, 7) == ESP_OK;
}
