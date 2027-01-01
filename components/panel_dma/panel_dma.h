#pragma once
// MIPI-DSI panel DMA auto-reload workaround for ESP32-P4.
//
// Ported from MaxGramser/homeassistant_espscreen components/smart_display/
// glass_dsi_refresh.cpp (docs/CAMERA.md "A frame's restart").
//
// ESP-IDF restarts the DSI scan-out DMA from the end-of-frame interrupt.
// The vertical blanking is only ~0.6 ms; a late interrupt (cache write-back,
// long critical section, PSRAM burst) misses the restart and the panel gets
// no data for a whole frame -> full-screen flash.  Put the DW-GDMA channel in
// hardware auto-reload mode once at the end of a frame, so it repeats the
// whole frame buffer by itself with no interrupt between frames.
//
// Also caps every PPA client's data burst to 64 bytes (IDF default is 128):
// shorter bursts give the panel's DMA its turn on the PSRAM bus between
// bursts, reducing real underruns while LVGL/PPA/DMA2D copy a frame.

#include <cstdint>
#include <cstddef>

#include <esp_attr.h>
#include <esp_err.h>
#include <esp_rom_sys.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <esp_private/dw_gdma.h>
#include <hal/dw_gdma_ll.h>
#include <esp_lcd_mipi_dsi.h>
#include <driver/ppa.h>
#include <soc/reg_base.h>

#include "esphome/core/log.h"

