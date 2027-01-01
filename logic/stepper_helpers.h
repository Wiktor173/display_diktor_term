#pragma once
// Ф-063: общий хелпер кнопок-степперов настроек (ui/settings.yaml).
// Убирает 18-кратное дублирование YAML и хранит dirty/таймер отдельно для
// каждого Number (раньше был один общий step_dirty на все степперы).

#include <cmath>
#include <cstdint>
#include <unordered_map>

#include <esphome/components/number/number.h>

namespace panel_ui {

struct StepperState {
  bool dirty = false;
  bool has_timer = false;
  uint32_t last_ms = 0;
};

inline std::unordered_map<esphome::number::Number *, StepperState> g_stepper_states;

inline void stepper_press(esphome::number::Number *n) {
  if (n == nullptr) return;
  g_stepper_states[n].has_timer = false;   // первый повтор после нажатия — без пропуска
}

inline void stepper_repeat(esphome::number::Number *n, int dir, uint32_t now) {
  if (n == nullptr) return;
  auto &st = g_stepper_states[n];
  if (st.has_timer && (uint32_t) (now - st.last_ms) < 500) return;
  st.has_timer = true;
  st.last_ms = now;
  if (std::isnan(n->state)) return;
  float step = n->traits.get_step();
  if (!(step > 0.0f)) step = 1.0f;
  float v = n->state + (float) dir * step;
  if (v > n->traits.get_max_value()) v = n->traits.get_max_value();
  if (v < n->traits.get_min_value()) v = n->traits.get_min_value();
  if (v != n->state) {
    n->publish_state(v);
    st.dirty = true;
  }
}

inline void stepper_commit(esphome::number::Number *n) {
  if (n == nullptr) return;
  auto it = g_stepper_states.find(n);
  if (it == g_stepper_states.end() || !it->second.dirty) return;
  n->make_call().set_value(n->state).perform();
  it->second.dirty = false;
}

}  // namespace panel_ui
