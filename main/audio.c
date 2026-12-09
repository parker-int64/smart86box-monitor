#include <math.h>
#include <string.h>
#include "audio.h"
#include "app_board.h"
#include "board_i2c.h"

#include "esp_log.h"
#include "esp_check.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"

static const char *TAG = "audio";

#define AUDIO_MCLK_MULTIPLE 256
#define AUDIO_BITS          16
#define AUDIO_CHANNELS      2

static i2s_chan_handle_t s_tx;
static i2s_chan_handle_t s_rx;
static const audio_codec_data_if_t *s_data_if;
static esp_codec_dev_handle_t s_out;
static esp_codec_dev_handle_t s_in;

static esp_err_t i2s_init(void)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(BOARD_I2S_PORT, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = 6;
    chan_cfg.dma_frame_num = 240;
    chan_cfg.auto_clear_after_cb = true;

    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &s_tx, &s_rx), TAG, "new channel");

    i2s_std_config_t tx_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(BOARD_AUDIO_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BOARD_I2S_MCLK,
            .bclk = BOARD_I2S_BCLK,
            .ws = BOARD_I2S_WS,
            .dout = BOARD_I2S_DOUT,
            .din = I2S_GPIO_UNUSED,
        },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &tx_cfg), TAG, "tx std");

    i2s_std_config_t rx_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(BOARD_AUDIO_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BOARD_I2S_MCLK,
            .bclk = BOARD_I2S_BCLK,
            .ws = BOARD_I2S_WS,
            .dout = I2S_GPIO_UNUSED,
            .din = BOARD_I2S_DIN,
        },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_rx, &rx_cfg), TAG, "rx std");

    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_tx), TAG, "tx enable");
    return i2s_channel_enable(s_rx);
}

static esp_err_t codec_init(void)
{
    s_data_if = audio_codec_new_i2s_data(&(audio_codec_i2s_cfg_t){
        .port = BOARD_I2S_PORT,
        .tx_handle = s_tx,
        .rx_handle = s_rx,
    });
    if (!s_data_if) {
        return ESP_FAIL;
    }

    audio_codec_i2c_cfg_t i2c_cfg = {
        .bus_handle = board_i2c_bus(),
        .clock_speed_hz = BOARD_I2C_FREQ_HZ,
    };

    i2c_cfg.addr = ES8311_CODEC_DEFAULT_ADDR;
    const audio_codec_ctrl_if_t *dac_ctrl = audio_codec_new_i2c_ctrl(&i2c_cfg);
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    if (!dac_ctrl || !gpio_if) {
        return ESP_FAIL;
    }

    const audio_codec_if_t *es8311 = es8311_codec_new(&(es8311_codec_cfg_t){
        .ctrl_if = dac_ctrl,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin = BOARD_PA_CTRL,
        .pa_reverted = false,
        .master_mode = false,
        .use_mclk = true,
        .hw_gain = {
            .pa_voltage = 5.0,
            .codec_dac_voltage = 3.3,
        },
        .mclk_div = AUDIO_MCLK_MULTIPLE,
    });
    if (!es8311) {
        return ESP_FAIL;
    }

    s_out = esp_codec_dev_new(&(esp_codec_dev_cfg_t){
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = es8311,
        .data_if = s_data_if,
    });
    if (!s_out) {
        return ESP_FAIL;
    }

    i2c_cfg.addr = ES7210_CODEC_DEFAULT_ADDR;
    const audio_codec_ctrl_if_t *adc_ctrl = audio_codec_new_i2c_ctrl(&i2c_cfg);
    if (!adc_ctrl) {
        return ESP_FAIL;
    }

    const audio_codec_if_t *es7210 = es7210_codec_new(&(es7210_codec_cfg_t){
        .ctrl_if = adc_ctrl,
        .master_mode = false,
        .mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2,
        .mclk_div = AUDIO_MCLK_MULTIPLE,
    });
    if (!es7210) {
        return ESP_FAIL;
    }

    s_in = esp_codec_dev_new(&(esp_codec_dev_cfg_t){
        .dev_type = ESP_CODEC_DEV_TYPE_IN,
        .codec_if = es7210,
        .data_if = s_data_if,
    });
    return s_in ? ESP_OK : ESP_FAIL;
}

