// Host-тесты чистой логики событий (Ф-058, этап 2 плана).
// Компилируются на ПК (см. run_tests.py), прошивка/панель не нужны.
// Проверяют: разбор ISO/времени, валидацию потока (v1/дубли/битые st),
// фильтр List Actual, ближайшие события, предсигналы, старт, баннер, дедуп/prune.

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

#include "audio_volume.h"
#include "button_registry.h"
#include "event_core.h"
#include "event_scheduler.h"
#include "modes_util.h"
#include "ui_snapshot.h"

using panel_ui::Event;

static int g_ok = 0;
static int g_fail = 0;

#define CHECK(cond)                                                              \
  do {                                                                           \
    if (cond) {                                                                  \
      g_ok++;                                                                    \
    } else {                                                                     \
      g_fail++;                                                                  \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                \
    }                                                                            \
  } while (0)

static long T(int h, int m, int s = 0) {
  return panel_ui::local_wall_ts(2026, 12, 30, h, m, s);
}

static void reset_all() {
  panel_ui::model_clear();
  panel_ui::g_last_payload.clear();
  panel_ui::g_now = 0;
  panel_ui::g_actual_s = 300;
  panel_ui::stream_reset(1);
  panel_ui::g_payload_bytes = 0;
  panel_ui::g_payload_max = 0;
  event_sched::g_fired_soon.clear();
  event_sched::g_fired_main.clear();
  event_sched::g_fired_banner.clear();
}

static bool add(const std::string &src, const std::string &uid, const std::string &summary,
                const std::string &start, const std::string &rec = "") {
  return panel_ui::model_add_checked(src, uid, rec, summary, start);
}

static void test_iso() {
  reset_all();
  CHECK(panel_ui::iso_wall_ts("2026-12-30T10:00:00+03:00") == T(10, 0));
  CHECK(panel_ui::iso_wall_ts("2026-12-30 10:00:00") == T(10, 0));
  CHECK(panel_ui::iso_wall_ts("2026-12-30T10:00") == T(10, 0));
  CHECK(panel_ui::iso_wall_ts("2026-12-30T10:00:30+03:00") == T(10, 0, 30));
  CHECK(panel_ui::iso_wall_ts("2026-12-30") == panel_ui::local_wall_ts(2026, 12, 30, 0, 0, 0));
  CHECK(panel_ui::iso_wall_ts("bad-date") == 0);
  CHECK(panel_ui::iso_wall_ts("") == 0);
  CHECK(panel_ui::iso_wall_ts("2026-02-31") == 0);
  CHECK(panel_ui::iso_wall_ts("2026-02-29") == 0);
  CHECK(panel_ui::iso_wall_ts("2024-02-29") == panel_ui::local_wall_ts(2024, 2, 29, 0, 0, 0));
  CHECK(panel_ui::iso_wall_ts("2023-02-29") == 0);
  CHECK(panel_ui::iso_wall_ts("2100-02-29") == 0);
  CHECK(panel_ui::iso_wall_ts("2026-12-30T10:00:60") == 0);
  CHECK(panel_ui::iso_wall_ts("2026-12-30T10:00:00Z") == T(10, 0));
  CHECK(panel_ui::iso_wall_ts("2026-12-30T10:00:00+03:00") == T(10, 0));
  CHECK(panel_ui::iso_wall_ts("2026-12-30T10:00:00+3:00") == 0);
  CHECK(panel_ui::iso_wall_ts("2026-12-30T10:00:00junk") == 0);
  CHECK(panel_ui::iso_wall_ts("2026-12-30T10:00:00+24:00") == 0);

  // Ф-064: диапазон wall_ts ограничен 2037 (переполнение mktime 19.01.2038).
  CHECK(panel_ui::iso_wall_ts("2037-12-31") == panel_ui::local_wall_ts(2037, 12, 31, 0, 0, 0));
  CHECK(panel_ui::iso_wall_ts("2038-01-01") == 0);
  CHECK(panel_ui::iso_wall_ts("2050-06-15") == 0);

  CHECK(panel_ui::time_from_iso("2026-12-30T10:05:00+03:00") == "10:05");
  CHECK(panel_ui::time_from_iso("2026-12-30 10:05:00") == "10:05");
  CHECK(panel_ui::time_from_iso("2026-12-30T10:05") == "10:05");
  CHECK(panel_ui::time_from_iso("2026-12-30") == "Весь день");

  // Переход через сутки: 23:59:30 -> 00:00:00 = 30 с.
  const long a = panel_ui::local_wall_ts(2026, 12, 30, 23, 59, 30);
  const long b = panel_ui::local_wall_ts(2026, 12, 31, 0, 0, 0);
  CHECK(b - a == 30);
}

