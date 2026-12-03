#include "bsp_lvgl_port.h"
#include "lvgl.h"
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_vendor.h>
#include "src/externLib/esp_lcd_sh8601.h"
#include "user_config.h"
#include "lcd_touch.h"
#include "./src/port_bsp/axp2101_bsp.h"

static esp_lcd_panel_handle_t panel_handle = NULL;
static esp_lcd_panel_io_handle_t io_handle = NULL;

static lv_display_t *disp = NULL;
static lv_indev_t *indev_drv;
static SemaphoreHandle_t lvgl_mux = NULL;
LcdTouchPanel *touch_dev = NULL;

static uint8_t *rot_buf = NULL;

#define LCD_BIT_PER_PIXEL (16)
#define BYTES_PER_PIXEL (LV_COLOR_FORMAT_GET_SIZE(LV_COLOR_FORMAT_RGB565))
#define BUFF_SIZE (BSP_LCD_H_RES * 12 * BYTES_PER_PIXEL)   // 2 bufory × 12 linii

static const sh8601_lcd_init_cmd_t lcd_init_cmds[] = {
  { 0x11, (uint8_t[]){ 0x00 }, 0, 600 },
  { 0xFE, (uint8_t[]){ 0x20 }, 1, 0 },
  { 0x19, (uint8_t[]){ 0x10 }, 1, 0 },
  { 0x1C, (uint8_t[]){ 0xA0 }, 1, 0 },
  { 0xFE, (uint8_t[]){ 0x00 }, 1, 0 },
  { 0xC4, (uint8_t[]){ 0x80 }, 1, 0 },
  { 0x3A, (uint8_t[]){ 0x55 }, 1, 0 },
  { 0x35, (uint8_t[]){ 0x00 }, 1, 0 },
  { 0x36, (uint8_t[]){ BSP_LCD_MADCTL }, 1, 0 },
  { 0x53, (uint8_t[]){ 0x20 }, 1, 0 },
  { 0x51, (uint8_t[]){ 0xFF }, 1, 0 },
  { 0x63, (uint8_t[]){ 0xFF }, 1, 0 },
  { 0x2A, (uint8_t[]){ 0x00, 0x00, 0x01, 0xDF }, 4, 0 },
  { 0x2B, (uint8_t[]){ 0x00, 0x00, 0x01, 0xDF }, 4, 0 },
  { 0x29, (uint8_t[]){ 0x00 }, 0, 100 },
};

/* Display flushing */
// pomiar: ile trwa narysowanie i wysłanie jednej klatki (średnia ruchoma i maksimum)
static uint32_t rt_start = 0, rt_avg_us = 0, rt_max_us = 0;
static uint32_t rt_win_ms = 0, rt_prev_max = 0;
static void render_time_cb(lv_event_t *e) {
  if (lv_event_get_code(e) == LV_EVENT_REFR_START) { rt_start = (uint32_t)esp_timer_get_time(); return; }
  uint32_t d = (uint32_t)esp_timer_get_time() - rt_start;
  rt_avg_us = rt_avg_us ? (rt_avg_us * 7 + d) / 8 : d;
  uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
  if (now < 15000) return;   // start (logowanie, pierwsze okładki) nie liczy się do maksimum
  if (now - rt_win_ms >= 60000) { rt_prev_max = rt_max_us; rt_max_us = 0; rt_win_ms = now; }   // okno ~1 min
  if (d > rt_max_us) rt_max_us = d;
}
void bsp_render_stats(uint32_t &avg_us, uint32_t &max_us) { avg_us = rt_avg_us; max_us = rt_max_us > rt_prev_max ? rt_max_us : rt_prev_max; }

void my_disp_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *color_p) {
  lv_draw_sw_rgb565_swap(color_p, lv_area_get_width(area) * lv_area_get_height(area));
  const int offsetx1 = area->x1;
  const int offsetx2 = area->x2;
  const int offsety1 = area->y1;
  const int offsety2 = area->y2;

  lv_display_rotation_t rot = lv_display_get_rotation(disp);
  if (rot != LV_DISPLAY_ROTATION_0 && rot_buf) {   // obrót programowy (akcelerometr)
    int32_t w = lv_area_get_width(area), h = lv_area_get_height(area);
    lv_area_t a = *area;
    lv_display_rotate_area(disp, &a);
    int32_t dst_stride = (rot == LV_DISPLAY_ROTATION_180 ? w : h) * 2;
    lv_draw_sw_rotate(color_p, rot_buf, w, h, w * 2, dst_stride, rot, LV_COLOR_FORMAT_RGB565);
    esp_lcd_panel_draw_bitmap(panel_handle, a.x1, a.y1, a.x2 + 1, a.y2 + 1, rot_buf);
    return;
  }
  esp_lcd_panel_draw_bitmap(panel_handle, offsetx1, offsety1, offsetx2 + 1, offsety2 + 1, color_p);
  // flush_ready dopiero po zakończeniu transmisji DMA (notify_flush_ready) – inaczej przy
  // jednym buforze LVGL nadpisuje dane w trakcie wysyłania i na ekranie pojawiają się paski
}

