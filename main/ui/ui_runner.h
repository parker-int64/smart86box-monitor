#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Allocate the scanout strips early, while internal SRAM is still in big
 * contiguous blocks. Safe to call before the UI task exists; ui_start() reuses
 * the same backend instance. */
esp_err_t ui_prepare_display(void);

/* Starts the UI task: scene manager + touch mapping + PPA present loop. */
esp_err_t ui_start(void);

/* Jump to the next / previous ported demo. */
void ui_next_scene(void);
void ui_previous_scene(void);

#ifdef __cplusplus
}
#endif
