#pragma once
// Разбор задержек из строковых опций интерфейса (Ф-063).
// Чистая логика без ESPHome/LVGL: используется modes.yaml и host-тестами.

#include <cctype>
#include <string>

namespace panel_ui {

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