static bool notify_flush_ready(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *) {
  if (disp) lv_display_flush_ready(disp);
  return false;
}

void my_disp_rounder(lv_event_t *e) {
  lv_area_t *area = (lv_area_t *)lv_event_get_param(e);

  uint16_t x1 = area->x1;
  uint16_t x2 = area->x2;

  uint16_t y1 = area->y1;
  uint16_t y2 = area->y2;

  area->x1 = (x1 >> 1) << 1;
  area->y1 = (y1 >> 1) << 1;

  area->x2 = ((x2 >> 1) << 1) + 1;
  area->y2 = ((y2 >> 1) << 1) + 1;
}

void increase_lvgl_tick(void *arg) {
  lv_tick_inc(LVGL_TICK_PERIOD_MS);
}

bool bsp_lvgl_lock(int timeout_ms) {
  assert(lvgl_mux && "bsp_display_start must be called first");

  const TickType_t timeout_ticks = (timeout_ms == 0) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
  return xSemaphoreTake(lvgl_mux, timeout_ticks) == pdTRUE;
}

void bsp_lvgl_unlock(void) {
  assert(lvgl_mux && "bsp_display_start must be called first");
  xSemaphoreGive(lvgl_mux);
}

static void lvgl_port_task(void *arg) {
  uint32_t task_delay_ms = LVGL_TASK_MAX_DELAY_MS;
  while (1) {
    if (bsp_lvgl_lock(0)) {
      task_delay_ms = lv_timer_handler();
      bsp_lvgl_unlock();
    }
    if (task_delay_ms > LVGL_TASK_MAX_DELAY_MS) {
      task_delay_ms = LVGL_TASK_MAX_DELAY_MS;
    } else if (task_delay_ms < LVGL_TASK_MIN_DELAY_MS) {
      task_delay_ms = LVGL_TASK_MIN_DELAY_MS;
    }
    vTaskDelay(pdMS_TO_TICKS(task_delay_ms));
  }
}

static void my_touchpad_read(lv_indev_t * indev, lv_indev_data_t *indevData) {
  uint16_t x = 0x00;
  uint16_t y = 0x00;
  if (touch_dev->GetCoords(&x, &y)) {
    indevData->point.x = x;
    indevData->point.y = y;
    if (indevData->point.x > BSP_LCD_H_RES)
      indevData->point.x = BSP_LCD_H_RES;
    if (indevData->point.y > BSP_LCD_V_RES)
      indevData->point.y = BSP_LCD_V_RES;
    indevData->state = LV_INDEV_STATE_PRESSED;
  } else {
    indevData->state = LV_INDEV_STATE_RELEASED;
  }
}

static int DisplayPort_DispReset(void) {
  Axp2101_SetAldo3(1);
  vTaskDelay(pdMS_TO_TICKS(100));
  Axp2101_SetAldo3(0);
  vTaskDelay(pdMS_TO_TICKS(100));
  Axp2101_SetAldo3(1);
  vTaskDelay(pdMS_TO_TICKS(100));
  return ESP_OK;
}

