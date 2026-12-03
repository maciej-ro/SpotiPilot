#pragma once
#include "src/port_bsp/i2c_bsp.h"
// Akcelerometr QMI8658 (wybudzanie podniesieniem, obrót ekranu)
bool imu_begin(I2cMasterBus &bus);
bool imu_read(float &x, float &y, float &z, float &gx, float &gy, float &gz);   // przyspieszenie [g], obrót [°/s]