namespace panel_dma {

static constexpr const char *TAG = "panel_dma";

static dw_gdma_channel_handle_t panel_channel = nullptr;
static esp_lcd_panel_handle_t panel_handle = nullptr;
static int panel_w = 0;
static int panel_h = 0;

// Ф-063: валидируемый RTC-флаг (магия + версия), чтобы случайное значение
// после холодного старта не блокировало авто-перезагрузку навсегда.
static constexpr uint32_t HOLD_FAILED_MAGIC = 0x484F4C44;
static constexpr uint32_t HOLD_FAILED_VER = 1;
RTC_NOINIT_ATTR uint32_t hold_failed_magic;
RTC_NOINIT_ATTR uint32_t hold_failed_ver;

static bool hold_failed_marked() {
  return hold_failed_magic == HOLD_FAILED_MAGIC && hold_failed_ver == HOLD_FAILED_VER;
}

static void mark_hold_failed() {
  hold_failed_magic = HOLD_FAILED_MAGIC;
  hold_failed_ver = HOLD_FAILED_VER;
}

constexpr int64_t FRAME_WAIT_US = 100000;
constexpr int64_t BLANKING_WAIT_US = 50000;

static bool enabled(int ch) { return DW_GDMA.chen0.val & (1u << ch); }

template<typename Done>
static bool wait_for(Done done, int64_t timeout_us = FRAME_WAIT_US) {
  const int64_t from = esp_timer_get_time();
  while (!done()) {
    if (esp_timer_get_time() - from > timeout_us) return false;
  }
  return true;
}

// In the middle of a frame the end-of-frame interrupt is taken away, so the
// channel stops at the end of this frame, and is started again in auto-reload
// in that frame's blanking.  True when it was restarted.
static bool switch_to_reload(int ch, uint32_t base, size_t bytes) {
  volatile dmac_channel_reg_t &c = DW_GDMA.ch[ch];
  const auto sent = [&]() { return (uint32_t) c.sar0.sar0 - base; };
  if (!wait_for([&]() {
        const uint32_t s = sent();
        return s >= bytes / 5 && s <= bytes * 2 / 3;
      })) {
    // Ф-065: попытки продолжаются (tick раз в 1 с), но WARN — один раз за загрузку.
    static bool warned_not_moving = false;
    if (!warned_not_moving) {
      warned_not_moving = true;
      ESP_LOGW(TAG, "panel DMA does not move through its frame buffer as expected: keeping driver restart");
    }
    return false;
  }
  const uint32_t signals = c.int_sig_ena0.val;
  dw_gdma_ll_channel_enable_intr_propagation(&DW_GDMA, ch, UINT32_MAX, false);
  // Interrupts are off only for the last tenth of the frame and the blanking.
  // Ожидание остановки и запись регистров — в одной критической секции без
  // vTaskDelay: окно вертикального гашения ~0,6 мс, пауза планировщика
  // гарантированно его пропускает и возвращает вспышки (Ф-017).
  const bool near_end = wait_for([&]() { return sent() >= bytes * 9 / 10 || !enabled(ch); });
  static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
  bool stopped = false;
  portENTER_CRITICAL(&lock);
  if (near_end) {
    const int64_t from = esp_timer_get_time();
    while (enabled(ch) && esp_timer_get_time() - from < BLANKING_WAIT_US) {
    }
    stopped = !enabled(ch);
  }
  if (stopped) {
    dw_gdma_ll_channel_clear_intr(&DW_GDMA, ch, UINT32_MAX);
    dw_gdma_ll_channel_set_src_multi_block_type(&DW_GDMA, ch, DW_GDMA_BLOCK_TRANSFER_RELOAD);
    dw_gdma_ll_channel_set_dst_multi_block_type(&DW_GDMA, ch, DW_GDMA_BLOCK_TRANSFER_RELOAD);
    dw_gdma_ll_channel_set_src_addr(&DW_GDMA, ch, base);
    dw_gdma_ll_channel_set_dst_addr(&DW_GDMA, ch, MIPI_DSI_BRG_MEM_BASE);
    dw_gdma_ll_channel_set_block_markers(&DW_GDMA, ch, false, false, false);
    dw_gdma_ll_channel_enable(&DW_GDMA, ch, true);
  } else if (enabled(ch)) {
    // Не остановился/перезапустился — возвращаем штатному драйверу как было.
    c.int_sig_ena0.val = signals;
  }
  portEXIT_CRITICAL(&lock);
  return stopped;
}

static bool keeps_running(int ch) {
  const TickType_t tick3 = pdMS_TO_TICKS(3) > 0 ? pdMS_TO_TICKS(3) : 1;
  vTaskDelay(pdMS_TO_TICKS(50));
  const uint32_t first = DW_GDMA.ch[ch].sar0.sar0;
  vTaskDelay(tick3);
  return enabled(ch) && first != DW_GDMA.ch[ch].sar0.sar0;
}

bool hold_refresh(void *frame_buffer, size_t bytes) {
  if (hold_failed_marked()) {
    ESP_LOGW(TAG, "panel DMA keeps driver restart: previous attempt failed");
    return false;
  }
  int ch = -1;
  if (!panel_channel || dw_gdma_channel_get_id(panel_channel, &ch) != ESP_OK) return false;
  volatile dmac_channel_reg_t &c = DW_GDMA.ch[ch];
  if (c.cfg0.src_multblk_type != DW_GDMA_BLOCK_TRANSFER_LIST ||
      c.cfg0.dst_multblk_type != DW_GDMA_BLOCK_TRANSFER_LIST ||
      ((size_t) c.block_ts0.block_ts + 1) * 8 != bytes) {
    // Ф-065: попытки продолжаются (tick раз в 1 с), но WARN — один раз за загрузку.
    static bool warned_setup = false;
    if (!warned_setup) {
      warned_setup = true;
      ESP_LOGW(TAG, "panel DMA is not set up as expected: keeping driver restart");
    }
    return false;
  }
  // On revision 3 the DMA may see the frame buffer through another memory
  // view (only the top of the address differs): reload the address it reads.
  const uint32_t reading = c.sar0.sar0;
  const uint32_t base = reading - ((reading - (uint32_t) (uintptr_t) frame_buffer) & 0x0FFFFFFF);
  if (!switch_to_reload(ch, base, bytes)) return false;
  if (!keeps_running(ch)) {
    mark_hold_failed();
    ESP_LOGE(TAG, "panel DMA did not keep running on its own: restarting without it");
    esp_restart();
    return false;
  }
  ESP_LOGI(TAG, "panel DMA auto-reload enabled (channel %d)", ch);
  return true;
}

// Called from a 50 ms interval; applies the fix once panel + channel exist.
inline void tick() {
  static bool done = false;
  static int64_t last_attempt_ms = 0;
  if (done) return;
  // Ф-065: после аварийного рестарта RTC-флаг запрещает повторные попытки —
  // выходим сразу, без вызова hold_refresh (раньше WARN повторялся раз в 1 с).
  if (hold_failed_marked()) {
    done = true;
    return;
  }
  if (!panel_channel || !panel_handle || panel_w <= 0 || panel_h <= 0) return;
  const int64_t now = esp_timer_get_time() / 1000;
  if (last_attempt_ms != 0 && now - last_attempt_ms < 1000) return;
  void *fb = nullptr;
  if (esp_lcd_dpi_panel_get_frame_buffer(panel_handle, 1, &fb) != ESP_OK || fb == nullptr) return;
  last_attempt_ms = now;
  if (hold_refresh(fb, (size_t) panel_w * (size_t) panel_h * 2)) done = true;
}

}  // namespace panel_dma