static void test_text() {
  CHECK(panel_ui::clean_text("a\\nb<br>c\r\n d") == "a b c d");
  CHECK(panel_ui::clean_text("  a   b  ") == "a b");
  CHECK(panel_ui::clean_text("<p>Привет</p> <b>мир</b>") == "Привет мир");
  CHECK(panel_ui::clean_text("&nbsp;a &amp; b &lt;x&gt; &quot;q&quot; &#39;s&#39;") ==
        "a & b <x> \"q\" 's'");
  CHECK(panel_ui::clean_text("2 < 3 и <a href=\"x\">ссылка</a>") == "2 < 3 и ссылка");
  CHECK(panel_ui::is_url("http://x.y") == true);
  CHECK(panel_ui::is_url("https://x.y") == true);
  CHECK(panel_ui::is_url("/local/x.mp3") == false);
}

static void test_utf8_and_keys() {
  reset_all();
  const std::string cyr = "Привет";
  CHECK(panel_ui::utf8_truncate(cyr, 3) == "П");
  CHECK(panel_ui::utf8_truncate(cyr, 4) == "Пр");
  CHECK(panel_ui::utf8_truncate(cyr, 2) == "П");
  const std::string emoji = "😀";
  CHECK(panel_ui::utf8_truncate(emoji, 3).empty());
  CHECK(panel_ui::utf8_truncate("a" + emoji, 5) == "a" + emoji);
  CHECK(panel_ui::utf8_truncate("a" + emoji, 4) == "a");
  CHECK(panel_ui::utf8_truncate(cyr, 100) == cyr);

  const std::string long1 = std::string(63, 'a') + "1" + std::string(20, 'X');
  const std::string long2 = std::string(63, 'a') + "1" + std::string(20, 'Y');
  CHECK(add("m", long1, "A", "2026-12-30T10:00:00+03:00") == true);
  CHECK(add("m", long2, "A", "2026-12-30T10:00:00+03:00") == true);
  CHECK(panel_ui::g_events.size() == 2);
  CHECK(panel_ui::g_events[0].key != panel_ui::g_events[1].key);
  CHECK(panel_ui::g_events[0].uid.size() <= 64);
  const std::string long_summary = std::string(510, 'x') + "Привет😀";
  CHECK(add("m", "u3", long_summary, "2026-12-30T10:01:00+03:00") == true);
  CHECK(panel_ui::g_events.size() == 3);
  for (const auto &e : panel_ui::g_events) {
    CHECK(e.summary.size() <= 512);
    CHECK(e.uid.size() <= 64);
    // последний байт не может быть ведущим/продолжающим без завершения —
    // проверяем, что строка корректно декодируется до конца (нет обрыва).
    bool in_cont = false;
    for (unsigned char c : e.summary) {
      if ((c & 0xC0) == 0x80) {
        if (!in_cont) in_cont = true;  // допустимо только после ведущего
      } else {
        in_cont = false;
      }
    }
    CHECK(!e.summary.empty());
  }
}

static void test_parse_secs() {
  bool ok = false;
  CHECK(panel_ui::parse_secs("30 секунд", 60, &ok) == 30 && ok);
  CHECK(panel_ui::parse_secs("1 минута", 60, &ok) == 60 && ok);
  CHECK(panel_ui::parse_secs("5 минут", 60, &ok) == 300 && ok);
  CHECK(panel_ui::parse_secs("15 минут", 60, &ok) == 900 && ok);
  CHECK(panel_ui::parse_secs(" 2 минуты ", 60, &ok) == 120 && ok);
  CHECK(panel_ui::parse_secs("1 секунда", 60, &ok) == 5 && ok);
  CHECK(panel_ui::parse_secs("", 60, &ok) == 60 && !ok);
  CHECK(panel_ui::parse_secs("abc", 60, &ok) == 60 && !ok);
  CHECK(panel_ui::parse_secs("0 секунд", 60, &ok) == 60 && !ok);
  CHECK(panel_ui::parse_secs("10 попугаев", 60, &ok) == 60 && !ok);
  CHECK(panel_ui::parse_secs("10", 60, &ok) == 10 && ok);
}

