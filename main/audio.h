#pragma once

#include <stdint.h>
#include "esp_err.h"

esp_err_t audio_init(void);
esp_err_t audio_pa_enable(bool enable);
esp_err_t audio_set_volume(uint8_t percent);
esp_err_t audio_play_tone(uint32_t freq_hz, uint32_t duration_ms);
esp_err_t audio_read_level(uint8_t *level_percent);
