#pragma once
// Локальный планировщик событий (Ф-056 шаг C): предсигналы, мелодии старта и
// баннер начала события по единой модели panel_ui::g_events (ui/event_list.h).
//
// Время — «настенные» секунды wall_ts (mktime полей ISO), как в logic/clock.yaml.
// Каждое событие обрабатывается один раз: 64-битный хеш-ключ event_key().
// События, у которых момент срабатывания уже прошёл более чем на TOLERANCE_S
// (панель была выключена / поток пришёл позже), не проигрываются.

#include <cstdint>
#include <deque>
#include <string>
#include <unordered_set>
#include <vector>
#include "event_core.h"

namespace event_sched {

static constexpr long TOLERANCE_S = 10;   // допуск опоздания тика/потока, с

inline std::deque<uint64_t> g_fired_soon;     // предсигналы
inline std::deque<uint64_t> g_fired_main;     // мелодии старта
inline std::deque<uint64_t> g_fired_banner;   // баннер начала события

inline uint64_t key_of(const panel_ui::Event &e) {
  return e.key;
}

inline bool has_key(const std::deque<uint64_t> &d, uint64_t k) {
  for (const auto &x : d) {
    if (x == k) return true;
  }
  return false;
}

inline void mark(std::deque<uint64_t> &d, uint64_t k) {
  if (!has_key(d, k)) d.push_back(k);
}

// Убрать из истории срабатываний ключи событий, которых больше нет в модели.
inline void prune(const std::vector<panel_ui::Event> &events) {
  std::unordered_set<uint64_t> alive;
  alive.reserve(events.size() * 2 + 1);
  for (const auto &e : events) alive.insert(key_of(e));
  auto prune_one = [&](std::deque<uint64_t> &d) {
    for (auto it = d.begin(); it != d.end();) {
      if (alive.find(*it) == alive.end()) it = d.erase(it);
      else ++it;
    }
  };
  prune_one(g_fired_soon);
  prune_one(g_fired_main);
  prune_one(g_fired_banner);
}

// Задержка предсигнала по строке select-а «Beep Time *».
// Ф-064: сопоставление текста опции предсигнала секундам — подстрочный матчинг
// («1,5»→90, «2,5»→150, «5,5»→330, иначе 30). Хрупко: «11,5» содержит «1,5»
// и даст 90, «15,5» содержит «5,5» и даст 330 (см. тесты-ловушки).
// При переименовании опций dd_soon_time_* в ui/settings.yaml — править эту
// функцию и тесты test_events.cpp в той же волне.
inline int lead_seconds(const std::string &opt) {
  if (opt.find("1,5") != std::string::npos) return 90;
  if (opt.find("2,5") != std::string::npos) return 150;
  if (opt.find("5,5") != std::string::npos) return 330;
  return 30;  // «0,5 минуты» / неизвестное значение
}

// Предсигнал: события источника src, у которых наступил момент start - lead
// (не раньше due и не позже due + TOLERANCE_S; само событие ещё не началось).
// Сработавшие помечаются сразу (даже если гейт/тумблер выключены) — как и
// прежние HA-триггеры, не отыгрывающие пропущенное позже.
inline std::vector<panel_ui::Event> take_due_soon(long now, const std::string &src, int lead_s) {
  std::vector<panel_ui::Event> out;
  if (now <= 0) return out;
  for (const auto &e : panel_ui::g_events) {
    if (e.source != src || e.all_day || e.wall_ts <= 0) continue;
    const uint64_t k = key_of(e);
    if (has_key(g_fired_soon, k)) continue;
    const long due = e.wall_ts - (long) lead_s;
    if (now < e.wall_ts && now >= due && now - due <= TOLERANCE_S) {
      mark(g_fired_soon, k);
      out.push_back(e);
    }
  }
  return out;
}

// Мелодия старта: события обоих календарей, у которых наступил старт
// (start <= now <= start + TOLERANCE_S). Сработавшие помечаются все.
// Ф-065: «Весь день» (all_day) не имеет момента старта — пропускается.
inline std::vector<panel_ui::Event> take_due_main(long now) {
  std::vector<panel_ui::Event> out;
  if (now <= 0) return out;
  for (const auto &e : panel_ui::g_events) {
    if ((e.source != "m" && e.source != "d") || e.all_day || e.wall_ts <= 0) continue;
    const uint64_t k = key_of(e);
    if (has_key(g_fired_main, k)) continue;
    if (now >= e.wall_ts && now - e.wall_ts <= TOLERANCE_S) {
      mark(g_fired_main, k);
      out.push_back(e);
    }
  }
  return out;
}

// Баннер начала события: только «Микрофон» (src=m). При наступлении старта
// возвращает все события микрофона в окне ±5 с вокруг старта сработавшего
// события (центр — его start, чтобы допуск TOLERANCE_S не терял событие при
// позднем тике) и помечает их сработавшими.
inline std::vector<panel_ui::Event> take_due_banner(long now) {
  std::vector<panel_ui::Event> out;
  if (now <= 0) return out;
  long center = 0;
  bool due = false;
  for (const auto &e : panel_ui::g_events) {
    if (e.source != "m" || e.all_day || e.wall_ts <= 0) continue;
    const uint64_t k = key_of(e);
    if (has_key(g_fired_banner, k)) continue;
    if (now >= e.wall_ts && now - e.wall_ts <= TOLERANCE_S) {
      center = e.wall_ts;
      due = true;
      break;
    }
  }
  if (!due) return out;
  for (const auto &e : panel_ui::g_events) {
    if (e.source != "m" || e.all_day || e.wall_ts <= 0) continue;
    const uint64_t k = key_of(e);
    if (has_key(g_fired_banner, k)) continue;
    const long diff = e.wall_ts - center;
    if (diff >= -5 && diff <= 5) {
      mark(g_fired_banner, k);
      out.push_back(e);
    }
  }
  return out;
}

}  // namespace event_sched