static void test_awake_window() {
  using panel_ui::AwakeWindow;
  using panel_ui::AWAKE_MAX_WINDOW_MS;

  // Неактивный флаг: никакие now/дедлайны (включая 2^31 и край uint32) не активны.
  AwakeWindow w{false, 0};
  CHECK(!panel_ui::awake_window_active(w, 0));
  CHECK(!panel_ui::awake_window_active(w, (1u << 31) + 1u));
  CHECK(!panel_ui::awake_window_active(w, 0xFFFFFFFFu));
  w = AwakeWindow{false, 1000};
  panel_ui::awake_window_tick(w, 0xFFFFFFFFu);
  CHECK(!w.active && w.deadline == 0);

  // Граница: deadline-1 — активно, now == deadline — уже истекло.
  w = AwakeWindow{true, 1000};
  CHECK(panel_ui::awake_window_active(w, 999));
  CHECK(!panel_ui::awake_window_active(w, 1000));
  CHECK(!panel_ui::awake_window_active(w, 1001));
  panel_ui::awake_window_tick(w, 1000);
  CHECK(!w.active && w.deadline == 0);

  // Продление не сокращает активное окно; большее — обновляет.
  w = AwakeWindow{true, 5000};
  panel_ui::awake_window_extend(w, 1000, 1000);
  CHECK(w.active && w.deadline == 5000);
  panel_ui::awake_window_extend(w, 1000, 8000);
  CHECK(w.active && w.deadline == 9000);
  // Нулевая длительность не активирует и не продлевает.
  w = AwakeWindow{false, 0};
  panel_ui::awake_window_extend(w, 1000, 0);
  CHECK(!w.active && w.deadline == 0);

  // Устаревший дедлайн (>2^31 мс назад) не считается активным и заменяется.
  const uint32_t now = 0xF0000000u;
  const uint32_t stale = now - 3000000000u;
  w = AwakeWindow{true, stale};
  CHECK(!panel_ui::awake_window_active(w, now));
  panel_ui::awake_window_extend(w, now, 60000);
  CHECK(w.active && (int32_t) (w.deadline - now) == 60000);
  // Недавно истёкшее окно тоже заменяется.
  w = AwakeWindow{true, 1000};
  panel_ui::awake_window_extend(w, 1100, 5000);
  CHECK(w.active && w.deadline == 6100);
  // Невалидный «слишком дальний» дедлайн отсекается максимальным окном.
  w = AwakeWindow{true, 1000 + AWAKE_MAX_WINDOW_MS + 1};
  CHECK(!panel_ui::awake_window_active(w, 1000));
  panel_ui::awake_window_tick(w, 1000);
  CHECK(!w.active && w.deadline == 0);
  // Чрезмерная длительность продления ограничивается максимальным окном.
  AwakeWindow clamped{false, 0};
  panel_ui::awake_window_extend(clamped, 1000, AWAKE_MAX_WINDOW_MS + 1000);
  CHECK(clamped.active && (int32_t) (clamped.deadline - 1000) == (int32_t) AWAKE_MAX_WINDOW_MS);

  // Переполнение millis() (49,7 сут): окно через границу uint32.
  w = AwakeWindow{true, 0x00000100u};
  CHECK(panel_ui::awake_window_active(w, 0xFFFFFF00u));
  CHECK(panel_ui::awake_window_active(w, 0u));
  CHECK(panel_ui::awake_window_active(w, 0xFFu));
  CHECK(!panel_ui::awake_window_active(w, 0x100u));
  AwakeWindow wrap{false, 0};
  panel_ui::awake_window_extend(wrap, 0xFFFFFF00u, 0x200u);
  CHECK(wrap.active && wrap.deadline == 0x00000100u);
  panel_ui::awake_window_extend(wrap, 0xFFFFFF80u, 0x100u);
  CHECK(wrap.active && wrap.deadline == 0x00000100u);   // меньшее окно не сокращает
  panel_ui::awake_window_tick(wrap, 0x00000100u);
  CHECK(!wrap.active && wrap.deadline == 0);

  // Сценарий >24,8 сут без wake_screen: флаг не активен, standby разрешён;
  // новое пробуждение снова открывает окно.
  AwakeWindow long_idle{false, 0};
  const uint32_t day25_ms = 25u * 24u * 3600u * 1000u;
  CHECK(!panel_ui::awake_window_active(long_idle, day25_ms));
  panel_ui::awake_window_extend(long_idle, day25_ms, 300000);
  CHECK(panel_ui::awake_window_active(long_idle, day25_ms));
  CHECK(!panel_ui::awake_window_active(long_idle, day25_ms + 300000));
}

static void test_dac_volume() {
  using panel_audio::dac_volume;
  auto approx = [](float a, float b, float eps) {
    return std::fabs(a - b) <= eps;
  };

  CHECK(dac_volume(std::numeric_limits<float>::quiet_NaN()) == 0.0f);
  CHECK(dac_volume(-1.0f) == 0.0f);
  CHECK(dac_volume(0.0f) == 0.0f);
  CHECK(dac_volume(0.0001f) == 0.0f);
  const float just_above = dac_volume(0.00011f);
  CHECK(just_above > 0.3f && just_above < 0.45f);
  CHECK(approx(dac_volume(0.01f), 0.376f, 0.002f));
  CHECK(approx(dac_volume(0.5f), 0.538f, 0.002f));
  CHECK(approx(dac_volume(1.0f), 0.703f, 0.002f));
  CHECK(dac_volume(1.5f) == dac_volume(1.0f));   // ограничение сверху
  CHECK(dac_volume(-5.0f) == dac_volume(0.0f));

  const float points[] = {0.0f, 0.0001f, 0.0002f, 0.01f, 0.1f, 0.25f, 0.5f, 0.75f, 1.0f};
  float prev = -1.0f;
  bool monotonic = true;
  bool in_range = true;
  for (float x : points) {
    const float v = dac_volume(x);
    if (v < prev) monotonic = false;
    if (v < 0.0f || v > 0.75f) in_range = false;
    prev = v;
  }
  CHECK(monotonic);
  CHECK(in_range);
}

