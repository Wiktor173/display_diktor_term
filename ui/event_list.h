#pragma once
// Общий механизм прокручиваемых списков событий (Главная / Микрофон / Диктор).
//
// Строки создаются один раз в LVGL (не пересоздаются при обновлении данных),
// клик по строке обрабатывается одним обработчиком на список через user_data.
// Данные строк — компактные: описание и прочие поля запрашиваются у HA по тапу.
//
// Файл подключается через esphome: includes (device/device.yaml) и размещается
// после объявлений id, поэтому может использовать lvgl-типы из esphome.h.

#include <lvgl.h>
#include <cstdint>
#include <functional>
#include <string>

namespace panel_ui {

static constexpr int LIST_COUNT = 3;
static constexpr int LIST_MAX_ROWS = 40;

enum ListId : int {
  LIST_HOME = 0,
  LIST_MIC = 1,
  LIST_DICTOR = 2,
};

struct RowData {
  std::string source;         // "m" — микрофон, "d" — диктор
  std::string uid;
  std::string recurrence_id;
  std::string summary;
  std::string start;          // ISO-строка начала
};

struct RowRef {
  int list_id;
  int row;
};

struct ListState {
  lv_obj_t *container = nullptr;
  lv_obj_t *rows[LIST_MAX_ROWS] = {};
  lv_obj_t *labels[LIST_MAX_ROWS] = {};
  RowData data[LIST_MAX_ROWS];
  std::string rendered[LIST_MAX_ROWS];
  std::string last_payload;

  int count = 0;
  int row_x = 4;
  int row_y0 = 6;
  int row_w = 760;
  int row_h = 64;
  int pitch = 70;
  int label_x = 12;
  int label_y = 12;
  int label_w = 736;
  int label_h = 40;

  bool built = false;
  // Вызывается при тапе по видимой строке (аргумент — индекс в списке).
  std::function<void(int)> on_click;
};

inline ListState g_lists[LIST_COUNT];
inline RowRef g_refs[LIST_COUNT][LIST_MAX_ROWS];

// Время начала из ISO: "ЧЧ:ММ" после 'T', иначе «Весь день».
inline std::string time_from_iso(const std::string &iso) {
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

inline void list_row_cb(lv_event_t *e) {
  auto *ref = static_cast<RowRef *>(lv_event_get_user_data(e));
  if (ref == nullptr) return;
  auto &L = g_lists[ref->list_id];
  if (ref->row >= 0 && ref->row < L.count && L.on_click) L.on_click(ref->row);
}

inline void list_clear(int list_id) {
  if (list_id < 0 || list_id >= LIST_COUNT) return;
  g_lists[list_id].count = 0;
}

inline void list_add(int list_id, const std::string &source, const std::string &uid,
                     const std::string &recurrence_id, const std::string &summary,
                     const std::string &start) {
  if (list_id < 0 || list_id >= LIST_COUNT) return;
  auto &L = g_lists[list_id];
  if (L.count >= LIST_MAX_ROWS) return;
  L.data[L.count] = {source, uid, recurrence_id, summary, start};
  L.count++;
}

// Показать/скрыть строки по актуальному count (вызывается после заполнения).
inline void list_finish(int list_id) {
  if (list_id < 0 || list_id >= LIST_COUNT) return;
  auto &L = g_lists[list_id];
  if (!L.built) return;
  for (int i = 0; i < LIST_MAX_ROWS; i++) {
    if (i >= L.count) {
      if (!lv_obj_is_hidden(L.rows[i])) lv_obj_set_hidden(L.rows[i], true);
      L.rendered[i].clear();
      continue;
    }
    const RowData &d = L.data[i];
    if (d.summary.empty()) {
      lv_obj_set_hidden(L.rows[i], true);
      L.rendered[i].clear();
      continue;
    }
    std::string text = time_from_iso(d.start) + "  " + d.summary;
    if (text != L.rendered[i]) {
      lv_label_set_text(L.labels[i], text.c_str());
      L.rendered[i] = text;
    }
    lv_obj_set_hidden(L.rows[i], false);
  }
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
  L.built = true;

  for (int i = 0; i < LIST_MAX_ROWS; i++) {
    lv_obj_t *row = lv_obj_create(container);
    lv_obj_remove_style_all(row);
    lv_obj_set_style_bg_opa(row, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(row, 14, LV_PART_MAIN);   // скругление видно только в pressed-подсветке
    lv_obj_set_scrollable(row, false);
    lv_obj_set_pos(row, row_x, row_y0 + i * pitch);
    lv_obj_set_size(row, row_w, row_h);
    lv_obj_set_clickable(row, true);
    lv_obj_set_gesture_bubble(row, true);
    lv_obj_set_hidden(row, true);
    // фидбек нажатия: мягкая тонировка фона (style_pressed, переключается темой)
    if (press_style != nullptr) lv_obj_add_style(row, press_style, LV_STATE_PRESSED);

    lv_obj_t *label = lv_label_create(row);
    lv_obj_add_style(label, text_style, LV_PART_MAIN);
    lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
    lv_obj_set_pos(label, label_x, label_y);
    lv_obj_set_size(label, label_w, label_h);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_label_set_text(label, "");

    L.rows[i] = row;
    L.labels[i] = label;
    g_refs[list_id][i] = {list_id, i};
    lv_obj_add_event_cb(row, list_row_cb, LV_EVENT_CLICKED, &g_refs[list_id][i]);
  }
  // Если данные пришли до создания строк — показать их сейчас.
  list_finish(list_id);
}

inline RowData *list_row(int list_id, int idx) {
  if (list_id < 0 || list_id >= LIST_COUNT) return nullptr;
  auto &L = g_lists[list_id];
  if (idx < 0 || idx >= L.count) return nullptr;
  return &L.data[idx];
}

}  // namespace panel_ui
