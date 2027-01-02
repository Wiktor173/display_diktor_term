#pragma once
// Ф-066: реестр кнопок UI и последовательностей LVGL-событий для
// имитации нажатия из API (press_button). Чистый C++ без LVGL/ESPHome —
// проверяется host-тестами (esphome/tests/test_events.cpp) и статическими
// проверками check_predeploy.py (полнота покрытия кнопок самотестом).

#include <cstddef>
#include <cstdint>

namespace panel_ui {

enum class ButtonKind : uint8_t {
  Click = 0,    // on_click: только CLICKED (не дёргать PRESSED/tick_cb)
  Stepper = 1,  // степпер: PRESSED -> SHORT_CLICKED -> RELEASED
  ListRow = 2,  // динамическая строка списка событий: CLICKED
};

enum class ButtonEvent : uint8_t {
  Pressed = 0,
  Released = 1,
  Clicked = 2,
  ShortClicked = 3,
};

struct ButtonSpec {
  const char *name;
  ButtonKind kind;
};

inline constexpr ButtonSpec kButtons[] = {
    // Таббар и подвкладки
    {"btn_tab_home", ButtonKind::Click},
    {"btn_tab_microphone", ButtonKind::Click},
    {"btn_tab_dictor", ButtonKind::Click},
    {"btn_tab_settings", ButtonKind::Click},
    {"btn_tab_service", ButtonKind::Click},
    {"btn_sub_sound", ButtonKind::Click},
    {"btn_sub_screen", ButtonKind::Click},
    {"btn_sub_diag", ButtonKind::Click},
    {"btn_sub_service_tv", ButtonKind::Click},
    {"btn_sub_service_music", ButtonKind::Click},
    // Степперы настроек (18)
    {"btn_bri_minus", ButtonKind::Stepper},
    {"btn_bri_plus", ButtonKind::Stepper},
    {"btn_standby_bri_minus", ButtonKind::Stepper},
    {"btn_standby_bri_plus", ButtonKind::Stepper},
    {"btn_soon_mic_minus", ButtonKind::Stepper},
    {"btn_soon_mic_plus", ButtonKind::Stepper},
    {"btn_vol_mic_minus", ButtonKind::Stepper},
    {"btn_vol_mic_plus", ButtonKind::Stepper},
    {"btn_soon_dictor_minus", ButtonKind::Stepper},
    {"btn_soon_dictor_plus", ButtonKind::Stepper},
    {"btn_vol_dictor_minus", ButtonKind::Stepper},
    {"btn_vol_dictor_plus", ButtonKind::Stepper},
    {"btn_vol_file_minus", ButtonKind::Stepper},
    {"btn_vol_file_plus", ButtonKind::Stepper},
    {"btn_tick_vol_minus", ButtonKind::Stepper},
    {"btn_tick_vol_plus", ButtonKind::Stepper},
    {"btn_list_actual_minus", ButtonKind::Stepper},
    {"btn_list_actual_plus", ButtonKind::Stepper},
    // Диагностика, модалки, зоны
    {"btn_restart_request", ButtonKind::Click},
    {"btn_modal_ok", ButtonKind::Click},
    {"btn_modal_cancel", ButtonKind::Click},
    {"btn_modal_confirm", ButtonKind::Click},
    {"btn_modal_delete", ButtonKind::Click},
    {"btn_modal_listen", ButtonKind::Click},
    {"btn_modal_move", ButtonKind::Click},
    {"btn_zone_all", ButtonKind::Click},
    {"btn_zone_hall", ButtonKind::Click},
    {"btn_zone_changing", ButtonKind::Click},
    {"btn_zone_baths", ButtonKind::Click},
    {"btn_zone_ok", ButtonKind::Click},
    // Кликабельные карточки и строки очереди эфира
    {"btn_home_mic", ButtonKind::Click},
    {"home_mic_card", ButtonKind::Click},
    {"home_dictor_card", ButtonKind::Click},
    {"air_row_0", ButtonKind::Click},
    {"air_row_1", ButtonKind::Click},
    {"air_row_2", ButtonKind::Click},
    {"air_row_3", ButtonKind::Click},
    {"air_row_4", ButtonKind::Click},
    // Динамические строки списков событий (первая видимая строка)
    {"list_home_0", ButtonKind::ListRow},
    {"list_mic_0", ButtonKind::ListRow},
    {"list_dictor_0", ButtonKind::ListRow},
};

inline constexpr size_t kButtonCount = sizeof(kButtons) / sizeof(kButtons[0]);

inline const ButtonSpec *find_button(const char *name) {
  if (name == nullptr) return nullptr;
  for (size_t i = 0; i < kButtonCount; i++) {
    const char *a = kButtons[i].name;
    const char *b = name;
    while (*a != '\0' && *a == *b) {
      a++;
      b++;
    }
    if (*a == '\0' && *b == '\0') return &kButtons[i];
  }
  return nullptr;
}

// Заполняет последовательность кодов LVGL-событий для вида кнопки.
inline int button_sequence(ButtonKind kind, ButtonEvent out[4]) {
  if (kind == ButtonKind::Stepper) {
    out[0] = ButtonEvent::Pressed;
    out[1] = ButtonEvent::ShortClicked;
    out[2] = ButtonEvent::Released;
    return 3;
  }
  // Click и ListRow: только CLICKED. Для Click это не запускает tick_cb на
  // PRESSED, иначе on_idle короткого тика сбрасывает listening после play_media.
  out[0] = ButtonEvent::Clicked;
  return 1;
}

}  // namespace panel_ui
