#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "esp_lcd_panel_ops.h"
#include "driver/ppa.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 4" 720x720 MIPI-DSI panel (ST7703) driven directly through esp_lcd.
 * The DPI frame buffer holds RGB565 (LCD_COLOR_FMT_RGB565); every consumer that
 * writes pixels goes through PPA, so the frame buffer stays device owned. */

esp_err_t display_init(void);
esp_err_t display_ppa_init(void);
esp_err_t display_draw_colorbar(void);
esp_err_t display_backlight_set(uint8_t percent);

esp_lcd_panel_handle_t display_panel(void);
/* DPI frame buffer, 720x720 RGB565, allocated by the esp_lcd DPI driver in PSRAM. */
uint16_t *display_framebuffer(void);
uint32_t display_framebuffer_bytes(void);
/* Shared PPA SRM client: the colour-bar self test and the UI present path both
 * submit through it, single threaded. */
ppa_client_handle_t display_ppa_client(void);
/* Drop the CPU view of the frame buffer (write back + invalidate) before a PPA
 * transfer writes into it. Returns the number of syncs performed. */
esp_err_t display_fb_release_to_device(void);
/* Take the CPU view back (invalidate) after the device wrote the frame buffer. */
esp_err_t display_fb_take_from_device(void);
/* Fill the whole frame buffer with one RGB565 colour (CPU path, scene clear). */
esp_err_t display_fb_fill(uint16_t rgb565);


#ifdef __cplusplus
}
#endif
