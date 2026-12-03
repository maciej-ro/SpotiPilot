#include "imu.h"

static i2c_master_dev_handle_t dev = NULL;
static I2cMasterBus *bus_ = NULL;

static bool wr(uint8_t reg, uint8_t v) { return bus_->i2c_write_buff(dev, reg, &v, 1) == ESP_OK; }

bool imu_begin(I2cMasterBus &bus) {
  bus_ = &bus;
  static const uint8_t ADDRS[] = {0x6B, 0x6A};
  for (uint8_t addr : ADDRS) {
    if (i2c_master_probe(bus.Get_I2cBusHandle(), addr, 50) != ESP_OK) continue;
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.device_address = addr;
    cfg.scl_speed_hz = 300000;
    if (i2c_master_bus_add_device(bus.Get_I2cBusHandle(), &cfg, &dev) != ESP_OK) continue;
    uint8_t id = 0;
    if (bus.i2c_read_buff(dev, 0x00, &id, 1) == ESP_OK && id == 0x05) {
      wr(0x02, 0x40);   // CTRL1: automatyczne zwiększanie adresu, little-endian
      wr(0x03, 0x16);   // CTRL2: ±4 g, ~117 Hz
      wr(0x04, 0x56);   // CTRL3: żyroskop ±512 °/s, ~117 Hz
      wr(0x08, 0x03);   // CTRL7: włącz akcelerometr i żyroskop
      return true;
    }
    i2c_master_bus_rm_device(dev);
    dev = NULL;
  }
  return false;
}

bool imu_read(float &x, float &y, float &z, float &gx, float &gy, float &gz) {
  if (!dev) return false;
  uint8_t b[12];   // przyspieszenie (0x35…) i zaraz za nim prędkość obrotu (0x3B…)
  if (bus_->i2c_read_buff(dev, 0x35, b, 12) != ESP_OK) return false;
  auto v = [&b](int i) { return (int16_t)(b[i] | b[i + 1] << 8); };
  x = v(0) / 8192.0f;
  y = v(2) / 8192.0f;
  z = v(4) / 8192.0f;
  gx = v(6) / 64.0f;   // ±512 °/s -> 64 LSB na °/s
  gy = v(8) / 64.0f;
  gz = v(10) / 64.0f;
  return true;
}
