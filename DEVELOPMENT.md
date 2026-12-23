# Разработка и сборка

Техническая документация прошивки [Panel Admin](README.md): структура конфигурации,
сборка, прошивка сопроцессора и соглашения по коду.

## Структура

```
panel-admin.yaml     входной файл: substitutions, wifi, packages
package.yaml         список пакетов
secrets.yaml         wifi/api (не коммитится)

device/
  board.yaml         плата: ESP32-P4, PSRAM, ESP32-C6, дисплей, тач, ES8311, RTC, АКБ
  device.yaml        ядро: esphome, logger, debug, api, ota
  audio.yaml         media_player «Announcer», звуковые файлы
  sensors.yaml       сенсоры, диагностика, сеть, привязки к HA
  settings.yaml      громкости и мелодии (микрофон/диктор), яркость

ui/
  lvgl.yaml          корневые настройки LVGL (портрет 800x1280, rotation 0/180)
  globals.yaml       глобальные переменные интерфейса
  main.yaml          вкладка «Главная»
  microphone.yaml    вкладка «Микрофон»
  dictor.yaml        вкладка «Диктор»
  settings.yaml      вкладка «Настройки» (подвкладки Звук/Экран/Диагностика)
  diag.yaml          подвкладка «Диагностика»
  service.yaml       вкладка «Сервис» (ТВ/Музыка)
  tabbar.yaml        нижняя полоса вкладок (5 иконок без подписей)
  banner.yaml        модалки, баннер и подтверждения
  tabs.yaml          переключение вкладок и подвкладок
  bindings.yaml      обновление виджетов из данных HA
  event_list.h       общий механизм строк списков событий

logic/
  clock.yaml         часы, дата, таймер (1 с)
  diagnostics.yaml   вкладка диагностики (5 с)
  air_queue.h        очередь сообщений эфира: данные и функции (Ф-031)
  air_queue.yaml     машина эфира: таймеры, запуск/остановка, окно очереди

audio/scripts.yaml   скрипты проигрывания звуков
assets/fonts.yaml    шрифты (кириллица, ₽)
assets/images.yaml   логотип (белый/чёрный варианты)
theme/theme.yaml     цвета и общие стили LVGL
sounds/              wav-файлы оповещений
archive/             старые конфиги (не участвуют в сборке)
```

## Сборка и прошивка

```powershell
esphome config  panel-admin.yaml     # проверка конфигурации
esphome compile panel-admin.yaml     # сборка
esphome upload  panel-admin.yaml --device 192.168.3.37   # OTA
```

Прошивка по USB (порт платы — ESP32-P4 USB-Serial/JTAG):

```powershell
esphome upload panel-admin.yaml --device COM5
```

Логи идут в USB-порт: `esphome logs panel-admin.yaml --device COM5`.

Не запускайте `compile` и `upload` параллельно: оба работают с одним каталогом
`.esphome/build/` и могут забрать состояние сборки друг друга.

### Требования к инструментам

- ESPHome — не старее `min_version` в `device/device.yaml` (сейчас 2026.12.0);
  по требованию пользователя всегда предпринимается попытка собрать на
  **последней доступной версии** ESPHome (текущая сборка — 2026.12.2),
  версия указывается в чате при сборке и прошивке.
- ESP-IDF — `framework.version` в `device/board.yaml` зафиксирован на 6.1.1.
  Там же `advanced.flash_chip: generic`: плата использует generic-драйвер
  флеша, явный выбор убирает предупреждение ESPHome `Set flash_chip: generic`
  при старте и лишние вендорские драйверы из сборки (экономия IRAM).

Если ESPHome установлен в окружении со встроенным Python (embeddable), который
игнорирует `PYTHONPATH` (так устроен toolchain в AutoClaw), сборка падает на проверке
ESP-IDF с `ModuleNotFoundError: idf_tools`. Лечится переменной окружения, указывающей
на обычный интерпретатор:

```powershell
setx PYTHONEXEPATH "C:\Program Files\Python313\python.exe"
```

## Прошивка ESP32-C6

Wi-Fi/Bluetooth панели обслуживает сопроцессор ESP32-C6 по SDIO, его прошивка должна
совпадать по мажорной версии с библиотекой ESP-Hosted, которую использует ESPHome.
Иначе в логе появляется `major version mismatch - OTA coprocessor from host`, и Wi-Fi
не поднимается.

Прошивка C6 встроена в образ (`update: platform: esp32_hosted` в `device/board.yaml`)
и обновляется по SDIO при загрузке — сеть для этого не нужна. При обновлении ESPHome
проверяйте соответствие версий в манифесте <https://esphome.github.io/esp-hosted-firmware/manifest/esp32c6.json>
и обновляйте `url` + `sha256` в `device/board.yaml` (sha256 — от скачанного `.bin`).

Версия, которая сейчас работает на сопроцессоре, видна на вкладке «Диагностика»
в строке `ESP32-C6 firmware`.

## Действия для Home Assistant

Вызываются из HA как `esphome.panel_admin_<действие>`; имена заданы в `api.actions`
(`device/device.yaml`).

| Действие | Что делает |
|---|---|
| `say_event_soon` | бип за минуту до события (громкость микрофона) |
| `say_dictor_soon` | бип за минуту до события (громкость диктора) |
| `say_event_start` | мелодия начала события календаря «Микрофон» |
| `say_dictor_start` | мелодия начала события календаря «Диктор» |
| `show_banner` | текстовый баннер сверху экрана (скрывается через 25 с) |
| `air_enqueue` | постановка события диктора в очередь эфира (Ф-031: `summary`, `description`, `location`, `start_epoch`, `end_epoch`; времена — epoch-секунды) |

Громкость и мелодия задаются на вкладке «Настройки» отдельно для каждого календаря
и хранятся в NVS. HA-сторона оповещений (календари, автоматизации, приоритеты при
одновременном старте) лежит в каталоге выше и версионируется отдельно.

## Соглашения

- Секреты — только в `secrets.yaml` (`!secret`), файл в `.gitignore`.
- Цвета — только в `theme/theme.yaml` (substitutions), повторяющиеся блоки — через `styles`.
- Геометрия интерфейса — substitutions в `panel-admin.yaml` (`screen_w`, `screen_h`,
  `tab_h`, `content_h`, `pad`, `col_w`); координаты в `ui/*.yaml` строятся от них.
- Отрисовка: без теней/блюра/градиентов на больших объектах и анимаций прозрачности
  (слой = полноэкранный blend); динамический текст ставится только при изменении
  (дифф); PNG-ассеты — в точном размере виджета (без масштабирования на лету);
  иконки — белые силуэты, цвет даёт `image_recolor` (стили `style_icon*`).
- ID сущностей Home Assistant — в `substitutions` входного файла.
- Новые сущности/автоматизации/действия/виджеты — имена (`entity_id`/`unique_id`, `id`/`alias` автоматизации) согласовываются с пользователем **до реализации** (TECH_DOC §1.2, TZ.md §4.9).
- Параметры платы — только в `device/board.yaml`; логика не знает о пинах.
- Версия прошивки — `substitutions.version`, она же уходит в `project.version`.
