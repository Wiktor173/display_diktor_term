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
};

// Статистика последнего принятого потока (для диагностики/тестов).
struct StreamStats {
  int version = 1;
  int accepted = 0;
  int skipped = 0;
  int duplicates = 0;
};

// Единая модель событий (все события потока, отсортированы по началу).
inline std::vector<Event> g_events;
inline std::unordered_set<std::string> g_keys;   // ключи event_key() добавленных событий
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

// Очистка описания от HTML/экранированных переводов строк и лишних пробелов.
inline std::string clean_text(const std::string &raw) {
  std::string d = raw;
  for (size_t pos = 0; (pos = d.find("\\n", pos)) != std::string::npos;) d.replace(pos, 2, " ");
  for (size_t pos = 0; (pos = d.find("\\r", pos)) != std::string::npos;) d.replace(pos, 2, " ");
  for (size_t pos = 0; (pos = d.find("<br>", pos)) != std::string::npos;) d.replace(pos, 4, " ");
  for (size_t pos = 0; (pos = d.find("<br/>", pos)) != std::string::npos;) d.replace(pos, 5, " ");
  for (char &c : d) {
    if (c == '\r' || c == '\n' || c == '\t') c = ' ';
  }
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
// Поддерживает "YYYY-MM-DDTHH:MM[:SS][±TZ]" и "YYYY-MM-DD" (весь день).
inline long iso_wall_ts(const std::string &iso) {
  int y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0;
  int n = sscanf(iso.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &se);
  if (n < 5) n = sscanf(iso.c_str(), "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &se);
  if (n < 5) {
    n = sscanf(iso.c_str(), "%d-%d-%d", &y, &mo, &d);
    if (n != 3) return 0;
    h = 0; mi = 0; se = 0;
  } else if (n == 5) {
    se = 0;
  }
  // Валидация диапазонов: mktime нормализует 2026-13-45, такое отсекаем.
  if (y < 2020 || y > 2100 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 ||
      mi < 0 || mi > 59 || se < 0 || se > 60)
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

// Ключ события: src|uid|recurrence_id|start; без uid — src||start|summary.
inline std::string event_key(const Event &e) {
  if (!e.uid.empty()) return e.source + "|" + e.uid + "|" + e.recurrence_id + "|" + e.start;
  return e.source + "||" + e.start + "|" + e.summary;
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
  // Обрезка длинных строк (защита памяти/разметки от гигантских полей HA).
  if (e.summary.size() > 512) e.summary.resize(512);
  if (e.start.size() > 512) e.start.resize(512);
  if (e.uid.size() > 64) e.uid.resize(64);
  if (e.recurrence_id.size() > 64) e.recurrence_id.resize(64);
  if (e.source.size() > 64) e.source.resize(64);
  const std::string k = event_key(e);
  if (!g_keys.insert(k).second) {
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
    if (now <= 0 || e.wall_ts > now) return i;
  }
  return -1;
}

// Видимость события в списке: now < start + list_actual (при now <= 0 — все).
// События «весь день» (ISO без времени) актуальны до конца дня (start + 86400).
inline bool event_visible(const Event &e, long now, int actual_s) {
  if (now > 0 && e.wall_ts > 0) {
    const bool all_day = e.start.size() < 16 || (e.start[10] != 'T' && e.start[10] != ' ');
    const long ttl = all_day ? 86400L : (long) actual_s;
    if (now >= e.wall_ts + ttl) return false;
  }
  return true;
}

// Представление списка: LIST_HOME — все, LIST_MIC — src=m, LIST_DICTOR — src=d.
inline std::vector<int> filter_events(int list_id, long now, int actual_s) {
  std::vector<int> vis;
  vis.reserve(g_events.size());
  for (int i = 0; i < (int) g_events.size(); i++) {
    const Event &e = g_events[i];
    if (list_id == LIST_MIC && e.source != "m") continue;
    if (list_id == LIST_DICTOR && e.source != "d") continue;
    if (!event_visible(e, now, actual_s)) continue;
    vis.push_back(i);
  }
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
