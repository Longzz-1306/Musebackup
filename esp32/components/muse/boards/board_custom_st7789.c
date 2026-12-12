/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/*
 * Custom ESP32-S3 DevKitC-1 (16 MB DIO flash, 8 MB octal PSRAM, native USB
 * Serial/JTAG) with:
 * - ST7789 240x240 IPS SPI LCD (no touch) on SPI2_HOST + LEDC PWM backlight
 * - INMP441 I2S MEMS microphone (L/R -> GND, left slot) on I2S_NUM_0 RX
 * - MAX98357A I2S mono amp on I2S_NUM_0 TX (shared BCLK/WS with mic)
 * - Built-in BOOT button on GPIO 0 for push-to-talk
 *
 * Pinout matches THIET_BI_DANG_DUNG.md.
 */
#include <math.h>

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "driver/usb_serial_jtag.h"
#include "esp_check.h"
#include "esp_codec_dev.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "esp_lv_adapter.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "muse_audio.h"
#include "muse_board.h"
#include "muse_mem.h"

static const char *TAG = "board";

/* Display: ST7789 240x240 over SPI2 + PWM backlight (5 kHz) */
#define LCD_W 240
#define LCD_H 240
#define LCD_HOST SPI2_HOST
#define LCD_SCLK GPIO_NUM_12
#define LCD_MOSI GPIO_NUM_11
#define LCD_RST GPIO_NUM_8
#define LCD_DC GPIO_NUM_9
#define LCD_CS GPIO_NUM_10
#define LCD_BL GPIO_NUM_4
#define DRAW_BUF_LINES 20

/* Audio: INMP441 (RX) + MAX98357A (TX) sharing I2S_NUM_0 clocks */
#define I2S_BCLK GPIO_NUM_42
#define I2S_WS GPIO_NUM_2
#define I2S_DOUT GPIO_NUM_41
#define I2S_DIN GPIO_NUM_1
#define AMP_GAIN                                                               \
  GPIO_NUM_40 /* MAX98357A GAIN: floating (high-Z) = +9 dB (clean headroom on  \
                 5V) */
#define AMP_SD                                                                 \
  GPIO_NUM_39 /* MAX98357A SD_MODE: HIGH = active, LOW = shutdown */

/* Button: onboard BOOT button (active low) */
#define TALK_GPIO GPIO_NUM_0

/* INMP441 room noise hits -14 dBFS at 30 dB software gain, keeping realtime
 * call VAD stuck in speech_started; a 15 dB offset lands default 30 dB at
 * 15 dB effective gain (clean ~-28 dBFS floor for crisp server VAD
 * endpointing). */
#define MIC_GAIN_OFFSET_DB 15

static esp_lcd_panel_handle_t s_panel;
static muse_gpio_button_t s_talk;
static i2s_chan_handle_t s_tx, s_rx;
static int s_mic_gain_q8 = 256;
static int32_t s_mic_dc[2]; /* each slot's zero level, x256 */
static float s_spk_hp_x1, s_spk_hp_y1;
static float s_spk_lp_y1;
static float s_spk_env;

