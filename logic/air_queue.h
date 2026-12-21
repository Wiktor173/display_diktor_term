#pragma once
// Очередь сообщений эфира (Ф-031): данные и чистые функции.
//
// Хранение очереди событий диктора (summary/description/location/start/end),
// дедупликация, дедлайны «периода актуальности», нормализация URL файла и
// поиск зоны по названию. Машина состояний воспроизведения (таймеры
// play_interval / bottom_music_clear, запуск/остановка) — logic/air_queue.yaml;
// окно «Очередь сообщений» — ui/main.yaml (отрисовка — air_queue_render),
// модалка описания — ui/banner.yaml.
//
// Файл подключается через esphome: includes (device/device.yaml) и размещается
// после объявлений id (как ui/event_list.h) — id() в нём не используются.
// Параметры времени (play_idle / play_interval / bottom_music_clear) приходят
// аргументами из logic/air_queue.yaml (substitutions → globals).

#include <cstdint>
#include <string>

namespace airq {

// Глубина очереди (substitution air_queue_depth = 5).
static constexpr int QUEUE_MAX = 5;

struct Item {
  std::string summary;       // название события (строка окна, ключ зоны)
  std::string description;   // описание (модалка по тапу)
  std::string location;      // URL файла (в эфир подаётся play_url())
  std::string end;           // ISO/epoch конца события — для логов
  uint32_t start_ts = 0;     // epoch начала события (дедлайн = +play_idle)
  bool issued = false;       // play_media отправлен, ожидаем воспроизведения
  bool playing = false;      // воспроизведение подтверждено (удаление заблокировано)
  bool no_file = false;      // пустой location — воспроизводить нечего
  uint32_t issue_ms = 0;     // millis последней команды (повтор через play_interval)
  uint8_t attempts = 0;      // сколько раз отдавалась команда play_media
};

inline Item g_items[QUEUE_MAX];
inline int g_count = 0;
inline bool g_locked = false;          // очистка и блокировка (bottom_music_clear)
// Таймеры стабильности состояний — от первого полученного значения,
// не от boot (подписки из HA приходят асинхронно).
inline bool g_have_music = false;      // состояние bottom_music_all получено
inline bool g_music_on = false;        // последнее состояние фоновой музыки
inline uint32_t g_music_since = 0;     // millis смены состояния музыки
inline bool g_have_player = false;     // состояние server_android получено
inline std::string g_player_state;     // последнее состояние плеера
inline uint32_t g_player_since = 0;    // millis смены состояния плеера

// Нормализация URL файла: в location — http://127.0.0.1:8123/local/... (адрес
// HA изнутри), плееру зоны он недоступен — путь /local/... дополняется адресом
// сервера из substitution ${ha_url} (как у прослушивания, Ф-019). Прочие URL
// (внешние) возвращаются как есть.
inline std::string play_url(const std::string &location, const std::string &ha_url) {
  size_t p = location.find("/local/");
  if (p != std::string::npos) return ha_url + location.substr(p);
  return location;
}

// Приведение к нижнему регистру: ASCII + кириллица UTF-8 (Ё→ё, А-Я→а-я).
inline std::string to_lower(const std::string &s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size();) {
    unsigned char c = (unsigned char) s[i];
    if (c < 0x80) {
      out += (char) ((c >= 'A' && c <= 'Z') ? c + 32 : c);
      i += 1;
    } else if (c == 0xD0 || c == 0xD1) {   // кириллица U+0400..U+04FF (2 байта)
      unsigned char c2 = (i + 1 < s.size()) ? (unsigned char) s[i + 1] : 0x80;
      uint16_t cp = (uint16_t) (((c & 0x1F) << 6) | (c2 & 0x3F));
      if (cp == 0x401) cp = 0x451;                       // Ё -> ё
      else if (cp >= 0x410 && cp <= 0x42F) cp += 0x20;   // А-Я -> а-я
      out += (char) (0xD0 | (cp >> 6));
      out += (char) (0x80 | (cp & 0x3F));
      i += 2;
    } else {
      out += (char) c;
      i += 1;
    }
  }
  return out;
}

// Поиск подстроки без учёта регистра (зона эфира по названию события).
inline bool contains_ci(const std::string &haystack, const std::string &needle) {
  if (needle.empty()) return true;
  return to_lower(haystack).find(to_lower(needle)) != std::string::npos;
}

// Дедуп: событие с тем же стартом и названием уже в очереди (защита от
// повторных триггеров и пересекающихся окон опроса календаря).
inline bool has(uint32_t start_ts, const std::string &summary) {
  for (int i = 0; i < g_count; i++)
    if (g_items[i].start_ts == start_ts && g_items[i].summary == summary) return true;
  return false;
}

// Добавление в конец; false — очередь полна (шестое событие пропускается).
inline bool add(const std::string &summary, const std::string &description,
                const std::string &location, uint32_t start_ts, const std::string &end) {
  if (g_count >= QUEUE_MAX) return false;
  Item &it = g_items[g_count++];
  it.summary = summary;
  it.description = description;
  it.location = location;
  it.end = end;
  it.start_ts = start_ts;
  it.issued = false;
  it.playing = false;
  it.no_file = location.empty();
  it.issue_ms = 0;
  it.attempts = 0;
  return true;
}

// Удаление по индексу со сдвигом (голова — 0).
inline void remove_at(int idx) {
  if (idx < 0 || idx >= g_count) return;
  for (int i = idx; i + 1 < g_count; i++) g_items[i] = g_items[i + 1];
  g_count--;
}

// Полная очистка очереди.
inline void clear() { g_count = 0; }

// Голова очереди (следующее в эфир) или nullptr.
inline Item *head() { return g_count > 0 ? &g_items[0] : nullptr; }

}  // namespace airq
