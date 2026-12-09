#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

esp_err_t board_i2c_init(void);
i2c_master_bus_handle_t board_i2c_bus(void);
esp_err_t board_i2c_add_device(uint8_t addr, uint32_t scl_hz, i2c_master_dev_handle_t *dev);
