#include "touch.h"
#include "app_board.h"
#include "board_i2c.h"

#include "esp_log.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_touch_gt911.h"

static const char *TAG = "touch";
static esp_lcd_touch_handle_t s_tp;

static uint8_t gt911_find_addr(void)
{
    gpio_config_t rst = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << BOARD_TOUCH_RST,
    };
    gpio_config(&rst);
    gpio_set_level(BOARD_TOUCH_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(100));

    i2c_master_bus_handle_t bus = board_i2c_bus();
    if (i2c_master_probe(bus, BOARD_TOUCH_ADDR_A, 100) == ESP_OK) {
        return BOARD_TOUCH_ADDR_A;
    }
    if (i2c_master_probe(bus, BOARD_TOUCH_ADDR_B, 100) == ESP_OK) {
        return BOARD_TOUCH_ADDR_B;
    }
    return 0;
}

esp_err_t touch_init(void)
{
    uint8_t addr = gt911_find_addr();
    if (addr == 0) {
        ESP_LOGE(TAG, "gt911 not found on i2c bus");
        return ESP_ERR_NOT_FOUND;
    }

    esp_lcd_panel_io_i2c_config_t io_cfg = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    io_cfg.dev_addr = addr;
    io_cfg.scl_speed_hz = BOARD_I2C_FREQ_HZ;

    esp_lcd_panel_io_handle_t io = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(board_i2c_bus(), &io_cfg, &io), TAG, "io");

    esp_lcd_touch_config_t tp_cfg = {
        .x_max = BOARD_LCD_H_RES,
        .y_max = BOARD_LCD_V_RES,
        .rst_gpio_num = GPIO_NUM_NC,
        .int_gpio_num = GPIO_NUM_NC,
        .levels = {
            .reset = 0,
            .interrupt = 0,
        },
        .flags = {
            .swap_xy = 0,
            .mirror_x = 0,
            .mirror_y = 0,
        },
    };
    ESP_RETURN_ON_ERROR(esp_lcd_touch_new_i2c_gt911(io, &tp_cfg, &s_tp), TAG, "gt911");

    ESP_LOGI(TAG, "gt911 ready at 0x%02x", addr);
    return ESP_OK;
}

esp_err_t touch_read(touch_state_t *state)
{
    if (!s_tp) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_lcd_touch_point_data_t points[CONFIG_ESP_LCD_TOUCH_MAX_POINTS] = {0};
    uint8_t count = 0;

    ESP_RETURN_ON_ERROR(esp_lcd_touch_read_data(s_tp), TAG, "read");
    esp_lcd_touch_get_data(s_tp, points, &count, CONFIG_ESP_LCD_TOUCH_MAX_POINTS);

    state->points = count;
    if (count > 0) {
        state->x = points[0].x;
        state->y = points[0].y;
    }
    return ESP_OK;
}
