#include <string.h>
#include "display.h"
#include "app_board.h"

#include "esp_log.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "esp_cache.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_st7703.h"
#include "driver/gpio.h"
#include "driver/ppa.h"

static const char *TAG = "display";

#define LCD_BPP         2
#define PPA_BURST       PPA_DATA_BURST_LENGTH_128

static esp_ldo_channel_handle_t s_ldo;
static esp_lcd_dsi_bus_handle_t s_dsi_bus;
static esp_lcd_panel_io_handle_t s_dbi_io;
static esp_lcd_panel_handle_t s_panel;
static ppa_client_handle_t s_ppa;
static uint16_t *s_fb;
static uint32_t s_fb_bytes;
static uint16_t *s_src;

static esp_err_t backlight_init(void)
{
    gpio_config_t cfg = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = (1ULL << BOARD_LCD_BL_EN) | (1ULL << BOARD_LCD_BL_PWM),
    };
    ESP_RETURN_ON_ERROR(gpio_config(&cfg), TAG, "backlight gpio");
    ESP_RETURN_ON_ERROR(gpio_set_level(BOARD_LCD_BL_PWM, !BOARD_LCD_BL_PWM_ON_LEVEL), TAG, "bl pwm off");
    return gpio_set_level(BOARD_LCD_BL_EN, 1);
}

esp_err_t display_backlight_set(uint8_t percent)
{
    return gpio_set_level(BOARD_LCD_BL_PWM, percent ? BOARD_LCD_BL_PWM_ON_LEVEL : !BOARD_LCD_BL_PWM_ON_LEVEL);
}

esp_err_t display_init(void)
{
    ESP_RETURN_ON_ERROR(backlight_init(), TAG, "backlight");

    esp_ldo_channel_config_t ldo_cfg = {
        .chan_id = BOARD_MIPI_LDO_CHAN,
        .voltage_mv = BOARD_MIPI_LDO_MV,
    };
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&ldo_cfg, &s_ldo), TAG, "mipi phy ldo");

    esp_lcd_dsi_bus_config_t bus_cfg = ST7703_PANEL_BUS_DSI_2CH_CONFIG();
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bus_cfg, &s_dsi_bus), TAG, "dsi bus");

    esp_lcd_dbi_io_config_t dbi_cfg = ST7703_PANEL_IO_DBI_CONFIG();
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(s_dsi_bus, &dbi_cfg, &s_dbi_io), TAG, "dbi io");

    esp_lcd_dpi_panel_config_t dpi_cfg = ST7703_720_720_PANEL_60HZ_DPI_CONFIG(LCD_COLOR_PIXEL_FORMAT_RGB565);
    st7703_vendor_config_t vendor_cfg = {
        .mipi_config = {
            .dsi_bus = s_dsi_bus,
            .dpi_config = &dpi_cfg,
        },
        .flags = {
            .use_mipi_interface = 1,
        },
    };
    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = BOARD_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = &vendor_cfg,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7703(s_dbi_io, &panel_cfg, &s_panel), TAG, "st7703");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(s_panel), TAG, "panel reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel), TAG, "panel init");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(s_panel, true), TAG, "panel on");

    s_fb_bytes = (uint32_t)BOARD_LCD_H_RES * BOARD_LCD_V_RES * LCD_BPP;
    void *fb = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_get_frame_buffer(s_panel, 1, &fb), TAG, "dpi fb");
    ESP_RETURN_ON_FALSE(fb && !((uintptr_t)fb % 128), ESP_ERR_INVALID_STATE, TAG, "dpi fb alignment");
    s_fb = (uint16_t *)fb;

    ESP_LOGI(TAG, "st7703 %dx%d up, rgb565 fb %p (%u bytes)",
             BOARD_LCD_H_RES, BOARD_LCD_V_RES, (void *)s_fb, (unsigned)s_fb_bytes);
    return ESP_OK;
}

esp_err_t display_ppa_init(void)
{
    ppa_client_config_t cfg = {
        .oper_type = PPA_OPERATION_SRM,
        .max_pending_trans_num = 1,
        .data_burst_length = PPA_BURST,
    };
    ESP_RETURN_ON_ERROR(ppa_register_client(&cfg, &s_ppa), TAG, "ppa client");

    s_src = heap_caps_aligned_alloc(128, s_fb_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_RETURN_ON_FALSE(s_src, ESP_ERR_NO_MEM, TAG, "no memory for %u byte frame", (unsigned)s_fb_bytes);
    ESP_LOGI(TAG, "ppa srm client ready, %u KB per frame", (unsigned)(s_fb_bytes / 1024));
    return ESP_OK;
}

esp_lcd_panel_handle_t display_panel(void)
{
    return s_panel;
}

uint16_t *display_framebuffer(void)
{
    return s_fb;
}

uint32_t display_framebuffer_bytes(void)
{
    return s_fb_bytes;
}

ppa_client_handle_t display_ppa_client(void)
{
    return s_ppa;
}

esp_err_t display_fb_release_to_device(void)
{
    if (!s_fb) {
        return ESP_ERR_INVALID_STATE;
    }
    return esp_cache_msync(s_fb, s_fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
}

esp_err_t display_fb_take_from_device(void)
{
    if (!s_fb) {
        return ESP_ERR_INVALID_STATE;
    }
    return esp_cache_msync(s_fb, s_fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
}

esp_err_t display_fb_fill(uint16_t rgb565)
{
    if (!s_fb) {
        return ESP_ERR_INVALID_STATE;
    }
    for (uint32_t i = 0; i < s_fb_bytes / 2; i++) {
        s_fb[i] = rgb565;
    }
    return display_fb_release_to_device();
}

static void colorbar_fill(uint16_t *buf, int w, int h)
{
    static const uint16_t bars[8] = {
        0xFFFF, 0x07FF, 0xFFE0, 0x07E0, 0xF81F, 0x001F, 0xF800, 0x0000,
    };
    int bar_w = w / 8;
    for (int y = 0; y < h; y++) {
        uint16_t *row = buf + (size_t)y * w;
        for (int x = 0; x < w; x++) {
            int idx = x / bar_w;
            row[x] = bars[idx > 7 ? 7 : idx];
        }
    }
}

esp_err_t display_draw_colorbar(void)
{
    if (!s_ppa || !s_src || !s_fb) {
        return ESP_ERR_INVALID_STATE;
    }

    colorbar_fill(s_src, BOARD_LCD_H_RES, BOARD_LCD_V_RES);

    ESP_RETURN_ON_ERROR(display_fb_release_to_device(), TAG, "fb c2m");
    ppa_srm_oper_config_t op = {
        .in = {
            .buffer = s_src,
            .pic_w = BOARD_LCD_H_RES,
            .pic_h = BOARD_LCD_V_RES,
            .block_w = BOARD_LCD_H_RES,
            .block_h = BOARD_LCD_V_RES,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB565,
        },
        .out = {
            .buffer = s_fb,
            .buffer_size = s_fb_bytes,
            .pic_w = BOARD_LCD_H_RES,
            .pic_h = BOARD_LCD_V_RES,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB565,
        },
        .rotation_angle = PPA_SRM_ROTATION_ANGLE_0,
        .scale_x = 1.0f,
        .scale_y = 1.0f,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    return ppa_do_scale_rotate_mirror(s_ppa, &op);
}