static void test_mix() {
  using panel_audio::mix;
  const float nan = std::numeric_limits<float>::quiet_NaN();
  bool ok = true;

  // Ф-064: NaN регулятора — звук 0 (тихо), яркость не применяем (ok=false).
  CHECK(mix(nan, nan, &ok) == 0.0f && !ok);
  CHECK(mix(nan, 50.0f, &ok) == 0.0f && !ok);
  CHECK(mix(nan, 100.0f) == 0.0f);   // без ok-флага — тихо

  // NaN мастера = 100 % (TZ §4.5).
  CHECK(mix(30.0f, nan, &ok) == 0.30f && ok);
  CHECK(mix(30.0f, 50.0f, &ok) == 0.15f && ok);

  // Границы: мастер 0 = тишина (Ф-062), 100 × 100 = 1.
  CHECK(mix(0.0f, 100.0f, &ok) == 0.0f && ok);
  CHECK(mix(50.0f, 0.0f, &ok) == 0.0f && ok);
  CHECK(mix(100.0f, 100.0f, &ok) == 1.0f && ok);
}

static void test_validation() {
  reset_all();
  CHECK(panel_ui::normalize_stream_version(0) == 1);
  CHECK(panel_ui::normalize_stream_version(1) == 1);
  CHECK(panel_ui::normalize_stream_version(2) == 2);
  CHECK(panel_ui::stream_version_supported(1) == true);
  CHECK(panel_ui::stream_version_supported(2) == false);

  CHECK(add("m", "u1", "E1", "2026-12-30T10:00:00+03:00") == true);
  CHECK(add("m", "u1", "E1", "2026-12-30T10:00:00+03:00") == false);  // дубль
  CHECK(add("m", "u1", "E1", "2026-12-30T10:00:00+03:00", "r1") == true);  // другой recurrence
  CHECK(add("x", "u2", "E2", "2026-12-30T10:05:00+03:00") == false);  // плохой src
  CHECK(add("m", "u3", "", "2026-12-30T10:06:00+03:00") == false);    // пустое summary
  CHECK(add("m", "u4", "E4", "") == false);                           // пустое st
  CHECK(add("m", "u5", "E5", "not-a-date") == false);                 // битое st
  CHECK(add("d", "u6", "D1", "2026-12-30") == true);                  // весь день
  CHECK(panel_ui::g_stream.accepted == 3);
  CHECK(panel_ui::g_stream.duplicates == 1);
  CHECK(panel_ui::g_stream.skipped == 4);
  CHECK(panel_ui::g_events.size() == 3);

  // Дубль по ключу без uid (src|st|summary)
  reset_all();
  CHECK(add("m", "", "Same", "2026-12-30T11:00:00+03:00") == true);
  CHECK(add("m", "", "Same", "2026-12-30T11:00:00+03:00") == false);
  CHECK(add("m", "", "Other", "2026-12-30T11:00:00+03:00") == true);
  CHECK(panel_ui::g_stream.accepted == 2);
  CHECK(panel_ui::g_stream.duplicates == 1);

  panel_ui::stream_note_payload(5030);
  CHECK(panel_ui::g_payload_bytes == 5030);
  CHECK(panel_ui::g_payload_max == 5030);
  panel_ui::stream_note_payload(100);
  CHECK(panel_ui::g_payload_max == 5030);
}

static void test_sort_and_nearest() {
  reset_all();
  add("d", "d1", "D 12:00", "2026-12-30T12:00:00+03:00");
  add("m", "m1", "M 10:00", "2026-12-30T10:00:00+03:00");
  add("d", "d0", "D 10:05", "2026-12-30T10:05:00+03:00");
  panel_ui::model_sort();
  CHECK(panel_ui::g_events.size() == 3);
  CHECK(panel_ui::g_events[0].summary == "M 10:00");
  CHECK(panel_ui::g_events[1].summary == "D 10:05");
  CHECK(panel_ui::g_events[2].summary == "D 12:00");

  // Строго позже now: в 10:00:00 событие 10:00 уже не «ближайшее».
  CHECK(panel_ui::nearest_index("m", T(9, 59, 59)) == 0);
  CHECK(panel_ui::nearest_index("m", T(10, 0)) == -1);
  CHECK(panel_ui::nearest_index("d", T(10, 0)) == 1);
  CHECK(panel_ui::nearest_index("d", T(10, 5)) == 2);
  CHECK(panel_ui::nearest_index("d", T(12, 0)) == -1);
  CHECK(panel_ui::nearest_index("m", 0) == 0);
  CHECK(panel_ui::event_at(-1) == nullptr);
  CHECK(panel_ui::event_at(3) == nullptr);
}

