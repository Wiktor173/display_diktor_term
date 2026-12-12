# Панель «Микрофон» — P4 Kalendar

Прошивка ESPHome для панели **Guition JC8012P4A1C** (ESP32-P4, 10.1", 800×1280, тач GSL3670, кодек ES8311, Wi-Fi через ESP32-C6).
Реализует ТЗ-П4-КАЛЕНДАРЬ: часы, ближайшее событие и таймер, расписания календарей `calendar.microphone` и `calendar.dictor`, звуковые оповещения и настройки.

## Структура

```
p4-kalendar.yaml     входной файл: substitutions, wifi, packages
package.yaml         список пакетов
secrets.yaml         wifi/api (не коммитится)

device/
  board.yaml         плата: ESP32-P4, PSRAM, ESP32-C6, дисплей, тач, ES8311, RTC, АКБ
  device.yaml        ядро: esphome, logger, debug, api, ota
  audio.yaml         media_player «Announcer», звуковые файлы
  sensors.yaml       сенсоры, диагностика, сеть, привязки к HA
  settings.yaml      громкости и мелодии (микрофон/диктор), яркость

ui/
  lvgl.yaml          корневые настройки LVGL
  globals.yaml       глобальные переменные интерфейса
  main.yaml          вкладка «Главная»
  settings.yaml      вкладка «Настройки»
  dictor.yaml        вкладка «Диктор»
  diag.yaml          вкладка «Диагностика»
  tabbar.yaml        нижняя полоса вкладок
  banner.yaml        баннер и предупреждение об отсутствии HA
  tabs.yaml          переключение вкладок
  bindings.yaml      обновление виджетов из данных HA

logic/
  clock.yaml         часы, дата, таймер (1 с)
  diagnostics.yaml   вкладка диагностики (5 с)

audio/scripts.yaml   скрипты проигрывания звуков
assets/fonts.yaml    шрифты (кириллица, ₽)
theme/theme.yaml     цвета и общие стили LVGL
sounds/              wav-файлы оповещений
archive/             старые конфиги (не участвуют в сборке)
```

## Сборка и прошивка

```powershell
esphome config  p4-kalendar.yaml     # проверка конфигурации
esphome compile p4-kalendar.yaml     # сборка
esphome upload  p4-kalendar.yaml --device 192.168.3.37   # OTA
```

Прошивка по USB (порт платы — ESP32-P4 USB-Serial/JTAG):

```powershell
esphome upload p4-kalendar.yaml --device COM5
```

Логи идут в USB-порт: `esphome logs p4-kalendar.yaml --device COM5`.

## Прошивка ESP32-C6

Wi-Fi/Bluetooth панели обслуживает сопроцессор ESP32-C6 по SDIO, его прошивка должна
совпадать по мажорной версии с библиотекой ESP-Hosted, которую использует ESPHome.
Иначе в логе появляется `major version mismatch - OTA coprocessor from host`, и Wi-Fi
не поднимается.

Прошивка C6 встроена в образ (`update: platform: esp32_hosted` в `device/board.yaml`)
и обновляется по SDIO при загрузке — сеть для этого не нужна. При обновлении ESPHome
проверяйте соответствие версий в манифесте <https://esphome.github.io/esp-hosted-firmware/manifest/esp32c6.json>
и обновляйте `url` + `sha256` в `device/board.yaml` (sha256 — от скачанного `.bin`).

## Оповещения: API-действия для Home Assistant

| Действие | Что делает |
|---|---|
| `say_event_soon` | бип за минуту до события (громкость микрофона) |
| `say_dictor_soon` | бип за минуту до события (громкость диктора) |
| `say_event_start` | мелодия начала события календаря «Микрофон» |
| `say_dictor_start` | мелодия начала события календаря «Диктор» |
| `show_banner` | текстовый баннер сверху экрана (скрывается через 25 с) |

Громкость и мелодия задаются на вкладке «Настройки» отдельно для каждого
календаря (колонки «Микрофон» и «Диктор», у каждой кнопка «Прослушать»);
настройки хранятся в NVS и применяются сразу. HA-сторона оповещений
(календари, автоматизации, приоритеты при одновременном старте) лежит в
каталоге выше и версионируется отдельно — см. `../README.md`. Полный список
функционала проекта — `../features.md`.

## Соглашения

- Секреты — только в `secrets.yaml` (`!secret`), файл в `.gitignore`.
- Цвета — только в `theme/theme.yaml` (substitutions), повторяющиеся блоки — через `styles`.
- ID сущностей Home Assistant — в `substitutions` входного файла.
- Параметры платы — только в `device/board.yaml`; логика не знает о пинах.
- Версия прошивки — `substitutions.version`, она же уходит в `project.version`.
