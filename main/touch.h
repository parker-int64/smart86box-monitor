#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t x;
    uint16_t y;
    uint8_t points;
} touch_state_t;

esp_err_t touch_init(void);
esp_err_t touch_read(touch_state_t *state);


#ifdef __cplusplus
}
#endif
