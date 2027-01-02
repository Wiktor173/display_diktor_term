#pragma once
// Ф-066: экранирование строк для JSON-снимка состояния интерфейса
// (ESPHome text_sensor → HA sensor.panel_admin_ui_state). Чистый C++ —
// проверяется host-тестами.

#include <cstdio>
#include <string>

namespace panel_ui {

inline std::string json_escape(const std::string &in) {
  std::string out;
  out.reserve(in.size() + 8);
  for (unsigned char c : in) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", (unsigned) c);
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  return out;
}

// Экранированный фрагмент не длиннее max_bytes байт: не режет escape-последо-
// тельности и многобайтные UTF-8 символы пополам. Используется для aid, чтобы
// итоговое состояние text_sensor гарантированно укладывалось в лимит HA 255.
inline std::string json_escape_truncated(const std::string &in, size_t max_bytes) {
  std::string out;
  if (max_bytes > 0 && in.size() < max_bytes) out.reserve(in.size() + 8);
  size_t i = 0;
  while (i < in.size()) {
    const unsigned char c = static_cast<unsigned char>(in[i]);
    std::string piece;
    size_t adv = 1;
    switch (c) {
      case '"': piece = "\\\""; break;
      case '\\': piece = "\\\\"; break;
      case '\n': piece = "\\n"; break;
      case '\r': piece = "\\r"; break;
      case '\t': piece = "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", (unsigned) c);
          piece = buf;
        } else if (c < 0x80) {
          piece.assign(1, static_cast<char>(c));
        } else {
          size_t need = 1;
          if ((c & 0xE0) == 0xC0) need = 2;
          else if ((c & 0xF0) == 0xE0) need = 3;
          else if ((c & 0xF8) == 0xF0) need = 4;
          if (i + need > in.size()) need = 1;
          piece = in.substr(i, need);
          adv = need;
        }
    }
    if (out.size() + piece.size() > max_bytes) break;
    out += piece;
    i += adv;
  }
  return out;
}

}  // namespace panel_ui
