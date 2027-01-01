#pragma once
// Разбор задержек из строковых опций интерфейса (Ф-063).
// Чистая логика без ESPHome/LVGL: используется modes.yaml и host-тестами.

#include <cctype>
#include <cstdint>
#include <string>

namespace panel_ui {

// Окно пробуждения (wake_screen / выход из ночного режима). Дедлайн хранится
// в uint32_t millis() и может жить только ограниченное время: явный флаг
// активности отделяет «окно не задано/истекло» от 32-битных сравнений.
constexpr uint32_t AWAKE_MAX_WINDOW_MS = 24u * 60u * 60u * 1000u;

struct AwakeWindow {
  bool active = false;
  uint32_t deadline = 0;
};

// Активно ли окно: флаг взведён, дедлайн в будущем и остаток не больше
// максимального окна (защита от устаревшего дедлайна после переполнения millis).
inline bool awake_window_active(const AwakeWindow &w, uint32_t now,
                                uint32_t max_window_ms = AWAKE_MAX_WINDOW_MS) {
  if (!w.active) return false;
  const int32_t remaining = static_cast<int32_t>(w.deadline - now);
  if (remaining <= 0) return false;
  return static_cast<uint32_t>(remaining) <= max_window_ms;
}

// Сбросить истёкшее/невалидное окно (вызывается на каждом тике modes).
inline void awake_window_tick(AwakeWindow &w, uint32_t now,
                              uint32_t max_window_ms = AWAKE_MAX_WINDOW_MS) {
  if (!awake_window_active(w, now, max_window_ms)) {
    w.active = false;
    w.deadline = 0;
  }
}

// Продлить окно, не сокращая уже активное. Новое окно задаётся от now;
// duration_ms == 0 не активирует окно. Истёкший/устаревший дедлайн заменяется.
inline void awake_window_extend(AwakeWindow &w, uint32_t now, uint32_t duration_ms,
                                uint32_t max_window_ms = AWAKE_MAX_WINDOW_MS) {
  awake_window_tick(w, now, max_window_ms);
  if (duration_ms == 0) return;
  if (duration_ms > max_window_ms) duration_ms = max_window_ms;
  const uint32_t until = now + duration_ms;
  if (!w.active) {
    w.active = true;
    w.deadline = until;
    return;
  }
  const int32_t cur_remaining = static_cast<int32_t>(w.deadline - now);
  const int32_t new_remaining = static_cast<int32_t>(until - now);
  if (new_remaining > cur_remaining) w.deadline = until;
}

// "30 секунд" / "1 минута" / "5 минут" -> секунды.
// Пустая/нераспознанная строка или значение <= 0 -> fallback; результат
// ограничивается снизу 5 секундами. ok (если передан) — распознано ли значение.
inline int parse_secs(const std::string &s, int fallback, bool *ok = nullptr) {
  if (ok) *ok = false;
  size_t i = 0;
  while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) i++;
  const size_t d0 = i;
  long v = 0;
  while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
    if (v < 1000000) v = v * 10 + (s[i] - '0');
    i++;
  }
  if (i == d0 || v <= 0) return fallback;
  std::string rem;
  for (; i < s.size(); i++) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (!std::isspace(c)) rem.push_back(static_cast<char>(std::tolower(c)));
  }
  if (rem.find("мин") != std::string::npos) {
    v *= 60;
  } else if (!rem.empty() && rem.find("сек") == std::string::npos && rem != "с") {
    return fallback;
  }
  if (v < 5) v = 5;
  if (ok) *ok = true;
  return static_cast<int>(v);
}

}  // namespace panel_ui