static esp_err_t init(void) {
  /* Quiesce LCD backlight and MAX98357A before Wi-Fi phy_init calibration
   * to prevent USB/hub brownouts at boot. */
  const gpio_config_t boot_pwr = {
      .pin_bit_mask = (1ULL << LCD_BL) | (1ULL << AMP_SD),
      .mode = GPIO_MODE_OUTPUT,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  gpio_config(&boot_pwr);
  gpio_set_level(LCD_BL, 0);
  gpio_set_level(AMP_SD, 0);

  ESP_RETURN_ON_ERROR(muse_gpio_button_init(&s_talk, TALK_GPIO), TAG,
                      "boot button");
  /* Held at reset to get here from the bootloader; don't count that as a press.
   */
  s_talk.pressed = gpio_get_level(TALK_GPIO) == 0;
  return ESP_OK;
}

static lv_display_t *display_start(lv_indev_t **touch) {
  *touch = NULL;
  const ledc_timer_config_t bl_timer = {
      .speed_mode = LEDC_LOW_SPEED_MODE,
      .duty_resolution = LEDC_TIMER_10_BIT,
      .timer_num = LEDC_TIMER_0,
      .freq_hz = 5000,
      .clk_cfg = LEDC_AUTO_CLK,
  };
  const ledc_channel_config_t bl_ch = {
      .gpio_num = LCD_BL,
      .speed_mode = LEDC_LOW_SPEED_MODE,
      .channel = LEDC_CHANNEL_0,
      .timer_sel = LEDC_TIMER_0,
      .duty = 0,
  };
  if (ledc_timer_config(&bl_timer) != ESP_OK ||
      ledc_channel_config(&bl_ch) != ESP_OK) {
    ESP_LOGE(TAG, "backlight pwm");
    return NULL;
  }

  const spi_bus_config_t bus = {
      .sclk_io_num = LCD_SCLK,
      .mosi_io_num = LCD_MOSI,
      .miso_io_num = GPIO_NUM_NC,
      .quadwp_io_num = GPIO_NUM_NC,
      .quadhd_io_num = GPIO_NUM_NC,
      .max_transfer_sz = LCD_W * DRAW_BUF_LINES * 2,
  };
  if (spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
    ESP_LOGE(TAG, "spi bus");
    return NULL;
  }

  esp_lcd_panel_io_handle_t io;
  const esp_lcd_panel_io_spi_config_t io_cfg = {
      .cs_gpio_num = LCD_CS,
      .dc_gpio_num = LCD_DC,
      .spi_mode = 0,
      .pclk_hz = 20 * 1000 * 1000,
      .trans_queue_depth = 10,
      .lcd_cmd_bits = 8,
      .lcd_param_bits = 8,
  };
  if (esp_lcd_new_panel_io_spi(LCD_HOST, &io_cfg, &io) != ESP_OK) {
    ESP_LOGE(TAG, "panel io");
    return NULL;
  }

  const esp_lcd_panel_dev_config_t panel_cfg = {
      .reset_gpio_num = LCD_RST,
      .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
      .bits_per_pixel = 16,
  };
  if (esp_lcd_new_panel_st7789(io, &panel_cfg, &s_panel) != ESP_OK) {
    ESP_LOGE(TAG, "st7789 panel");
    return NULL;
  }
  esp_lcd_panel_reset(s_panel);
  esp_lcd_panel_init(s_panel);
  esp_lcd_panel_invert_color(s_panel, true);
  esp_lcd_panel_disp_on_off(s_panel, true);

  esp_lv_adapter_config_t adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
  adapter_cfg.task_core_id = MUSE_UI_CORE;
  adapter_cfg.task_priority = MUSE_UI_PRIORITY;
  if (esp_lv_adapter_init(&adapter_cfg) != ESP_OK) {
    return NULL;
  }
  const esp_lv_adapter_display_config_t disp_cfg = {
      .panel = s_panel,
      .panel_io = io,
      .profile =
          {
              .interface = ESP_LV_ADAPTER_PANEL_IF_OTHER,
              .rotation = ESP_LV_ADAPTER_ROTATE_0,
              .hor_res = LCD_W,
              .ver_res = LCD_H,
              .buffer_height = DRAW_BUF_LINES,
              .use_psram = false,
              .require_double_buffer = true,
          },
      .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
  };
  lv_display_t *disp = esp_lv_adapter_register_display(&disp_cfg);
  if (!disp || esp_lv_adapter_start() != ESP_OK) {
    return NULL;
  }
  return disp;
}

static bool display_lock(int timeout_ms) {
  return esp_lv_adapter_lock(timeout_ms) == ESP_OK;
}

static void set_brightness(int pct) {
  pct = pct < 0 ? 0 : (pct > 100 ? 100 : pct);
  ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, pct * 1023 / 100);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static void panel_sleep(bool sleep) {
  esp_lcd_panel_disp_sleep(s_panel, sleep);
}

static void display_pause(bool pause) {
  if (pause) {
    esp_lv_adapter_pause(-1);
  } else {
    esp_lv_adapter_resume();
  }
}

/* No I2C codec: MAX98357A takes I2S directly (esp_codec_dev applies software
 * volume) and INMP441 shares the duplex bus on I2S_NUM_0 with software gain
 * and DC-offset removal applied here. */
static int data_enable(const audio_codec_data_if_t *h,
                       esp_codec_dev_type_t type, bool on) {
  (void)h;
  (void)type;
  (void)on;
  return ESP_CODEC_DEV_OK;
}

static int spk_write(const audio_codec_data_if_t *h, uint8_t *data, int size) {
  (void)h;
  if (size < 0 || (size & 3)) {
    return ESP_CODEC_DEV_WRITE_FAIL;
  }
  const int16_t *in = (const int16_t *)data;
  int samples = size / 2;
  int32_t buf[256];
  while (samples > 0) {
    int n = samples > 256 ? 256 : samples;
    for (int i = 0; i < n; i += 2) {
      /* 200 Hz 1st-order HPF (tuned for vol=65): keeps vocal warmth while
       * stripping sub-bass excursion (< 150 Hz) that rattles the 3W speaker. */
      float x = 0.5f * ((float)in[i] + (float)in[i + 1]);
      float hp = 0.927f * (s_spk_hp_y1 + x - s_spk_hp_x1);
      if (hp > -0.01f && hp < 0.01f) {
        hp = 0.0f;
      }
      s_spk_hp_x1 = x;
      s_spk_hp_y1 = hp;

      /* Gentle ~6 kHz 1-pole LPF (-2.8 dB @ 6 kHz, -1.2 dB @ 3 kHz) smooths
       * Class-D / sibilant harshness without dulling speech clarity. */
      float lp = s_spk_lp_y1 + 0.82f * (hp - s_spk_lp_y1);
      if (lp > -0.01f && lp < 0.01f) {
        lp = 0.0f;
      }
      s_spk_lp_y1 = lp;

      /* Voice DRC + peak limiter tuned for vol=65 (-17.5 dB sw_vol -> 0 dBFS
       * enters at 4370): +5.1 dB makeup (1.8x) keeps speech clear with lower
       * noise-floor lift; -14.0 dBFS ceiling (6500) softly tames loud peaks
       * (0 dBFS -> 7866 -> 6500) while leaving normal speech linear. */
      float boosted = lp * 1.8f;
      float mag = boosted < 0.0f ? -boosted : boosted;
      if (mag > s_spk_env) {
        s_spk_env = mag;
      } else {
        s_spk_env *= 0.9992f;
        if (s_spk_env < 1.0f) {
          s_spk_env = 0.0f;
        }
      }
      const float ceil_val = 6500.0f;
      float y =
          s_spk_env > ceil_val ? boosted * (ceil_val / s_spk_env) : boosted;
      if (y > ceil_val) {
        y = ceil_val;
      } else if (y < -ceil_val) {
        y = -ceil_val;
      }
      int32_t s32 = (int32_t)((uint32_t)(uint16_t)(int16_t)y << 16);
      buf[i] = buf[i + 1] = s32;
    }
    size_t wrote = 0;
    size_t bytes = (size_t)n * sizeof(int32_t);
    if (i2s_channel_write(s_tx, buf, bytes, &wrote, pdMS_TO_TICKS(1000)) !=
            ESP_OK ||
        wrote != bytes) {
      return ESP_CODEC_DEV_WRITE_FAIL;
    }
    in += n;
    samples -= n;
  }
  return ESP_CODEC_DEV_OK;
}

static int mic_read(const audio_codec_data_if_t *h, uint8_t *data, int size) {
  (void)h;
  if (size < 0 || (size & 3)) {
    return ESP_CODEC_DEV_READ_FAIL;
  }
  int16_t *out = (int16_t *)data;
  int samples = size / 2;
  int32_t buf[256];
  while (samples > 0) {
    int n = samples > 256 ? 256 : samples;
    size_t got = 0;
    size_t bytes = (size_t)n * sizeof(int32_t);
    if (i2s_channel_read(s_rx, buf, bytes, &got, pdMS_TO_TICKS(1000)) !=
            ESP_OK ||
        got != bytes) {
      return ESP_CODEC_DEV_READ_FAIL;
    }
    for (int i = 0; i < n; i++) {
      int32_t raw = buf[i] >> 16;
      int32_t *dc = &s_mic_dc[i & 1];
      *dc += (raw * 256 - *dc) >> 8;
      int v = (raw - (*dc >> 8)) * s_mic_gain_q8 >> 8;
      out[i] = v > INT16_MAX ? INT16_MAX : v < INT16_MIN ? INT16_MIN : v;
    }
    out += n;
    samples -= n;
  }
  return ESP_CODEC_DEV_OK;
}

static void set_mic_gain(esp_codec_dev_handle_t mic, int db) {
  (void)mic;
  db = db < 0 ? 0 : (db > 60 ? 60 : db);
  s_mic_gain_q8 =
      (int)(256.0f * powf(10.0f, (db - MIC_GAIN_OFFSET_DB) / 20.0f));
}

static void audio_power(bool on) {
  if (!on) {
    s_spk_hp_x1 = 0.0f;
    s_spk_hp_y1 = 0.0f;
    s_spk_lp_y1 = 0.0f;
    s_spk_env = 0.0f;
  }
  gpio_set_level(AMP_SD, on ? 1 : 0);
}

static esp_err_t audio_init(esp_codec_dev_handle_t *spk,
                            esp_codec_dev_handle_t *mic) {
  i2s_chan_config_t chan_cfg =
      I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan_cfg.dma_desc_num = 6;
  chan_cfg.dma_frame_num = 160; /* 10 ms/desc -> 60 ms TX/RX ring */
  chan_cfg.auto_clear = true;
  ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &s_tx, &s_rx), TAG,
                      "i2s channel");

  i2s_std_config_t std_cfg = {
      .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(MUSE_AUDIO_RATE),
      .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                      I2S_SLOT_MODE_STEREO),
      .gpio_cfg =
          {
              .mclk = I2S_GPIO_UNUSED,
              .bclk = I2S_BCLK,
              .ws = I2S_WS,
              .dout = I2S_DOUT,
              .din = I2S_DIN,
          },
  };
  std_cfg.clk_cfg.mclk_multiple =
      I2S_MCLK_MULTIPLE_512; /* MCLK/BCLK = 8 (safely >= 4 for full-duplex RX
                                slave) */

  ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &std_cfg), TAG, "i2s tx");
  ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_rx, &std_cfg), TAG, "i2s rx");
  ESP_RETURN_ON_ERROR(i2s_channel_enable(s_tx), TAG, "i2s tx on");
  ESP_RETURN_ON_ERROR(i2s_channel_enable(s_rx), TAG, "i2s rx on");

  const gpio_config_t sd_cfg = {
      .pin_bit_mask = 1ULL << AMP_SD,
      .mode = GPIO_MODE_OUTPUT,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  const gpio_config_t gain_cfg = {
      .pin_bit_mask = 1ULL << AMP_GAIN,
      .mode = GPIO_MODE_INPUT,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  ESP_RETURN_ON_ERROR(gpio_config(&sd_cfg), TAG, "amp sd gpio");
  ESP_RETURN_ON_ERROR(gpio_config(&gain_cfg), TAG, "amp gain gpio");
  audio_power(true); /* HIGH = 3.3V, forces MAX98357A active */
  ESP_LOGI(TAG, "amp: MAX98357A SD=GPIO%d (ON), GAIN=GPIO%d (FLOAT, 9 dB)",
           AMP_SD, AMP_GAIN);

  static const audio_codec_data_if_t spk_if = {.enable = data_enable,
                                               .write = spk_write};
  static const audio_codec_data_if_t mic_if = {.enable = data_enable,
                                               .read = mic_read};
  esp_codec_dev_cfg_t out_cfg = {.dev_type = ESP_CODEC_DEV_TYPE_OUT,
                                 .data_if = &spk_if};
  esp_codec_dev_cfg_t in_cfg = {.dev_type = ESP_CODEC_DEV_TYPE_IN,
                                .data_if = &mic_if};
  *spk = esp_codec_dev_new(&out_cfg);
  *mic = esp_codec_dev_new(&in_cfg);
  return *spk && *mic ? ESP_OK : ESP_FAIL;
}

static unsigned poll_buttons(void) { return muse_gpio_button_poll(&s_talk); }

static void wait_buttons(int timeout_ms) {
  muse_gpio_button_t *buttons[] = {&s_talk};
  muse_gpio_buttons_wait(buttons, 1, timeout_ms);
}

static esp_err_t read_power(muse_power_t *out) {
  out->battery_pct = -1;
  out->battery_mv = 0;
  out->charging = false;
  out->usb = usb_serial_jtag_is_connected();
  return ESP_OK;
}

static esp_err_t power_off(void) {
  set_brightness(0);
  audio_power(false);
  esp_lcd_panel_disp_on_off(s_panel, false);
  while (gpio_get_level(TALK_GPIO) == 0) {
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  esp_sleep_enable_ext0_wakeup(TALK_GPIO, 0);
  esp_deep_sleep_start();
  return ESP_FAIL;
}

static const muse_board_t s_board = {
    .name = "ESP32-S3 Custom ST7789",
    .width = LCD_W,
    .height = LCD_H,
    .round = false,
    .touch = false,
    .talk_button = "boot",
    .talk_hint = {LV_ALIGN_BOTTOM_RIGHT, -10, -6},
    .frame_ms = 40,
    .avatar_px = 0, /* auto-size (~160 px) so header and bottom captions fit in
                       240x240 */
    .init = init,
    .display_start = display_start,
    .display_lock = display_lock,
    .display_unlock = esp_lv_adapter_unlock,
    .set_brightness = set_brightness,
    .panel_sleep = panel_sleep,
    .display_pause = display_pause,
    .audio_init = audio_init,
    .mic_slot = 0, /* INMP441 with L/R to GND: left slot */
    .set_mic_gain = set_mic_gain,
    .audio_power = audio_power,
    .poll_buttons = poll_buttons,
    .wait_buttons = wait_buttons,
    .read_power = read_power,
    .power_off = power_off,
};

/* Home Link's app_main starts Muse with this board (main/main.c). */
const muse_board_t *muse_board_get(void) { return &s_board; }
