/*
 * SKYLAR: copy of arduino-esp32's libraries/ESP_SR/src/esp32-hal-sr.c (Espressif
 * Systems; its own notice follows) with public functions prefixed sky_ and one change marked
 * SKYLAR: MultiNet state is reset on entering command mode.
 *//*
 * SPDX-FileCopyrightText: 2015-2022 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Unlicense OR CC0-1.0
 */
#include "sdkconfig.h"
#if (CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32P4) && (CONFIG_MODEL_IN_FLASH || CONFIG_MODEL_IN_SDCARD)

#if !defined(ARDUINO_PARTITION_esp_sr_32) && !defined(ARDUINO_PARTITION_esp_sr_16) && !defined(ARDUINO_PARTITION_esp_sr_8)
#warning Compatible partition must be selected for ESP_SR to work
#endif

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/queue.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "esp_task_wdt.h"
#include "esp_check.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_mn_speech_commands.h"
#include "esp_process_sdkconfig.h"
#include "esp_afe_sr_models.h"
#include "esp_mn_models.h"
#include "esp_wn_iface.h"
#include "esp_wn_models.h"
#include "esp_afe_sr_iface.h"
#include "esp_mn_iface.h"
#include "model_path.h"
#include "flite_g2p.h"

#include "driver/i2s_common.h"
#include "sky_sr.h"
#include "esp32-hal-log.h"