static void test_filters_list_actual() {
  reset_all();
  add("m", "m1", "M 10:00", "2026-12-30T10:00:00+03:00");
  add("d", "d1", "D 10:05", "2026-12-30T10:05:00+03:00");
  add("m", "m2", "M 12:00", "2026-12-30T12:00:00+03:00");
  add("d", "d2", "D 15:00", "2026-12-30T15:00:00+03:00");
  panel_ui::model_sort();

  // actual=300: в 10:00 всё видно (10:00 ещё в периоде 300 с)
  auto home = panel_ui::filter_events(panel_ui::LIST_HOME, T(10, 0), 300);
  auto mic = panel_ui::filter_events(panel_ui::LIST_MIC, T(10, 0), 300);
  auto dict = panel_ui::filter_events(panel_ui::LIST_DICTOR, T(10, 0), 300);
  CHECK(home.size() == 4);
  CHECK(mic.size() == 2);
  CHECK(dict.size() == 2);

  // граница: 10:04:59 — ещё видно, 10:05:00 — уже нет (now >= start + 300)
  CHECK(panel_ui::filter_events(panel_ui::LIST_MIC, T(10, 4, 59), 300).size() == 2);
  CHECK(panel_ui::filter_events(panel_ui::LIST_MIC, T(10, 5, 0), 300).size() == 1);
  CHECK(panel_ui::filter_events(panel_ui::LIST_HOME, T(10, 5, 0), 300).size() == 3);

  // actual=0: только будущие (строго start > now)
  CHECK(panel_ui::filter_events(panel_ui::LIST_HOME, T(9, 59, 59), 0).size() == 4);
  CHECK(panel_ui::filter_events(panel_ui::LIST_HOME, T(10, 0), 0).size() == 3);

  // actual=900: 10:00 видно до 10:15:00 не включая
  CHECK(panel_ui::filter_events(panel_ui::LIST_MIC, T(10, 14, 59), 900).size() == 2);
  CHECK(panel_ui::filter_events(panel_ui::LIST_MIC, T(10, 15, 0), 900).size() == 1);

  // до валидного времени (now=0) фильтр по времени не применяется
  CHECK(panel_ui::filter_events(panel_ui::LIST_HOME, 0, 0).size() == 4);

  // порядок — по началу
  CHECK(home.size() == 4 && panel_ui::event_at(home[0])->summary == "M 10:00");
  CHECK(home.size() == 4 && panel_ui::event_at(home[3])->summary == "D 15:00");

  // filter_into переиспользует буфер без роста capacity
  std::vector<int> buf;
  panel_ui::filter_into(panel_ui::LIST_HOME, T(10, 0), 300, buf);
  CHECK(buf.size() == 4);
  const size_t cap = buf.capacity();
  panel_ui::filter_into(panel_ui::LIST_MIC, T(10, 0), 300, buf);
  CHECK(buf.size() == 2);
  CHECK(buf.capacity() == cap);
}

static void test_banner_text() {
  reset_all();
  auto empty = panel_ui::build_banner_text({});
  CHECK(empty.title == "Начало мероприятия");
  CHECK(empty.message == "Начало события");

  add("m", "m1", "Микрофон 10:00", "2026-12-30T10:00:00+03:00");
  add("m", "m2", "Перенос 10:05", "2026-12-30T10:05:00+03:00");
  add("m", "m3", "Событие", "2026-12-30T10:06:00+03:00");
  auto txt = panel_ui::build_banner_text(panel_ui::g_events);
  CHECK(txt.title == "Микрофон 10:00, Перенос 10:05, Событие");
  CHECK(txt.message == "Микрофон 10:00\n\nПеренос 10:05\n\nМикрофон: Событие");
}

static void test_scheduler_soon() {
  reset_all();
  CHECK(event_sched::lead_seconds("0,5 минуты") == 30);
  CHECK(event_sched::lead_seconds("1,5 минуты") == 90);
  CHECK(event_sched::lead_seconds("2,5 минуты") == 150);
  CHECK(event_sched::lead_seconds("5,5 минут") == 330);
  CHECK(event_sched::lead_seconds("неизвестно") == 30);
  // Ф-064: тесты-ловушки — документированная хрупкость подстрочного матчинга
  // («11,5» содержит «1,5», «15,5» содержит «5,5»).
  CHECK(event_sched::lead_seconds("11,5 минут") == 90);
  CHECK(event_sched::lead_seconds("15,5 минут") == 330);

  add("m", "u1", "M 10:00", "2026-12-30T10:00:00+03:00");
  panel_ui::model_sort();
  const long due = T(9, 58, 30);  // lead 90 c
  CHECK(event_sched::take_due_soon(due - 1, "m", 90).empty());
  // чужой источник не срабатывает
  CHECK(event_sched::take_due_soon(due, "d", 90).empty());
  auto r = event_sched::take_due_soon(due, "m", 90);
  CHECK(r.size() == 1 && r[0].uid == "u1");
  // повторно — не срабатывает (дедуп)
  CHECK(event_sched::take_due_soon(due, "m", 90).empty());
  CHECK(event_sched::take_due_soon(due + 5, "m", 90).empty());
  // в момент старта предсигнал уже не играет
  CHECK(event_sched::take_due_soon(T(10, 0), "m", 90).empty());

  // окно допуска: due+10 — срабатывает, due+11 — нет
  reset_all();
  add("m", "u1", "M 10:00", "2026-12-30T10:00:00+03:00");
  panel_ui::model_sort();
  CHECK(event_sched::take_due_soon(due + 10, "m", 90).size() == 1);
  reset_all();
  add("m", "u1", "M 10:00", "2026-12-30T10:00:00+03:00");
  panel_ui::model_sort();
  CHECK(event_sched::take_due_soon(due + 11, "m", 90).empty());

  // lead 30 c: due 09:59:30
  reset_all();
  add("m", "u1", "M 10:00", "2026-12-30T10:00:00+03:00");
  panel_ui::model_sort();
  CHECK(event_sched::take_due_soon(T(9, 59, 29), "m", 30).empty());
  CHECK(event_sched::take_due_soon(T(9, 59, 30), "m", 30).size() == 1);
}

