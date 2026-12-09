/*
 * Board wiring for Waveshare ESP32-P4-WIFI6-Touch-LCD-4B, taken from the
 * board schematic (ESP32-P4NRW32 + ESP32-C6-MINI-1U + ST7703 + GT911 +
 * ES8311 + ES7210).
 */
#pragma once

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_types.h"
#include "hal/i2c_types.h"

/* Shared I2C bus: GT911, ES8311, ES7210 */
#define BOARD_I2C_PORT          I2C_NUM_1
#define BOARD_I2C_SDA           GPIO_NUM_7
#define BOARD_I2C_SCL           GPIO_NUM_8
#define BOARD_I2C_FREQ_HZ       400000

/* 4" 720x720 MIPI-DSI panel, ST7703 */
#define BOARD_LCD_H_RES         720
#define BOARD_LCD_V_RES         720
#define BOARD_LCD_RST           GPIO_NUM_27
#define BOARD_LCD_BL_EN         GPIO_NUM_33
#define BOARD_LCD_BL_PWM        GPIO_NUM_26
#define BOARD_LCD_BL_PWM_HZ     5000
#define BOARD_LCD_BL_PWM_ON_LEVEL 0
#define BOARD_MIPI_LDO_CHAN     3
#define BOARD_MIPI_LDO_MV       2500

/* GT911 capacitive touch */
#define BOARD_TOUCH_RST         GPIO_NUM_23
#define BOARD_TOUCH_INT         GPIO_NUM_NC
#define BOARD_TOUCH_ADDR_A      0x5D
#define BOARD_TOUCH_ADDR_B      0x14

/* Audio: ES8311 DAC + NS4150B amp, ES7210 4-ch ADC on one I2S controller */
#define BOARD_I2S_PORT          I2S_NUM_0
#define BOARD_I2S_MCLK          GPIO_NUM_13
#define BOARD_I2S_BCLK          GPIO_NUM_12
#define BOARD_I2S_WS            GPIO_NUM_10
#define BOARD_I2S_DOUT          GPIO_NUM_9
#define BOARD_I2S_DIN           GPIO_NUM_11
#define BOARD_PA_CTRL           GPIO_NUM_53

#define BOARD_AUDIO_SAMPLE_RATE 16000
#define BOARD_AUDIO_CHANNELS    2

#define BOARD_ES8311_ADDR       0x18
#define BOARD_ES7210_ADDR       0x40

/* ESP32-C6 co-processor control lines (SDIO pins come from esp_hosted Kconfig:
 * CLK=18 CMD=19 D0=14 D1=15 D2=16 D3=17 RESET=54) */
#define BOARD_C6_BOOT_IO2       GPIO_NUM_6
