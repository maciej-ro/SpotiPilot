#ifndef BSP_LVGL_PORT_H
#define BSP_LVGL_PORT_H

#include "./src/port_bsp/i2c_bsp.h"

bool bsp_lvgl_lock(int timeout_ms);
void bsp_lvgl_unlock(void);
void bsp_lvgl_init(I2cMasterBus& i2cbus);

void Lcd_SetBacklight(uint8_t brightness);
void bsp_set_rotation(int quarter);   // 0..3 (×90°), pod blokadą LVGL
void bsp_display_sleep();             // ekran w uśpienie (przed głębokim snem płytki)
void bsp_render_stats(uint32_t &avg_us, uint32_t &max_us);   // czas rysowania klatki

#endif