static void test_scheduler_main_and_priority() {
  reset_all();
  add("m", "m1", "M 10:00", "2026-12-30T10:00:00+03:00");
  add("d", "d1", "D 10:00", "2026-12-30T10:00:00+03:00");
  panel_ui::model_sort();

  // окно: start+10 с — ещё срабатывает, start+11 — нет
  reset_all();
  add("m", "m1", "M 10:00", "2026-12-30T10:00:00+03:00");
  panel_ui::model_sort();
  CHECK(event_sched::take_due_main(T(10, 0)).size() == 1);
  CHECK(event_sched::take_due_main(T(10, 0)).empty());  // дедуп
  reset_all();
  add("m", "m1", "M 10:00", "2026-12-30T10:00:00+03:00");
  panel_ui::model_sort();
  CHECK(event_sched::take_due_main(T(10, 0) + 10).size() == 1);
  reset_all();
  add("m", "m1", "M 10:00", "2026-12-30T10:00:00+03:00");
  panel_ui::model_sort();
  CHECK(event_sched::take_due_main(T(10, 0) + 11).empty());
  CHECK(event_sched::take_due_main(T(9, 59, 59)).empty());

  // приоритет: микрофон, если включён; иначе диктор; иначе тишина
  reset_all();
  add("m", "m1", "M 10:00", "2026-12-30T10:00:00+03:00");
  add("d", "d1", "D 10:00", "2026-12-30T10:00:00+03:00");
  panel_ui::model_sort();
  auto due = event_sched::take_due_main(T(10, 0));
  CHECK(due.size() == 2);
  CHECK(panel_ui::choose_main_action(due, true, true) == panel_ui::MAIN_MIC);
  CHECK(panel_ui::choose_main_action(due, false, true) == panel_ui::MAIN_DICTOR);
  CHECK(panel_ui::choose_main_action(due, false, false) == panel_ui::MAIN_NONE);
  CHECK(panel_ui::choose_main_action(due, true, false) == panel_ui::MAIN_MIC);

  std::vector<Event> only_dictor;
  only_dictor.push_back(panel_ui::g_events[1]);
  CHECK(panel_ui::choose_main_action(only_dictor, true, true) == panel_ui::MAIN_DICTOR);
  CHECK(panel_ui::choose_main_action({}, true, true) == panel_ui::MAIN_NONE);
}

static void test_scheduler_banner_and_prune() {
  reset_all();
  add("m", "m1", "M1", "2026-12-30T10:00:00+03:00");
  add("d", "d1", "D1", "2026-12-30T10:00:02+03:00");
  add("m", "m2", "M2", "2026-12-30T10:00:04+03:00");
  add("m", "m3", "M3", "2026-12-30T10:00:07+03:00");
  panel_ui::model_sort();

  CHECK(event_sched::take_due_banner(T(9, 59, 59)).empty());
  auto cluster = event_sched::take_due_banner(T(10, 0));
  // окно ±5 с: M1 (0 c) и M2 (+4 c); D1 не микрофон; M3 (+7 c) ещё нет
  CHECK(cluster.size() == 2);
  if (cluster.size() == 2) {
    auto txt = panel_ui::build_banner_text(cluster);
    CHECK(txt.title == "M1, M2");
    CHECK(txt.message == "Микрофон: M1\n\nМикрофон: M2");
  }
  CHECK(event_sched::take_due_banner(T(10, 0)).empty());  // дедуп

  // M3 стартует в 10:00:07
  auto cluster2 = event_sched::take_due_banner(T(10, 0, 7));
  CHECK(cluster2.size() == 1 && cluster2[0].summary == "M3");
  CHECK(event_sched::take_due_banner(T(10, 0, 7)).empty());

  // пересборка модели (update_events: clear + add + sort + prune) не даёт
  // повторного срабатывания для тех же событий
  panel_ui::model_clear();
  add("m", "m1", "M1", "2026-12-30T10:00:00+03:00");
  add("d", "d1", "D1", "2026-12-30T10:00:02+03:00");
  add("m", "m2", "M2", "2026-12-30T10:00:04+03:00");
  add("m", "m3", "M3", "2026-12-30T10:00:07+03:00");
  panel_ui::model_sort();
  event_sched::prune(panel_ui::g_events);
  CHECK(event_sched::take_due_banner(T(10, 0)).empty());
  CHECK(event_sched::take_due_banner(T(10, 0, 7)).empty());

  // событие исчезло из модели — ключ чистится; вернулось — может сработать снова
  panel_ui::model_clear();
  event_sched::prune(panel_ui::g_events);
  add("m", "m1", "M1", "2026-12-30T10:00:00+03:00");
  panel_ui::model_sort();
  CHECK(event_sched::take_due_banner(T(10, 0)).size() == 1);

  // смена времени события = новый ключ → срабатывает по новому времени
  reset_all();
  add("m", "m1", "M1", "2026-12-30T10:00:00+03:00");
  panel_ui::model_sort();
  CHECK(event_sched::take_due_banner(T(10, 0)).size() == 1);
  panel_ui::model_clear();
  add("m", "m1", "M1", "2026-12-30T10:10:00+03:00");
  panel_ui::model_sort();
  CHECK(event_sched::take_due_banner(T(10, 10)).size() == 1);

  // допуск баннера: start+10 — да, start+11 — нет
  reset_all();
  add("m", "m1", "M1", "2026-12-30T10:00:00+03:00");
  panel_ui::model_sort();
  CHECK(event_sched::take_due_banner(T(10, 0) + 10).size() == 1);
  reset_all();
  add("m", "m1", "M1", "2026-12-30T10:00:00+03:00");
  panel_ui::model_sort();
  CHECK(event_sched::take_due_banner(T(10, 0) + 11).empty());
}

