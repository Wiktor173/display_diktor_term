#pragma once
// Очередь воспроизведения диктора (Ф-033): тонкий UI-слой панели.
//
// Очередь, плеер, повторы, ошибки и счётчики живут в Home Assistant
// (includes/display/dictor_play_panel.yaml). Панель только принимает
// JSON-атрибут events сенсора sensor.dictor_play_queue, показывает строки
// окна «Очередь сообщений» (ui/main.yaml), открывает описание и отправляет
// в HA событие удаления esphome.panel_admin_dictor_queue_delete.
//
// Формат элемента очереди (HA): {"id","s","f","d","p"} — идентификатор,
// краткий заголовок для списка, полный summary, описание, признак playing.
// Файл подключается через esphome: includes (device/device.yaml) и размещается
// после объявлений id (как ui/event_list.h) — id() в нём не используются.

#include <ArduinoJson.h>
#include <cstdint>
#include <string>

namespace airq {

// Глубина очереди (в HA — 5 строк).
static constexpr int QUEUE_MAX = 5;

struct Item {
  std::string id;            // идентификатор строки (для события удаления)
  std::string list_text;     // summary без ведущего «Диктор» для строки списка
  std::string full_summary;  // исходный summary для модалки
  std::string description;   // описание (модалка по тапу)
  bool playing = false;      // строка сейчас воспроизводится (индикация)
};

inline Item g_items[QUEUE_MAX];
inline int g_count = 0;
inline std::string g_last_payload;

// Очистка локальной копии очереди.
inline void clear() {
  g_count = 0;
  g_last_payload.clear();
}

}  // namespace airq