void bsp_lvgl_init(I2cMasterBus &i2cbus) {
  touch_dev = new LcdTouchPanel(i2cbus, 0x5A);
  lvgl_mux = xSemaphoreCreateMutex();
  assert(lvgl_mux);
  /*lcd init*/
  spi_bus_config_t buscfg = {};
  buscfg.sclk_io_num = BSP_LCD_PCLK;
  buscfg.data0_io_num = BSP_LCD_DATA0;
  buscfg.data1_io_num = BSP_LCD_DATA1;
  buscfg.data2_io_num = BSP_LCD_DATA2;
  buscfg.data3_io_num = BSP_LCD_DATA3;
  buscfg.max_transfer_sz = BSP_LCD_H_RES * BSP_LCD_V_RES * LCD_BIT_PER_PIXEL / 8;
  ESP_ERROR_CHECK(spi_bus_initialize((spi_host_device_t)BSP_LCD_SPI_NUM, &buscfg, SPI_DMA_CH_AUTO));

  esp_lcd_panel_io_spi_config_t io_config = {};
  io_config.cs_gpio_num = BSP_LCD_CS;
  io_config.dc_gpio_num = -1;
  io_config.spi_mode = 0;
  io_config.pclk_hz = 40 * 1000 * 1000;
  io_config.trans_queue_depth = 2;
  io_config.on_color_trans_done = notify_flush_ready;
  io_config.user_ctx = NULL;
  io_config.lcd_cmd_bits = 32;
  io_config.lcd_param_bits = 8;
  io_config.flags.quad_mode = true;
  ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)BSP_LCD_SPI_NUM, &io_config, &io_handle));

  sh8601_vendor_config_t vendor_config = {};
  vendor_config.init_cmds = lcd_init_cmds;
  vendor_config.init_cmds_size = sizeof(lcd_init_cmds) / sizeof(lcd_init_cmds[0]);
  vendor_config.flags.use_qspi_interface = 1;

  esp_lcd_panel_dev_config_t panel_config = {};
  panel_config.reset_gpio_num = BSP_LCD_RST;
  panel_config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
  panel_config.bits_per_pixel = LCD_BIT_PER_PIXEL;
  panel_config.vendor_config = &vendor_config;

  ESP_ERROR_CHECK(esp_lcd_new_panel_sh8601(io_handle, &panel_config, &panel_handle));
  ESP_ERROR_CHECK(DisplayPort_DispReset());
  ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));
  /*LVGL INIT*/
  lv_init();
  disp = lv_display_create(BSP_LCD_H_RES, BSP_LCD_H_RES); 
  lv_display_set_flush_cb(disp, my_disp_flush);                  
  uint8_t *buf1 = (uint8_t *)heap_caps_malloc(BUFF_SIZE, MALLOC_CAP_DMA);
  uint8_t *buf2 = (uint8_t *)heap_caps_malloc(BUFF_SIZE, MALLOC_CAP_DMA);
  assert(buf1);
  // dwa bufory: procesor rysuje kolejny pasek, gdy poprzedni leci do wyświetlacza (DMA) – zamiast czekać.
  // Po 12 linii (2 × 11,5 KB) – tylko 8 KB więcej niż dawny jeden 16-liniowy; reszta RAM zostaje na HTTPS.
  lv_display_set_buffers(disp, buf1, buf2, BUFF_SIZE, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_add_event_cb(disp, render_time_cb, LV_EVENT_REFR_START, NULL);
  lv_display_add_event_cb(disp, render_time_cb, LV_EVENT_REFR_READY, NULL);
  lv_display_set_user_data(disp, panel_handle);
  lv_display_add_event_cb(disp,my_disp_rounder,LV_EVENT_INVALIDATE_AREA,NULL);

  /*touch init*/
  indev_drv = lv_indev_create();
  lv_indev_set_type(indev_drv, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev_drv, my_touchpad_read);
  lv_timer_set_period(lv_indev_get_read_timer(indev_drv), 15);   // dotyk co 15 ms (domyślnie 33) – szybsza reakcja


  esp_timer_create_args_t lvgl_tick_timer_args = {};
  lvgl_tick_timer_args.callback = &increase_lvgl_tick;
  lvgl_tick_timer_args.name = "lvgl_tick";
  esp_timer_handle_t lvgl_tick_timer = NULL;

  ESP_ERROR_CHECK(esp_timer_create(&lvgl_tick_timer_args, &lvgl_tick_timer));
  ESP_ERROR_CHECK(esp_timer_start_periodic(lvgl_tick_timer, LVGL_TICK_PERIOD_MS * 1000));

  xTaskCreate(lvgl_port_task, "LVGL", LVGL_TASK_STACK_SIZE, NULL, LVGL_TASK_PRIORITY, NULL);
}

void Lcd_SetBacklight(uint8_t brightness) {
  if (brightness > 100) brightness = 100;
  uint8_t bl_val = (uint8_t)((brightness * 255) / 100);
  uint32_t CMD = 0x51;
  CMD &= 0xFF;
  CMD <<= 8;
  CMD |= 0x02 << 24;
  esp_lcd_panel_io_tx_param(io_handle, CMD, &bl_val, 1);
}

// obrót interfejsu o quarter*90° (wołać pod blokadą LVGL)
void bsp_set_rotation(int quarter) {
  quarter &= 3;
  if (quarter && !rot_buf) rot_buf = (uint8_t *)heap_caps_malloc(BUFF_SIZE, MALLOC_CAP_DMA);
  if (quarter && !rot_buf) return;
  if ((int)lv_display_get_rotation(disp) == quarter) return;
  lv_display_set_rotation(disp, (lv_display_rotation_t)quarter);
  lv_obj_invalidate(lv_screen_active());
}

// ekran w tryb uśpienia przed głębokim snem płytki
void bsp_display_sleep() {
  esp_lcd_panel_disp_on_off(panel_handle, false);
  esp_lcd_panel_io_tx_param(io_handle, (0x02 << 24) | (0x10 << 8), NULL, 0);   // Sleep In
}