extern "C" {

esp_err_t __real_dw_gdma_new_channel(const dw_gdma_channel_alloc_config_t *config,
                                     dw_gdma_channel_handle_t *ret_chan);
esp_err_t __wrap_dw_gdma_new_channel(const dw_gdma_channel_alloc_config_t *config,
                                     dw_gdma_channel_handle_t *ret_chan) {
  const esp_err_t err = __real_dw_gdma_new_channel(config, ret_chan);
  if (err == ESP_OK && config && ret_chan && config->dst.role == DW_GDMA_ROLE_PERIPH_DSI)
    panel_dma::panel_channel = *ret_chan;
  return err;
}

esp_err_t __real_esp_lcd_new_panel_dpi(esp_lcd_dsi_bus_handle_t bus,
                                       const esp_lcd_dpi_panel_config_t *panel_config,
                                       esp_lcd_panel_handle_t *ret_panel);
esp_err_t __wrap_esp_lcd_new_panel_dpi(esp_lcd_dsi_bus_handle_t bus,
                                       const esp_lcd_dpi_panel_config_t *panel_config,
                                       esp_lcd_panel_handle_t *ret_panel) {
  const esp_err_t err = __real_esp_lcd_new_panel_dpi(bus, panel_config, ret_panel);
  if (err == ESP_OK && panel_config && ret_panel) {
    panel_dma::panel_handle = *ret_panel;
    panel_dma::panel_w = panel_config->video_timing.h_size;
    panel_dma::panel_h = panel_config->video_timing.v_size;
  }
  return err;
}

esp_err_t __real_ppa_register_client(const ppa_client_config_t *config,
                                     ppa_client_handle_t *ret_client);
esp_err_t __wrap_ppa_register_client(const ppa_client_config_t *config,
                                     ppa_client_handle_t *ret_client) {
  if (!config) return __real_ppa_register_client(config, ret_client);
  ppa_client_config_t own = *config;
  // A zeroed config means ESP-IDF's default, the longest burst (128 bytes).
  if (own.data_burst_length == 0 || own.data_burst_length > PPA_DATA_BURST_LENGTH_64) {
    static bool reported = false;
    if (!reported) {
      reported = true;
      ESP_LOGI(panel_dma::TAG, "PPA burst capped to 64 bytes (was %d)", (int) config->data_burst_length);
    }
    own.data_burst_length = PPA_DATA_BURST_LENGTH_64;
  }
  return __real_ppa_register_client(&own, ret_client);
}

}  // extern "C"