#undef ESP_GOTO_ON_FALSE
#define ESP_GOTO_ON_FALSE(a, err_code, goto_tag, format, ...) \
  do {                                                        \
    if (unlikely(!(a))) {                                     \
      log_e(format, ##__VA_ARGS__);                           \
      ret = err_code;                                         \
      goto goto_tag;                                          \
    }                                                         \
  } while (0)

#undef ESP_RETURN_ON_FALSE
#define ESP_RETURN_ON_FALSE(a, err_code, format, ...) \
  do {                                                \
    if (unlikely(!(a))) {                             \
      log_e(format, ##__VA_ARGS__);                   \
      return err_code;                                \
    }                                                 \
  } while (0)

#define NEED_DELETE    BIT0
#define FEED_DELETED   BIT1
#define DETECT_DELETED BIT2
#define PAUSE_FEED     BIT3
#define PAUSE_DETECT   BIT4
#define RESUME_FEED    BIT5
#define RESUME_DETECT  BIT6

typedef struct {
  wakenet_state_t wakenet_mode;
  esp_mn_state_t state;
  int command_id;
  int phrase_id;
} sr_result_t;

typedef struct {
  model_iface_data_t *model_data;
  const esp_mn_iface_t *multinet;
  const esp_afe_sr_iface_t *afe_handle;
  esp_afe_sr_data_t *afe_data;
  int16_t *afe_in_buffer;
  sr_mode_t mode;
  uint8_t i2s_rx_chan_num;
  sr_event_cb user_cb;
  void *user_cb_arg;
  sr_fill_cb fill_cb;
  void *fill_cb_arg;
  TaskHandle_t feed_task;
  TaskHandle_t detect_task;
  TaskHandle_t handle_task;
  QueueHandle_t result_que;
  EventGroupHandle_t event_group;
} sr_data_t;

static srmodel_list_t *models = NULL;
static sr_data_t *g_sr_data = NULL;
static volatile bool sky_trace = false;             // SKYLAR: per-second timing and decode trace, serial 't'
static volatile bool sky_mn_need_clean = false;   // SKYLAR
void sky_sr_note(const char *fmt, ...);            // SKYLAR: provided by Listen.cpp, goes to the device log
/* SKYLAR: front-end tuning applied before the AFE is created. Runtime-settable so
   the options can be compared without reflashing (takes effect on sky_sr_start). */
static int sky_ns = 1, sky_agc = 0, sky_vad_mode = -1, sky_vad = 0;   // neural VAD off: it cost 14 ms per 32 ms chunk on core 1
void sky_sr_set_afe_options(int ns, int agc, int vad_mode) { sky_ns = ns; sky_agc = agc; sky_vad_mode = vad_mode; }
static int sky_afe_core = -9, sky_afe_prio = -9, sky_afe_mode_v = -9, sky_afe_rb = -9;
static void sky_afe_tune(afe_config_t *c) {
  sky_afe_core = c->afe_perferred_core; sky_afe_prio = c->afe_perferred_priority; sky_afe_mode_v = (int)c->afe_mode; sky_afe_rb = c->afe_ringbuf_size;
  c->ns_init = sky_ns != 0;
  c->agc_init = sky_agc != 0;
  c->vad_init = sky_vad != 0;
  if (sky_vad_mode >= 0) c->vad_mode = (vad_mode_t)sky_vad_mode;
  log_printf("sr: afe ns %d agc %d vad_mode %d linear_gain %.1f afe task core %d prio %d mode %d\n", (int)c->ns_init, (int)c->agc_init, (int)c->vad_mode, c->afe_linear_gain, c->afe_perferred_core, c->afe_perferred_priority, (int)c->afe_mode);
}
void sky_sr_set_trace(bool on) { sky_trace = on; }
esp_err_t sky_sr_set_threshold(float t) { if (!g_sr_data || !g_sr_data->multinet) return ESP_ERR_INVALID_STATE; g_sr_data->multinet->set_det_threshold(g_sr_data->model_data, t); log_printf("sr: threshold %.2f\n", t); return ESP_OK; }   /* SKYLAR */
void sky_sr_log_results(void) { if (!g_sr_data || !g_sr_data->multinet) return; esp_mn_results_t *r = g_sr_data->multinet->get_results(g_sr_data->model_data); if (r && sky_trace) sky_sr_note("sr: at close heard \"%s\" raw \"%s\" prob %.2f", r->string, r->raw_string, r->num ? r->prob[0] : 0.0f); }   /* SKYLAR */
void sky_sr_info(void) { if (!g_sr_data) return; log_printf("sr: afe task core %d prio %d mode %d ringbuf %d\n", sky_afe_core, sky_afe_prio, sky_afe_mode_v, sky_afe_rb); log_printf("sr: feed chunk %d fetch chunk %d feed ch %d\n", g_sr_data->afe_handle->get_feed_chunksize(g_sr_data->afe_data), g_sr_data->afe_handle->get_fetch_chunksize(g_sr_data->afe_data), g_sr_data->afe_handle->get_feed_channel_num(g_sr_data->afe_data)); }   /* SKYLAR */

// SKYLAR: replace the command set at runtime (call with the mode OFF; it must
// not race with detect()). Logs the phonemes the g2p produced for each phrase.
esp_err_t sky_sr_set_commands(const sr_cmd_t *cmds, size_t n) {
  if (!g_sr_data || !g_sr_data->multinet) return ESP_ERR_INVALID_STATE;
  esp_mn_commands_clear();
  for (size_t i = 0; i < n; i++) {
    char *ph = flite_g2p(cmds[i].str, 1);
    if (!ph) { log_printf("sr: no phonemes for '%s'\n", cmds[i].str); continue; }
    esp_mn_commands_phoneme_add(cmds[i].command_id, cmds[i].str, ph);
    log_printf("sr: cmd %d '%s' -> %s\n", cmds[i].command_id, cmds[i].str, ph);
    free(ph);
  }
  esp_mn_error_t *err = esp_mn_commands_update();
  if (err) for (int i = 0; i < err->num; i++) log_printf("sr: rejected cmd id %d\n", err->phrases[i]->command_id);
  return ESP_OK;
}

esp_err_t sky_sr_set_mode(sr_mode_t mode);

void sr_handler_task(void *pvParam) {
  while (true) {
    sr_result_t result;
    if (xQueueReceive(g_sr_data->result_que, &result, portMAX_DELAY) != pdTRUE) {
      continue;
    }

    if (WAKENET_DETECTED == result.wakenet_mode) {
      if (g_sr_data->user_cb) {
        g_sr_data->user_cb(g_sr_data->user_cb_arg, SR_EVENT_WAKEWORD, -1, -1);
      }
      continue;
    }

    if (WAKENET_CHANNEL_VERIFIED == result.wakenet_mode) {
      if (g_sr_data->user_cb) {
        g_sr_data->user_cb(g_sr_data->user_cb_arg, SR_EVENT_WAKEWORD_CHANNEL, result.command_id, -1);
      }
      continue;
    }

#ifndef CONFIG_SR_MN_EN_NONE
    if (ESP_MN_STATE_DETECTED == result.state) {
      if (g_sr_data->user_cb) {
        g_sr_data->user_cb(g_sr_data->user_cb_arg, SR_EVENT_COMMAND, result.command_id, result.phrase_id);
      }
      continue;
    }

    if (ESP_MN_STATE_TIMEOUT == result.state) {
      if (g_sr_data->user_cb) {
        g_sr_data->user_cb(g_sr_data->user_cb_arg, SR_EVENT_TIMEOUT, -1, -1);
      }
      continue;
    }
#endif
  }
  vTaskDelete(NULL);
}

static void audio_feed_task(void *arg) {
  size_t bytes_read = 0;
  int audio_chunksize = g_sr_data->afe_handle->get_feed_chunksize(g_sr_data->afe_data);
  int feed_channel = g_sr_data->afe_handle->get_feed_channel_num(g_sr_data->afe_data);

  /* Allocate audio buffer and check for result */
  int16_t *audio_buffer = heap_caps_malloc(audio_chunksize * sizeof(int16_t) * feed_channel, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (NULL == audio_buffer) {
    esp_system_abort("No mem for audio buffer");
  }
  g_sr_data->afe_in_buffer = audio_buffer;

  while (true) {
    EventBits_t bits = xEventGroupGetBits(g_sr_data->event_group);
    if (NEED_DELETE & bits) {
      xEventGroupSetBits(g_sr_data->event_group, FEED_DELETED);
      break;
    }
    if (PAUSE_FEED & bits) {
      xEventGroupWaitBits(g_sr_data->event_group, PAUSE_FEED | RESUME_FEED, 1, 1, portMAX_DELAY);
    }

    /* Read audio data from I2S bus */
    //ToDo: handle error
    if (g_sr_data->fill_cb == NULL) {
      vTaskDelay(100);
      continue;
    }
    int64_t skyT0 = esp_timer_get_time();   /* SKYLAR */
    esp_err_t err = g_sr_data->fill_cb(
      g_sr_data->fill_cb_arg, (char *)audio_buffer, audio_chunksize * g_sr_data->i2s_rx_chan_num * sizeof(int16_t), &bytes_read, portMAX_DELAY
    );
    if (err != ESP_OK) {
      vTaskDelay(100);
      continue;
    }

    /* Channel Adjust */
    if (g_sr_data->i2s_rx_chan_num < feed_channel) {
      for (int i = audio_chunksize - 1; i >= 0; i--) {
        for (int f = feed_channel - 1; f >= 0; f--) {
          if (f >= g_sr_data->i2s_rx_chan_num) {
            audio_buffer[i * feed_channel + f] = 0;
          } else {
            audio_buffer[i * feed_channel + f] = audio_buffer[i * g_sr_data->i2s_rx_chan_num + f];
          }
        }
      }
    }

    /* Feed samples of an audio stream to the AFE_SR */
    int64_t skyT1 = esp_timer_get_time();   /* SKYLAR */
    g_sr_data->afe_handle->feed(g_sr_data->afe_data, audio_buffer);
    { static int64_t fillUs = 0, feedUs = 0; static int n = 0; static int64_t last = 0; int64_t t2 = esp_timer_get_time(); fillUs += skyT1 - skyT0; feedUs += t2 - skyT1; n++; if (t2 - last > 1000000) { last = t2; if (sky_trace) log_printf("sr: feed loop %d/s, fill avg %lld us, afe feed avg %lld us\n", n, n ? fillUs / n : 0, n ? feedUs / n : 0); fillUs = feedUs = 0; n = 0; } }   /* SKYLAR */
    vTaskDelay(2);
  }
  vTaskDelete(NULL);
}

static void audio_detect_task(void *arg) {
#ifndef CONFIG_SR_MN_EN_NONE
  int afe_chunksize = g_sr_data->afe_handle->get_fetch_chunksize(g_sr_data->afe_data);
  int mu_chunksize = g_sr_data->multinet->get_samp_chunksize(g_sr_data->model_data);
  assert(mu_chunksize == afe_chunksize);
#endif
  log_i("------------detect start------------");

  while (true) {
    EventBits_t bits = xEventGroupGetBits(g_sr_data->event_group);
    if (NEED_DELETE & bits) {
      xEventGroupSetBits(g_sr_data->event_group, DETECT_DELETED);
      break;
    }
    if (PAUSE_DETECT & bits) {
      xEventGroupWaitBits(g_sr_data->event_group, PAUSE_DETECT | RESUME_DETECT, 1, 1, portMAX_DELAY);
    }

    int64_t skyF0 = esp_timer_get_time();   /* SKYLAR */
    afe_fetch_result_t *res = g_sr_data->afe_handle->fetch(g_sr_data->afe_data);
    int64_t skyF1 = esp_timer_get_time();   /* SKYLAR */
    if (!res || res->ret_value == ESP_FAIL) {
      log_e("fetch failed");
      vTaskDelay(100);
      continue;
    }

    if (g_sr_data->mode == SR_MODE_WAKEWORD) {
      if (res->wakeup_state == WAKENET_DETECTED) {
        log_d("wakeword detected");
        sr_result_t result = {
          .wakenet_mode = WAKENET_DETECTED,
          .state = ESP_MN_STATE_DETECTING,
          .command_id = 0,
          .phrase_id = 0,
        };
        xQueueSend(g_sr_data->result_que, &result, 0);
      } else if (res->wakeup_state == WAKENET_CHANNEL_VERIFIED) {
        sky_sr_set_mode(SR_MODE_OFF);
        log_d("AFE_FETCH_CHANNEL_VERIFIED, channel index: %d", res->trigger_channel_id);
        sr_result_t result = {
          .wakenet_mode = WAKENET_CHANNEL_VERIFIED,
          .state = ESP_MN_STATE_DETECTING,
          .command_id = res->trigger_channel_id,
          .phrase_id = 0,
        };
        xQueueSend(g_sr_data->result_que, &result, 0);
      }
    }

#ifndef CONFIG_SR_MN_EN_NONE
    {   /* SKYLAR: once-a-second trace of what the detect loop sees */
      static uint32_t lastTrace = 0, fetches = 0, vadSpeech = 0, bytes = 0;
      fetches++; bytes += res->data_size; if (res->vad_state == VAD_SPEECH) vadSpeech++;
      uint32_t nowMs = (uint32_t)(esp_timer_get_time() / 1000);
      if (nowMs - lastTrace >= 1000) {
        lastTrace = nowMs;
        if (sky_trace) log_printf("sr: mode %d fetches %lu vad-speech %lu bytes %lu\n", (int)g_sr_data->mode, (unsigned long)fetches, (unsigned long)vadSpeech, (unsigned long)bytes);
        fetches = vadSpeech = bytes = 0;
      }
    }
    if (g_sr_data->mode == SR_MODE_COMMAND) {

      esp_mn_state_t mn_state = ESP_MN_STATE_DETECTING;
      if (sky_mn_need_clean) { sky_mn_need_clean = false; g_sr_data->multinet->clean(g_sr_data->model_data); if (sky_trace) log_printf("sr: mn clean\n"); }   /* SKYLAR */
      int64_t skyD0 = esp_timer_get_time(); (void)skyD0;   /* SKYLAR */
      mn_state = g_sr_data->multinet->detect(g_sr_data->model_data, res->data);
      { static int64_t fUs = 0, dUs = 0, last = 0; static int n = 0; int64_t t = esp_timer_get_time(); fUs += skyF1 - skyF0; dUs += t - skyF1; n++; if (t - last > 1000000) { last = t; if (sky_trace) log_printf("sr: detect loop %d/s, fetch avg %lld us, detect avg %lld us\n", n, n ? fUs / n : 0, n ? dUs / n : 0); fUs = dUs = 0; n = 0; } }   /* SKYLAR */
      { static int last = -1; if ((int)mn_state != last) { if (sky_trace) log_printf("sr: mn state %d -> %d\n", last, (int)mn_state); last = (int)mn_state; } }   /* SKYLAR */

      if (ESP_MN_STATE_DETECTING == mn_state) {
        continue;
      }

      if (ESP_MN_STATE_TIMEOUT == mn_state) {
        { esp_mn_results_t *r = g_sr_data->multinet->get_results(g_sr_data->model_data); if (r && sky_trace) sky_sr_note("sr: timeout, heard \"%s\" raw \"%s\" prob %.2f", r->string, r->raw_string, r->num ? r->prob[0] : 0.0f); }   /* SKYLAR */
        sky_sr_set_mode(SR_MODE_OFF);
        log_d("Time out");
        sr_result_t result = {
          .wakenet_mode = WAKENET_NO_DETECT,
          .state = mn_state,
          .command_id = 0,
          .phrase_id = 0,
        };
        xQueueSend(g_sr_data->result_que, &result, 0);
        continue;
      }

      if (ESP_MN_STATE_DETECTED == mn_state) {
        sky_sr_set_mode(SR_MODE_OFF);
        esp_mn_results_t *mn_result = g_sr_data->multinet->get_results(g_sr_data->model_data);
        sky_sr_note("sr: detected \"%s\" raw \"%s\" prob %.2f", mn_result->string, mn_result->raw_string, mn_result->num ? mn_result->prob[0] : 0.0f);   /* SKYLAR */
        for (int i = 0; i < mn_result->num; i++) {
          log_d("TOP %d, command_id: %d, phrase_id: %d, probability: %f", i + 1, mn_result->command_id[i], mn_result->phrase_id[i], mn_result->prob[i]);
        }

        int sr_command_id = mn_result->command_id[0];
        int sr_phrase_id = mn_result->phrase_id[0];
        log_d("Detected command_id : %d, phrase_id: %d, string: %s, raw_string: %s", sr_command_id, sr_phrase_id, mn_result->string, mn_result->raw_string);
        sr_result_t result = {
          .wakenet_mode = WAKENET_NO_DETECT,
          .state = mn_state,
          .command_id = sr_command_id,
          .phrase_id = sr_phrase_id,
        };
        xQueueSend(g_sr_data->result_que, &result, 0);
        continue;
      }
      log_e("Exception unhandled");
    }
#endif
  }
  vTaskDelete(NULL);
}

esp_err_t sky_sr_set_mode(sr_mode_t mode) {
  ESP_RETURN_ON_FALSE(NULL != g_sr_data, ESP_ERR_INVALID_STATE, "SR is not running");
  switch (mode) {
    case SR_MODE_OFF:
      if (g_sr_data->mode == SR_MODE_WAKEWORD) {
        g_sr_data->afe_handle->disable_wakenet(g_sr_data->afe_data);
      }
      break;
    case SR_MODE_WAKEWORD:
      if (g_sr_data->mode != SR_MODE_WAKEWORD) {
        g_sr_data->afe_handle->enable_wakenet(g_sr_data->afe_data);
      }
      break;
#ifndef CONFIG_SR_MN_EN_NONE
    case SR_MODE_COMMAND:
      if (g_sr_data->mode == SR_MODE_WAKEWORD) {
        g_sr_data->afe_handle->disable_wakenet(g_sr_data->afe_data);
      }
      // SKYLAR: a window that ends without a result otherwise carries MultiNet's
      // timeout clock into the next window, which then times out mid-phrase.
      // The reset itself runs on the detect task (see audio_detect_task) because
      // clean() must not race with detect().
      sky_mn_need_clean = true;
      break;
#else
    case SR_MODE_COMMAND: log_e("SR_MODE_COMMAND is not supported when CONFIG_SR_MN_EN_NONE is enabled"); return ESP_ERR_NOT_SUPPORTED;
#endif
    default: return ESP_FAIL;
  }
  g_sr_data->mode = mode;
  return ESP_OK;
}

esp_err_t sky_sr_start(
  sr_fill_cb fill_cb, void *fill_cb_arg, sr_channels_t rx_chan, sr_mode_t mode, const char *input_format, const sr_cmd_t sr_commands[], size_t cmd_number,
  sr_event_cb cb, void *cb_arg
) {
  esp_err_t ret = ESP_OK;
  ESP_RETURN_ON_FALSE(NULL == g_sr_data, ESP_ERR_INVALID_STATE, "SR already running");

  g_sr_data = heap_caps_calloc(1, sizeof(sr_data_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  ESP_RETURN_ON_FALSE(NULL != g_sr_data, ESP_ERR_NO_MEM, "Failed create sr data");

  g_sr_data->result_que = xQueueCreate(3, sizeof(sr_result_t));
  ESP_GOTO_ON_FALSE(NULL != g_sr_data->result_que, ESP_ERR_NO_MEM, err, "Failed create result queue");

  g_sr_data->event_group = xEventGroupCreate();
  ESP_GOTO_ON_FALSE(NULL != g_sr_data->event_group, ESP_ERR_NO_MEM, err, "Failed create event_group");

  BaseType_t ret_val;
  g_sr_data->user_cb = cb;
  g_sr_data->user_cb_arg = cb_arg;
  g_sr_data->fill_cb = fill_cb;
  g_sr_data->fill_cb_arg = fill_cb_arg;
  g_sr_data->i2s_rx_chan_num = rx_chan + 1;
  g_sr_data->mode = mode;

  // Init Model
  log_d("init model");
  models = esp_srmodel_init("model");

  // Load WakeWord Detection
  log_d("init wakenet");
  afe_config_t *afe_config = afe_config_init(input_format, models, AFE_TYPE_SR, AFE_MODE_LOW_COST);
  sky_afe_tune(afe_config);   /* SKYLAR: front-end options, see sky_afe_tune */
  g_sr_data->afe_handle = esp_afe_handle_from_config(afe_config);
  log_d("load wakenet '%s'", afe_config->wakenet_model_name);
  g_sr_data->afe_data = g_sr_data->afe_handle->create_from_config(afe_config);
  afe_config_free(afe_config);

// Load Custom Command Detection
#ifndef CONFIG_SR_MN_EN_NONE
  log_d("init multinet");
  char *mn_name = esp_srmodel_filter(models, ESP_MN_PREFIX, ESP_MN_ENGLISH);
  log_d("load multinet '%s'", mn_name);
  g_sr_data->multinet = esp_mn_handle_from_name(mn_name);
  log_d("load model_data '%s'", mn_name);
  g_sr_data->model_data = g_sr_data->multinet->create(mn_name, 5760);

  // Add commands
  esp_mn_commands_alloc((esp_mn_iface_t *)g_sr_data->multinet, (model_iface_data_t *)g_sr_data->model_data);
  log_i("add %lu commands", (unsigned long)cmd_number);
  for (size_t i = 0; i < cmd_number; i++) {
    char *phonemes = flite_g2p(sr_commands[i].str, 1);
    if (phonemes == NULL) {
      log_e("failed to generate phonemes for cmd[%d] phrase[%lu]:'%s'", sr_commands[i].command_id, (unsigned long)i, sr_commands[i].str);
      continue;
    }
    esp_mn_commands_phoneme_add(sr_commands[i].command_id, (const char *)(sr_commands[i].str), phonemes);
    free(phonemes);
    log_i("  cmd[%d] phrase[%lu]:'%s'", sr_commands[i].command_id, (unsigned long)i, sr_commands[i].str);
  }

  // Load commands
  esp_mn_error_t *err_id = esp_mn_commands_update();
  if (err_id) {
    for (int i = 0; i < err_id->num; i++) {
      log_e("err cmd id:%d", err_id->phrases[i]->command_id);
    }
  }
#endif

  int feed_channel = g_sr_data->afe_handle->get_feed_channel_num(g_sr_data->afe_data);
  log_i(
    "audio_chunksize=%d, feed_channel=%d, i2s_rx_chan_num=%d", g_sr_data->afe_handle->get_feed_chunksize(g_sr_data->afe_data), feed_channel,
    g_sr_data->i2s_rx_chan_num
  );
  assert(feed_channel >= g_sr_data->i2s_rx_chan_num);

  //Start tasks
  log_d("start tasks");
  // SKYLAR: the three stacks (18 KB) live in PSRAM; internal RAM is the scarce resource.
  // None of these tasks writes to flash, which a PSRAM stack must never do.
  ret_val = xTaskCreatePinnedToCoreWithCaps(&audio_feed_task, "SR Feed Task", 4 * 1024, NULL, 5, &g_sr_data->feed_task, 0, MALLOC_CAP_SPIRAM);
  ESP_GOTO_ON_FALSE(pdPASS == ret_val, ESP_FAIL, err, "Failed create audio feed task");
  vTaskDelay(10);
  ret_val = xTaskCreatePinnedToCoreWithCaps(&audio_detect_task, "SR Detect Task", 8 * 1024, NULL, 5, &g_sr_data->detect_task, 1, MALLOC_CAP_SPIRAM);
  ESP_GOTO_ON_FALSE(pdPASS == ret_val, ESP_FAIL, err, "Failed create audio detect task");
  ret_val = xTaskCreatePinnedToCoreWithCaps(&sr_handler_task, "SR Handler Task", 6 * 1024, NULL, configMAX_PRIORITIES - 1, &g_sr_data->handle_task, 1, MALLOC_CAP_SPIRAM);
  ESP_GOTO_ON_FALSE(pdPASS == ret_val, ESP_FAIL, err, "Failed create audio handler task");

  return ESP_OK;
err:
  sky_sr_stop();
  return ret;
}

esp_err_t sky_sr_stop(void) {
  ESP_RETURN_ON_FALSE(NULL != g_sr_data, ESP_ERR_INVALID_STATE, "SR is not running");

  /**
     * Waiting for all task stopped
     * TODO: A task creation failure cannot be handled correctly now
     * */
  vTaskDelete(g_sr_data->handle_task);
  xEventGroupSetBits(g_sr_data->event_group, NEED_DELETE);
  xEventGroupWaitBits(g_sr_data->event_group, NEED_DELETE | FEED_DELETED | DETECT_DELETED, 1, 1, portMAX_DELAY);

  if (g_sr_data->result_que) {
    vQueueDelete(g_sr_data->result_que);
    g_sr_data->result_que = NULL;
  }

  if (g_sr_data->event_group) {
    vEventGroupDelete(g_sr_data->event_group);
    g_sr_data->event_group = NULL;
  }

#ifndef CONFIG_SR_MN_EN_NONE
  if (g_sr_data->model_data) {
    g_sr_data->multinet->destroy(g_sr_data->model_data);
  }
#endif

  if (g_sr_data->afe_data) {
    g_sr_data->afe_handle->destroy(g_sr_data->afe_data);
  }

  if (g_sr_data->afe_in_buffer) {
    heap_caps_free(g_sr_data->afe_in_buffer);
  }

  heap_caps_free(g_sr_data);
  g_sr_data = NULL;
  return ESP_OK;
}

esp_err_t sky_sr_pause(void) {
  ESP_RETURN_ON_FALSE(NULL != g_sr_data, ESP_ERR_INVALID_STATE, "SR is not running");
  xEventGroupSetBits(g_sr_data->event_group, PAUSE_FEED | PAUSE_DETECT);
  return ESP_OK;
}

esp_err_t sky_sr_resume(void) {
  ESP_RETURN_ON_FALSE(NULL != g_sr_data, ESP_ERR_INVALID_STATE, "SR is not running");
  xEventGroupSetBits(g_sr_data->event_group, RESUME_FEED | RESUME_DETECT);
  return ESP_OK;
}

#endif  // CONFIG_IDF_TARGET_ESP32S3
