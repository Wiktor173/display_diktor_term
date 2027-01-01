#pragma once
// Чистая логика событий (без LVGL и ESPHome) — Ф-056/Ф-058.
// Используется прошивкой (ui/event_list.h, logic/event_scheduler.h) и
// host-тестами esphome/tests/test_events.cpp (компилируются на ПК).
//
// Модель: события потока sensor.panel_admin_events ({"v":1,"events":[...]}),
// «настенные» секунды wall_ts = mktime() полей ISO (без сдвига пояса).

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <deque>
#include <string>
#include <unordered_set>
#include <vector>

namespace panel_ui {

static constexpr int LIST_COUNT = 3;
static constexpr int STREAM_VERSION = 1;

enum ListId : int {
  LIST_HOME = 0,
  LIST_MIC = 1,
  LIST_DICTOR = 2,
};

struct Event {
  std::string source;         // "m" — микрофон, "d" — диктор
  std::string uid;
  std::string recurrence_id;
  std::string summary;
  std::string start;          // ISO-строка начала (как пришла из HA)
  long wall_ts = 0;           // начало в «настенных» секундах (mktime полей ISO)
  uint64_t key = 0;           // хеш полного ключа (до обрезки строк, Ф-063)
  bool all_day = false;       // date-only «Весь день»: занимает рабочий день 09:00–23:00 (Ф-065)
};

// Ф-065: «Весь день» = рабочий день 09:00–23:00 локального времени.
// Момент старта такого события — 09:00 (wall_ts), конец — 23:00; в «ближайшее»
// и в звуковой планировщик all-day не попадает (см. event_scheduler.h).
static constexpr long ALL_DAY_START_S = 9L * 3600L;
static constexpr long ALL_DAY_END_S = 23L * 3600L;

// Признак date-only ISO («Весь день»): строка без времени ('T'/' ' после даты).
inline bool start_is_all_day(const std::string &iso) {
  return iso.size() < 16 || (iso[10] != 'T' && iso[10] != ' ');
}

// Статистика последнего принятого потока (для диагностики/тестов).
struct StreamStats {
  int version = 1;
  int accepted = 0;
  int skipped = 0;
  int duplicates = 0;
};

// Единая модель событий (все события потока, отсортированы по началу).
inline std::vector<Event> g_events;
inline std::unordered_set<uint64_t> g_keys;     // ключи event_key() добавленных событий
inline std::string g_last_payload;
inline long g_now = 0;            // «настенное» текущее время (сек), обновляет clock
inline int g_actual_s = 300;      // период актуальности списков (сек)
inline StreamStats g_stream;
inline size_t g_payload_bytes = 0;
inline size_t g_payload_max = 0;

// Время начала из ISO: "ЧЧ:ММ" после 'T' (или пробела), иначе «Весь день».
inline std::string time_from_iso(const std::string &iso) {
  if (iso.size() >= 16 && (iso[10] == 'T' || iso[10] == ' ')) return iso.substr(11, 5);
  auto t = iso.find('T');
  if (t != std::string::npos && iso.size() >= t + 6) return iso.substr(t + 1, 5);
  return "Весь день";
}

// Обрезка строки по байтам без разрыва многобайтового UTF-8 (Ф-063).
inline std::string utf8_truncate(const std::string &s, size_t max_bytes) {
  if (s.size() <= max_bytes) return s;
  size_t cut = max_bytes;
  // Если граница попала внутрь последовательности (continuation 10xxxxxx),
  // отступаем к её ведущему байту и этот символ не включаем.
  while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
  return s.substr(0, cut);
}

// Удалить HTML-теги вида <tag ...> / </tag> и раскрыть базовые сущности.
inline void replace_all(std::string &s, const std::string &from, const std::string &to) {
  if (from.empty()) return;
  for (size_t pos = 0; (pos = s.find(from, pos)) != std::string::npos; pos += to.size())
    s.replace(pos, from.size(), to);
}

// Очистка описания от HTML/экранированных переводов строк и лишних пробелов.
inline std::string clean_text(const std::string &raw) {
  std::string d = raw;
  for (size_t pos = 0; (pos = d.find("\\n", pos)) != std::string::npos;) d.replace(pos, 2, " ");
  for (size_t pos = 0; (pos = d.find("\\r", pos)) != std::string::npos;) d.replace(pos, 2, " ");
  for (char &c : d) {
    if (c == '\r' || c == '\n' || c == '\t') c = ' ';
  }
  // Теги: <буква ...> или </буква ...>; одиночный '<' без пары оставляем.
  std::string no_tags;
  no_tags.reserve(d.size());
  for (size_t i = 0; i < d.size();) {
    if (d[i] == '<') {
      size_t j = i + 1;
      if (j < d.size() && d[j] == '/') ++j;
      if (j < d.size() && ((d[j] >= 'a' && d[j] <= 'z') || (d[j] >= 'A' && d[j] <= 'Z'))) {
        size_t close = d.find('>', j);
        if (close != std::string::npos) {
          // <br> — перенос строки: не склеиваем соседние слова
          if (j + 1 < close &&
              (d[j] == 'b' || d[j] == 'B') && (d[j + 1] == 'r' || d[j + 1] == 'R'))
            no_tags += ' ';
          i = close + 1;
          continue;
        }
      }
    }
    no_tags += d[i++];
  }
  d.swap(no_tags);
  replace_all(d, "&nbsp;", " ");
  replace_all(d, "&lt;", "<");
  replace_all(d, "&gt;", ">");
  replace_all(d, "&quot;", "\"");
  replace_all(d, "&#39;", "'");
  replace_all(d, "&amp;", "&");
  std::string cleaned;
  bool previous_space = true;
  for (char c : d) {
    if (c == ' ') {
      if (!previous_space) cleaned += c;
      previous_space = true;
    } else {
      cleaned += c;
      previous_space = false;
    }
  }
  while (!cleaned.empty() && cleaned.back() == ' ') cleaned.pop_back();
  return cleaned;
}

inline bool is_url(const std::string &s) {
  return s.rfind("http://", 0) == 0 || s.rfind("https://", 0) == 0;
}

// ISO-начало → «настенные» секунды (те же поля, что и у текущего времени).
// Поддерживает "YYYY-MM-DDTHH:MM[:SS][Z|±HH:MM]" и "YYYY-MM-DD" (весь день).
// Часовой пояс не применяется: время считается «настенным», но хвост проверяется.
inline long iso_wall_ts(const std::string &iso) {
  auto two_digits = [&](size_t pos, int &out) -> bool {
    if (pos + 2 > iso.size()) return false;
    const char a = iso[pos], b = iso[pos + 1];
    if (a < '0' || a > '9' || b < '0' || b > '9') return false;
    out = (a - '0') * 10 + (b - '0');
    return true;
  };
  int y = 0, mo = 0, d = 0;
  size_t pos = 0;
  if (iso.size() < 10 || iso[4] != '-' || iso[7] != '-') return 0;
  if (pos + 4 > iso.size()) return 0;
  for (size_t i = 0; i < 4; ++i) {
    if (iso[i] < '0' || iso[i] > '9') return 0;
    y = y * 10 + (iso[i] - '0');
  }
  pos = 5;
  if (!two_digits(pos, mo)) return 0;
  pos = 8;
  if (!two_digits(pos, d)) return 0;
  pos = 10;
  int h = 0, mi = 0, se = 0;
  if (pos < iso.size()) {
    if (iso[pos] != 'T' && iso[pos] != ' ') return 0;
    ++pos;
    if (!two_digits(pos, h)) return 0;
    pos += 2;
    if (pos >= iso.size() || iso[pos] != ':') return 0;
    ++pos;
    if (!two_digits(pos, mi)) return 0;
    pos += 2;
    if (pos < iso.size() && iso[pos] == ':') {
      ++pos;
      if (!two_digits(pos, se)) return 0;
      pos += 2;
    }
    // Хвост: только пусто, Z или ±HH:MM (часовой пояс не сдвигает wall time).
    if (pos < iso.size()) {
      const char tail = iso[pos];
      if (tail == 'Z') {
        ++pos;
      } else if (tail == '+' || tail == '-') {
        ++pos;
        int tzh = 0, tzm = 0;
        if (!two_digits(pos, tzh)) return 0;
        pos += 2;
        if (pos >= iso.size() || iso[pos] != ':') return 0;
        ++pos;
        if (!two_digits(pos, tzm)) return 0;
        pos += 2;
        if (tzh > 23 || tzm > 59) return 0;
      } else {
        return 0;
      }
    }
    if (pos != iso.size()) return 0;
  } else {
    pos = iso.size();
  }
  if (pos != iso.size()) return 0;
  const bool leap = (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
  static const int days_in_month[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const int max_day = (mo == 2 && leap) ? 29 : days_in_month[mo >= 1 && mo <= 12 ? mo - 1 : 0];
  // Ф-064: диапазон wall_ts (long/mktime) ограничен 19.01.2038 — годы > 2037
  // отбрасываем на валидации (год-уровень: «2037-12-31» допустима).
  if (y < 2020 || y > 2037 || mo < 1 || mo > 12 || d < 1 || d > max_day || h < 0 || h > 23 ||
      mi < 0 || mi > 59 || se < 0 || se > 59)
    return 0;
  struct tm tmv = {};
  tmv.tm_year = y - 1900;
  tmv.tm_mon = mo - 1;
  tmv.tm_mday = d;
  tmv.tm_hour = h;
  tmv.tm_min = mi;
  tmv.tm_sec = se;
  return (long) mktime(&tmv);
}

// Текущее «настенное» время из полей ESPTime — та же база, что и iso_wall_ts.
inline long local_wall_ts(int year, int month, int day, int hour, int minute, int second) {
  struct tm tnv = {};
  tnv.tm_year = year - 1900;
  tnv.tm_mon = month - 1;
  tnv.tm_mday = day;
  tnv.tm_hour = hour;
  tnv.tm_min = minute;
  tnv.tm_sec = second;
  return (long) mktime(&tnv);
}

// 64-битный ключ события (FNV-1a) по полным полям ДО обрезки строк:
// src|uid|recurrence_id|start; без uid — src||start|summary.
inline uint64_t event_key(const Event &e) {
  uint64_t h = 1469598103934665603ULL;
  auto add = [&](const std::string &s) {
    for (unsigned char c : s) {
      h ^= c;
      h *= 1099511628211ULL;
    }
    h ^= 0xFF;
    h *= 1099511628211ULL;
  };
  add(e.source);
  add(e.uid);
  if (!e.uid.empty()) {
    add(e.recurrence_id);
    add(e.start);
  } else {
    add(e.start);
    add(e.summary);
  }
  return h;
}

// Версия контракта потока: отсутствующее поле (0) = 1; поддерживается только 1.
inline int normalize_stream_version(int raw) { return raw == 0 ? 1 : raw; }
inline bool stream_version_supported(int ver) { return ver == 1; }

inline void stream_reset(int version) {
  g_stream = StreamStats{};
  g_stream.version = version == 0 ? 1 : version;
}

inline void stream_note_payload(size_t bytes) {
  g_payload_bytes = bytes;
  if (bytes > g_payload_max) g_payload_max = bytes;
}

inline void model_clear() {
  g_events.clear();
  g_keys.clear();
}

// Добавить событие с валидацией: src ∈ {m,d}, непустые summary/st, st
// разбирается в wall_ts, дубликаты по event_key отбрасываются.
// Невалидные/дубли учитываются в g_stream (skipped/duplicates).
inline bool model_add_checked(const std::string &source, const std::string &uid,
                              const std::string &recurrence_id, const std::string &summary,
                              const std::string &start) {
  if (source != "m" && source != "d") {
    g_stream.skipped++;
    return false;
  }
  if (summary.empty() || start.empty()) {
    g_stream.skipped++;
    return false;
  }
  const long wall = iso_wall_ts(start);
  if (wall == 0) {
    g_stream.skipped++;
    return false;
  }
  Event e;
  e.source = source;
  e.uid = uid;
  e.recurrence_id = recurrence_id;
  e.summary = summary;
  e.start = start;
  e.wall_ts = wall;
  e.all_day = start_is_all_day(start);
  // Ф-065: «Весь день» занимает рабочий день — момент старта 09:00, не полночь.
  if (e.all_day) e.wall_ts = wall + ALL_DAY_START_S;
  // Ключ считаем до обрезки, чтобы длинные UID не давали ложных коллизий.
  e.key = event_key(e);
  // Обрезка длинных строк по границе UTF-8 (защита памяти/разметки).
  e.summary = utf8_truncate(e.summary, 512);
  e.start = utf8_truncate(e.start, 512);
  e.uid = utf8_truncate(e.uid, 64);
  e.recurrence_id = utf8_truncate(e.recurrence_id, 64);
  e.source = utf8_truncate(e.source, 64);
  if (!g_keys.insert(e.key).second) {
    g_stream.duplicates++;
    return false;
  }
  g_events.push_back(e);
  g_stream.accepted++;
  return true;
}

inline void model_sort() {
  std::stable_sort(g_events.begin(), g_events.end(),
                   [](const Event &a, const Event &b) { return a.wall_ts < b.wall_ts; });
}

inline const Event *event_at(int idx) {
  if (idx < 0 || idx >= (int) g_events.size()) return nullptr;
  return &g_events[idx];
}

// Первое событие источника src со стартом строго позже now (для баннеров).
inline int nearest_index(const char *src, long now) {
  for (int i = 0; i < (int) g_events.size(); i++) {
    const Event &e = g_events[i];
    if (e.source != src) continue;
    if (e.all_day) continue;   // Ф-065: «Весь день» не «ближайшее» событие
    if (now <= 0 || e.wall_ts > now) return i;
  }
  return -1;
}

// Видимость события в списке (Ф-065):
// - обычное: now < start + list_actual (при now <= 0 — все);
// - «Весь день» (wall_ts = 09:00): только в рабочем дне 09:00 <= now < 23:00.
inline bool event_visible(const Event &e, long now, int actual_s) {
  if (now > 0 && e.wall_ts > 0) {
    if (e.all_day)
      return now >= e.wall_ts && now < e.wall_ts + (ALL_DAY_END_S - ALL_DAY_START_S);
    if (now >= e.wall_ts + (long) actual_s) return false;
  }
  return true;
}

// Представление списка: LIST_HOME — все, LIST_MIC — src=m, LIST_DICTOR — src=d.
// filter_into переиспользует буфер вызывающего (без аллокации на каждом тике).
inline void filter_into(int list_id, long now, int actual_s, std::vector<int> &vis) {
  vis.clear();
  if (vis.capacity() < g_events.size()) vis.reserve(g_events.size());
  for (int i = 0; i < (int) g_events.size(); i++) {
    const Event &e = g_events[i];
    if (list_id == LIST_MIC && e.source != "m") continue;
    if (list_id == LIST_DICTOR && e.source != "d") continue;
    if (!event_visible(e, now, actual_s)) continue;
    vis.push_back(i);
  }
}

inline std::vector<int> filter_events(int list_id, long now, int actual_s) {
  std::vector<int> vis;
  filter_into(list_id, now, actual_s, vis);
  return vis;
}

// Текст баннера начала события (только «Микрофон»):
// title — названия через ", "; message — строки "Микрофон: <s>" (без префикса,
// если название уже начинается с «Микрофон»/«Перенос»); fallback-тексты.
struct BannerText {
  std::string title;
  std::string message;
};

inline BannerText build_banner_text(const std::vector<Event> &events) {
  BannerText out;
  for (const auto &e : events) {
    if (e.summary.empty()) continue;
    if (!out.title.empty()) {
      out.title += ", ";
      out.message += "\n\n";
    }
    out.title += e.summary;
    if (e.summary.rfind("Микрофон", 0) == 0 || e.summary.rfind("Перенос", 0) == 0)
      out.message += e.summary;
    else
      out.message += "Микрофон: " + e.summary;
  }
  if (out.title.empty()) out.title = "Начало мероприятия";
  if (out.message.empty()) out.message = "Начало события";
  return out;
}

// Выбор мелодии старта: приоритет микрофона, затем диктор.
enum MainAction : int {
  MAIN_NONE = 0,
  MAIN_MIC = 1,
  MAIN_DICTOR = 2,
};

inline int choose_main_action(const std::vector<Event> &due, bool mic_enabled, bool dictor_enabled) {
  bool has_mic = false, has_dictor = false;
  for (const auto &e : due) {
    if (e.source == "m") has_mic = true;
    else if (e.source == "d") has_dictor = true;
  }
  if (has_mic && mic_enabled) return MAIN_MIC;
  if (has_dictor && dictor_enabled) return MAIN_DICTOR;
  return MAIN_NONE;
}

}  // namespace panel_ui
