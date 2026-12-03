#pragma once


#include "i2c_bsp.h"

void Custom_PmicRegisterInit(void);
void Custom_PmicPortInit(I2cMasterBus *i2cbus, uint8_t dev_addr);

void Axp2101_SetAldo3(uint8_t vol);
// Bateria (AXP2101)
int  Axp2101_BatteryPercent();   // 0-100, -1 gdy brak danych
bool Axp2101_IsCharging();
bool Axp2101_UsbPowered();

void Axp2101_EnablePwrKey();      // krótkie naciśnięcie PWR -> zdarzenie
bool Axp2101_PwrShortPressed();   // czy PWR został krótko naciśnięty (od ostatniego sprawdzenia)
int  Axp2101_BattVoltage();       // mV, 0 gdy brak baterii
