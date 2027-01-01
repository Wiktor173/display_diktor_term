#pragma once
// Ф-063: общая формула громкости DAC ES8311 (раньше дублировалась в
// device/audio.yaml и audio/scripts.yaml).
// Ф-064: общий итог уровней (громкость/яркость) — panel_audio::mix().

#include <cmath>

namespace panel_audio {

// Ф-064: итог = мастер × регулятор / 100; NaN мастера = 100 % (TZ §4.5);
// NaN регулятора: звук → 0 (тихо), яркость — ok=false (не применять).
inline float mix(float regulator, float master, bool *ok = nullptr) {
  if (std::isnan(regulator)) {
    if (ok) *ok = false;
    return 0.0f;
  }
  if (ok) *ok = true;
  const float m = std::isnan(master) ? 100.0f : master;
  float v = regulator * m / 10000.0f;
  if (v < 0.0f) v = 0.0f;
  if (v > 1.0f) v = 1.0f;
  return v;
}

inline float dac_volume(float x) {
  if (std::isnan(x)) x = 0.0f;
  if (x < 0.0f) x = 0.0f;
  if (x > 1.0f) x = 1.0f;
  const float db = x <= 0.0001f ? -96.0f : -48.0f * (1.0f - x) - 6.0f * x;
  float reg = (95.5f + db) / 95.5f;   // доля шкалы ES8311 (0x00…0xBF)
  if (reg < 0.0f) reg = 0.0f;
  if (reg > 1.0f) reg = 1.0f;
  return 0.75f * reg;                 // 0,75 = 0xBF = 0 дБ
}

}  // namespace panel_audio
