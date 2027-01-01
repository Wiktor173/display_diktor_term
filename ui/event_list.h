#pragma once
// Общий механизм списков событий (Главная / Микрофон / Диктор) на единой
// локальной модели событий (Ф-056). Чистая модель/фильтры — logic/event_core.h
// (тот же код проверяется host-тестами); здесь — только LVGL-представление.
//
// Событие видно, пока now < start + list_actual (период актуальности задаётся
// настройкой set_list_actual, секунды). Строки LVGL создаются по мере
// надобности и переиспользуются (жёсткого лимита 40 нет).
//
// Файл подключается через esphome: includes (device/device.yaml) до объявлений
// id, поэтому использует только LVGL и стандартную библиотеку.

#include <lvgl.h>
#include <deque>
#include <functional>
#include <string>
#include <vector>
#include "event_core.h"

namespace panel_ui {

struct RowRef {
  int list_id;
  int row;
};

struct ListState {
  lv_obj_t *container = nullptr;
  // Строки создаются лениво (по количеству видимых событий) и переиспользуются.
  std::vector<lv_obj_t *> rows;
  std::vector<lv_obj_t *> labels;
  std::deque<RowRef> refs;        // адреса стабильны при росте (deque)
  std::vector<std::string> rendered;
  std::vector<int> visible;       // индексы g_events, отображаемые в списке
  std::vector<int> scratch;       // переиспользуемый буфер фильтра (Ф-063)

  int row_x = 4;
  int row_y0 = 6;
  int row_w = 760;
  int row_h = 64;
  int pitch = 70;
  int label_x = 12;
  int label_y = 12;
  int label_w = 736;
  int label_h = 40;

  lv_style_t *text_style = nullptr;
  const lv_font_t *font = nullptr;
  lv_style_t *press_style = nullptr;

  bool built = false;
  // Вызывается при тапе по видимой строке (аргумент — индекс строки).
  std::function<void(int)> on_click;
};

inline ListState g_lists[LIST_COUNT];

inline void list_row_cb(lv_event_t *e) {
  auto *ref = static_cast<RowRef *>(lv_event_get_user_data(e));
  if (ref == nullptr) return;
  auto &L = g_lists[ref->list_id];
  if (ref->row >= 0 && ref->row < (int) L.visible.size() && L.on_click) L.on_click(ref->row);
}

inline void list_create_row(ListState &L) {
  const int i = (int) L.rows.size();
  lv_obj_t *row = lv_obj_create(L.container);
  lv_obj_remove_style_all(row);
  lv_obj_set_style_bg_opa(row, 0, LV_PART_MAIN);
  lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
  lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
  lv_obj_set_style_radius(row, 14, LV_PART_MAIN);   // скругление видно только в pressed-подсветке
  lv_obj_set_scrollable(row, false);
  lv_obj_set_pos(row, L.row_x, L.row_y0 + i * L.pitch);
  lv_obj_set_size(row, L.row_w, L.row_h);
  lv_obj_set_clickable(row, true);
  lv_obj_set_gesture_bubble(row, true);
  lv_obj_set_hidden(row, true);
  // фидбек нажатия: мягкая тонировка фона (style_pressed, переключается темой)
  if (L.press_style != nullptr) lv_obj_add_style(row, L.press_style, LV_STATE_PRESSED);

  lv_obj_t *label = lv_label_create(row);
  if (L.text_style != nullptr) lv_obj_add_style(label, L.text_style, LV_PART_MAIN);
  if (L.font != nullptr) lv_obj_set_style_text_font(label, L.font, LV_PART_MAIN);
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
  lv_obj_set_pos(label, L.label_x, L.label_y);
  lv_obj_set_size(label, L.label_w, L.label_h);
  lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
  lv_label_set_text(label, "");

  L.rows.push_back(row);
  L.labels.push_back(label);
  L.rendered.emplace_back();
  L.refs.push_back(RowRef{static_cast<int>(&L - g_lists), i});
  lv_obj_add_event_cb(row, list_row_cb, LV_EVENT_CLICKED, &L.refs.back());
}

// Отрисовка списка по текущему visible: лишние строки скрываются, недостающие
// создаются; текст меняется только при отличии (дифф).
inline void list_render(int list_id) {
  if (list_id < 0 || list_id >= LIST_COUNT) return;
  auto &L = g_lists[list_id];
  if (!L.built) return;
  const int n = (int) L.visible.size();
  while ((int) L.rows.size() < n) list_create_row(L);
  for (int i = 0; i < (int) L.rows.size(); i++) {
    if (i >= n) {
      if (!lv_obj_is_hidden(L.rows[i])) lv_obj_set_hidden(L.rows[i], true);
      L.rendered[i].clear();
      continue;
    }
    const Event *d = event_at(L.visible[i]);
    if (d == nullptr) {
      if (!lv_obj_is_hidden(L.rows[i])) lv_obj_set_hidden(L.rows[i], true);
      L.rendered[i].clear();
      continue;
    }
    std::string text = time_from_iso(d->start) + "  " + d->summary;
    if (text != L.rendered[i]) {
      lv_label_set_text(L.labels[i], text.c_str());
      L.rendered[i] = text;
    }
    if (lv_obj_is_hidden(L.rows[i])) lv_obj_set_hidden(L.rows[i], false);
  }
}

inline void render_all() {
  for (int lid = 0; lid < LIST_COUNT; lid++) list_render(lid);
}

inline bool list_empty(int list_id) {
  if (list_id < 0 || list_id >= LIST_COUNT) return true;
  return g_lists[list_id].visible.empty();
}

// Пересобрать представления списков по модели (чистый фильтр filter_into,
// буферы переиспользуются между тиками — Ф-063). Возвращает true, если состав
// изменился.
inline bool rebuild_views(long now, int actual_s) {
  bool changed = false;
  for (int lid = 0; lid < LIST_COUNT; lid++) {
    auto &L = g_lists[lid];
    filter_into(lid, now, actual_s, L.scratch);
    if (L.scratch != L.visible) {
      L.visible.swap(L.scratch);
      changed = true;
    }
  }
  return changed;
}

// Применить текущие g_now/g_actual_s к спискам (перерисовать при изменениях).
// force=true — перерисовать даже без изменения состава (например, после init).
inline void apply(bool force = false) {
  const bool changed = rebuild_views(g_now, g_actual_s);
  if (changed || force) render_all();
}

inline void list_init(int list_id, lv_obj_t *container, lv_style_t *text_style,
                      const lv_font_t *font,
                      int row_x, int row_y0, int row_w, int row_h, int pitch,
                      int label_x, int label_y, int label_w, int label_h,
                      lv_style_t *press_style = nullptr) {
  if (list_id < 0 || list_id >= LIST_COUNT) return;
  ListState &L = g_lists[list_id];
  if (L.built) return;
  L.container = container;
  L.row_x = row_x;
  L.row_y0 = row_y0;
  L.row_w = row_w;
  L.row_h = row_h;
  L.pitch = pitch;
  L.label_x = label_x;
  L.label_y = label_y;
  L.label_w = label_w;
  L.label_h = label_h;
  L.text_style = text_style;
  L.font = font;
  L.press_style = press_style;
  L.built = true;
  // Если данные пришли до создания списка — показать их сейчас.
  list_render(list_id);
}

inline const Event *list_row(int list_id, int row) {
  if (list_id < 0 || list_id >= LIST_COUNT) return nullptr;
  auto &L = g_lists[list_id];
  if (row < 0 || row >= (int) L.visible.size()) return nullptr;
  return event_at(L.visible[row]);
}

}  // namespace panel_ui