static esp_err_t es8311_warmup(void)
{
    i2c_master_dev_handle_t dev;
    ESP_RETURN_ON_ERROR(board_i2c_add_device(BOARD_ES8311_ADDR, BOARD_I2C_FREQ_HZ, &dev), TAG, "es8311 dev");

    uint8_t wake[2] = {0x44, 0x08};
    esp_err_t err = i2c_master_transmit(dev, wake, sizeof(wake), 50);
    i2c_master_bus_rm_device(dev);
    return err;
}

esp_err_t audio_init(void)
{
    ESP_RETURN_ON_ERROR(i2s_init(), TAG, "i2s");
    es8311_warmup();
    ESP_RETURN_ON_ERROR(codec_init(), TAG, "codec");

    esp_codec_dev_sample_info_t fs = {
        .bits_per_sample = AUDIO_BITS,
        .channel = AUDIO_CHANNELS,
        .sample_rate = BOARD_AUDIO_SAMPLE_RATE,
        .mclk_multiple = AUDIO_MCLK_MULTIPLE,
    };
    ESP_RETURN_ON_ERROR(esp_codec_dev_open(s_out, &fs) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL, TAG, "dac open");
    ESP_RETURN_ON_ERROR(esp_codec_dev_open(s_in, &fs) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL, TAG, "adc open");

    ESP_RETURN_ON_ERROR(audio_set_volume(60), TAG, "volume");

    ESP_LOGI(TAG, "es8311 + es7210 ready at %d Hz", BOARD_AUDIO_SAMPLE_RATE);
    return ESP_OK;
}

esp_err_t audio_pa_enable(bool enable)
{
    gpio_config_t cfg = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << BOARD_PA_CTRL,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&cfg), TAG, "pa gpio");
    return gpio_set_level(BOARD_PA_CTRL, enable ? 1 : 0);
}

esp_err_t audio_set_volume(uint8_t percent)
{
    if (!s_out) {
        return ESP_ERR_INVALID_STATE;
    }
    if (percent > 100) {
        percent = 100;
    }
    return esp_codec_dev_set_out_vol(s_out, percent) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
}

esp_err_t audio_play_tone(uint32_t freq_hz, uint32_t duration_ms)
{
    const int frames = 256;
    int16_t buf[frames * AUDIO_CHANNELS];

    const float step = 2.0f * (float)M_PI * (float)freq_hz / (float)BOARD_AUDIO_SAMPLE_RATE;
    const int total = (int)((int64_t)BOARD_AUDIO_SAMPLE_RATE * duration_ms / 1000);
    float phase = 0.0f;
    int written = 0;

    while (written < total) {
        int chunk = total - written;
        if (chunk > frames) {
            chunk = frames;
        }
        for (int i = 0; i < chunk; i++) {
            int16_t sample = (int16_t)(sinf(phase) * 8000.0f);
            buf[AUDIO_CHANNELS * i] = sample;
            buf[AUDIO_CHANNELS * i + 1] = sample;
            phase += step;
            if (phase > 2.0f * (float)M_PI) {
                phase -= 2.0f * (float)M_PI;
            }
        }
        int ret = esp_codec_dev_write(s_out, buf, chunk * AUDIO_CHANNELS * sizeof(int16_t));
        if (ret != ESP_CODEC_DEV_OK) {
            return ESP_FAIL;
        }
        written += chunk;
    }
    return ESP_OK;
}

esp_err_t audio_read_level(uint8_t *level_percent)
{
    int16_t buf[512 * AUDIO_CHANNELS];

    int ret = esp_codec_dev_read(s_in, buf, sizeof(buf));
    if (ret != ESP_CODEC_DEV_OK) {
        return ESP_FAIL;
    }

    int peak = 0;
    for (size_t i = 0; i < sizeof(buf) / sizeof(int16_t); i++) {
        int v = buf[i] < 0 ? -buf[i] : buf[i];
        if (v > peak) {
            peak = v;
        }
    }
    *level_percent = (uint8_t)(peak * 100 / 32768);
    return ESP_OK;
}