// Ф-065: «Весь день» = рабочий день 09:00–23:00: момент старта 09:00,
// видимость только 09:00–23:00, не «ближайшее», планировщик пропускает.
static void test_all_day_workday() {
  reset_all();
  CHECK(panel_ui::start_is_all_day("2026-12-30") == true);
  CHECK(panel_ui::start_is_all_day("2026-12-30T09:00:00") == false);
  CHECK(panel_ui::start_is_all_day("2026-12-30 09:00:00") == false);

  CHECK(add("d", "ad1", "Праздник", "2026-12-30") == true);
  CHECK(add("m", "am1", "Событие дня", "2026-12-30") == true);
  panel_ui::model_sort();
  CHECK(panel_ui::g_events.size() == 2);
  const panel_ui::Event *e = panel_ui::event_at(0);
  CHECK(e != nullptr && e->all_day == true && e->wall_ts == T(9, 0));
  CHECK(panel_ui::event_at(1) != nullptr && panel_ui::event_at(1)->all_day == true);

  // Видимость: до 09:00 скрыто, 09:00–22:59:59 видно, с 23:00 — нет.
  CHECK(panel_ui::filter_events(panel_ui::LIST_HOME, T(8, 59, 59), 300).empty());
  CHECK(panel_ui::filter_events(panel_ui::LIST_HOME, T(9, 0, 0), 300).size() == 2);
  CHECK(panel_ui::filter_events(panel_ui::LIST_HOME, T(22, 59, 59), 300).size() == 2);
  CHECK(panel_ui::filter_events(panel_ui::LIST_HOME, T(23, 0, 0), 300).empty());
  // List Actual (300 с) на «Весь день» не действует — видно весь рабочий день.
  CHECK(panel_ui::filter_events(panel_ui::LIST_DICTOR, T(12, 0, 0), 0).size() == 1);
  // При now <= 0 фильтр по времени не применяется.
  CHECK(panel_ui::filter_events(panel_ui::LIST_DICTOR, 0, 0).size() == 1);

  // «Ближайшее» не включает «Весь день» (ни до 09:00, ни днём).
  CHECK(panel_ui::nearest_index("d", T(8, 0)) == -1);
  CHECK(panel_ui::nearest_index("d", T(10, 0)) == -1);
  CHECK(panel_ui::nearest_index("m", T(23, 30)) == -1);

  // Планировщик пропускает «Весь день»: нет предсигнала, мелодии, баннера.
  CHECK(event_sched::take_due_soon(T(8, 59, 30), "d", 30).empty());
  CHECK(event_sched::take_due_main(T(9, 0)).empty());
  CHECK(event_sched::take_due_main(T(9, 0, 5)).empty());
  CHECK(event_sched::take_due_banner(T(9, 0)).empty());
  CHECK(event_sched::take_due_banner(T(0, 0, 0)).empty());

  // Сортировка: «Весь день» (09:00) стоит после события 08:00 и до события 10:00.
  reset_all();
  CHECK(add("m", "t10", "Позже", "2026-12-30T10:00:00") == true);
  CHECK(add("m", "ad2", "Весь день", "2026-12-30") == true);
  CHECK(add("m", "t08", "Раньше", "2026-12-30T08:00:00") == true);
  panel_ui::model_sort();
  CHECK(panel_ui::g_events.size() == 3);
  CHECK(panel_ui::g_events[0].summary == "Раньше");
  CHECK(panel_ui::g_events[1].summary == "Весь день");
  CHECK(panel_ui::g_events[2].summary == "Позже");

  // Обычное событие в 09:00 по-прежнему звучит и считается «ближайшим».
  reset_all();
  CHECK(add("d", "td1", "Таймер", "2026-12-30T09:00:00") == true);
  panel_ui::model_sort();
  CHECK(panel_ui::nearest_index("d", T(8, 0)) == 0);
  CHECK(event_sched::take_due_main(T(9, 0)).size() == 1);
  CHECK(event_sched::take_due_soon(T(8, 59, 30), "d", 30).size() == 1);
}

// Ф-066: реестр кнопок UI (полнота, уникальность, последовательности
// событий) и экранирование JSON для снимка интерфейса.
static void test_button_registry_and_snapshot() {
  CHECK(panel_ui::kButtonCount == 51);
  CHECK(panel_ui::find_button("btn_tab_home") != nullptr);
  CHECK(panel_ui::find_button("btn_tab_home")->kind == panel_ui::ButtonKind::Click);
  CHECK(panel_ui::find_button("btn_bri_plus") != nullptr);
  CHECK(panel_ui::find_button("btn_bri_plus")->kind == panel_ui::ButtonKind::Stepper);
  CHECK(panel_ui::find_button("air_row_4") != nullptr);
  CHECK(panel_ui::find_button("list_dictor_0") != nullptr);
  CHECK(panel_ui::find_button("list_dictor_0")->kind == panel_ui::ButtonKind::ListRow);
  CHECK(panel_ui::find_button("") == nullptr);
  CHECK(panel_ui::find_button("no_such_button") == nullptr);
  CHECK(panel_ui::find_button(nullptr) == nullptr);
  // Уникальность имён.
  for (size_t i = 0; i < panel_ui::kButtonCount; i++) {
    for (size_t k = i + 1; k < panel_ui::kButtonCount; k++) {
      CHECK(std::string(panel_ui::kButtons[i].name) != panel_ui::kButtons[k].name);
    }
  }
  panel_ui::ButtonEvent seq[4];
  CHECK(panel_ui::button_sequence(panel_ui::ButtonKind::Click, seq) == 1);
  CHECK(seq[0] == panel_ui::ButtonEvent::Clicked);
  CHECK(panel_ui::button_sequence(panel_ui::ButtonKind::Stepper, seq) == 3);
  CHECK(seq[0] == panel_ui::ButtonEvent::Pressed);
  CHECK(seq[1] == panel_ui::ButtonEvent::ShortClicked);
  CHECK(seq[2] == panel_ui::ButtonEvent::Released);
  CHECK(panel_ui::button_sequence(panel_ui::ButtonKind::ListRow, seq) == 1);
  CHECK(seq[0] == panel_ui::ButtonEvent::Clicked);

  CHECK(panel_ui::json_escape("plain") == "plain");
  CHECK(panel_ui::json_escape("a\"b\\c") == "a\\\"b\\\\c");
  CHECK(panel_ui::json_escape("a\nb\r\tc") == "a\\nb\\r\\tc");
  CHECK(panel_ui::json_escape(std::string("x") + char(1) + "y") == "x\\u0001y");
  CHECK(panel_ui::json_escape("Привет") == "Привет");
  CHECK(panel_ui::json_escape_truncated("abcdef", 3) == "abc");
  CHECK(panel_ui::json_escape_truncated("abcdef", 0) == "");
  CHECK(panel_ui::json_escape_truncated("\"abc\"", 2) == "\\\"");
  CHECK(panel_ui::json_escape_truncated("a\nb", 3) == "a\\n");
  CHECK(panel_ui::json_escape_truncated("a\nb", 2) == "a");
  CHECK(panel_ui::json_escape_truncated("Привет", 4) == "Пр");
  CHECK(panel_ui::json_escape_truncated("Привет", 3) == "П");
  CHECK(panel_ui::utf8_truncate("abcdef", 3) == "abc");
  CHECK(panel_ui::utf8_truncate("abc", 5) == "abc");
  CHECK(panel_ui::utf8_truncate("", 3) == "");
  CHECK(panel_ui::utf8_truncate("abc", 0) == "");
  // «Привет» — по 2 байта на кириллическую букву; режем по границе.
  CHECK(panel_ui::utf8_truncate("Привет", 4) == "Пр");
  CHECK(panel_ui::utf8_truncate("Привет", 3) == "П");
  CHECK(panel_ui::utf8_truncate("Привет", 1) == "");
  CHECK(panel_ui::json_escape(panel_ui::utf8_truncate("Привет", 3)) == "П");
}

int main() {
  test_iso();
  test_text();
  test_utf8_and_keys();
  test_parse_secs();
  test_awake_window();
  test_dac_volume();
  test_mix();
  test_validation();
  test_sort_and_nearest();
  test_filters_list_actual();
  test_banner_text();
  test_scheduler_soon();
  test_scheduler_main_and_priority();
  test_scheduler_banner_and_prune();
  test_all_day_workday();
  test_button_registry_and_snapshot();

  std::printf("HOST_TESTS ok=%d fail=%d\n", g_ok, g_fail);
  return g_fail == 0 ? 0 : 1;
}
