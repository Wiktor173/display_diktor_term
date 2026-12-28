# panel_dma — обход срыва кадров MIPI-DSI на ESP32-P4

Локальный ESPHome-компонент для плат на ESP32-P4 с дисплеем `platform: mipi_dsi`.
Устраняет периодические вспышки «белым/чёрным/синим» на весь экран, возникающие
из-за пропущенного перезапуска DMA-сканирования панели.

Портировано из `MaxGramser/homeassistant_espscreen` (`screens-v0.4.122`):
`components/smart_display/glass_dsi_refresh.cpp` + `glass_dsi.cpp`
(см. `docs/CAMERA.md`, раздел «A frame's restart»).

## Как это работает

ESP-IDF запускает следующий кадр MIPI-DSI DMA по прерыванию конца кадра.
Вертикальный гашение (blanking) длится около 0.6 мс; если прерывание
задерживается (cache write-back, `esp_cache_msync`, DMA2D, длинная критическая
секция), канал не успевает перезапуститься, панель на кадр получает «нет
данных» и кратковременно вспыхивает. Счётчик underrun при этом молчит.

Компонент один раз переводит канал DW-GDMA панели в аппаратный режим
**auto-reload**: канал сам повторяет весь framebuffer в памяти, без прерывания
между кадрами. Прерывания канала отключаются, а адрес источника
пересчитывается с учётом возможного другого представления адреса на ревизии 3.

Дополнительно компонент ограничивает **PPA data burst до 64 байт** (по
умолчанию ESP-IDF использует 128): короткие burst-транзакции PPA/DMA2D
оставляют панельному DMA доступ к PSRAM между сериями и снижают вероятность
реального underrun при копировании/повороте кадра.

## Файлы

- `__init__.py` — добавляет linker-флаги
  `-Wl,--wrap=dw_gdma_new_channel`, `-Wl,--wrap=esp_lcd_new_panel_dpi` и
  `-Wl,--wrap=ppa_register_client`.
- `panel_dma.h` — перехват канала/панели, `panel_dma::tick()`,
  `panel_dma::hold_refresh()`, настройка DW-GDMA и ограничение PPA burst
  до 64 байт.

ESPHome автоматически включает `panel_dma.h` в сгенерированный `esphome.h`.
Не добавляйте этот заголовок ещё и в `esphome: includes:` — будет
повторное определение символов.

## Установка в другой проект

1. Скопируйте папку `panel_dma` из `standalone/components/panel_dma/`
   в `components/panel_dma/` целевого проекта.
2. Добавьте в YAML проекта:

```yaml
external_components:
  - source:
      type: local
      path: components
    components: [panel_dma]

panel_dma:

interval:
  - interval: 50ms
    then:
      - lambda: 'panel_dma::tick();'
```

3. Для стабильной работы дисплея рекомендуется (как в референсном проекте):

```yaml
display:
  - platform: mipi_dsi
    model: JC8012P4A1-V2
    # ...
    update_interval: never
    auto_clear_enabled: false

lvgl:
  buffer_size: 50%   # было 25% в тестовой прошивке
```

Для плат ESP32-P4 + ESP32-C6 также полезны настройки esp-hosted из
референса (в тестовой прошивке уже применены):

```yaml
esp32:
  framework:
    sdkconfig_options:
      CONFIG_ESP_HOSTED_USE_MEMPOOL: "n"
      CONFIG_ESP_HOSTED_DFLT_TASK_FROM_SPIRAM: "y"
      CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM: "y"
      CONFIG_FREERTOS_THREAD_LOCAL_STORAGE_POINTERS: "1"
```

## Проверка

После загрузки в логе должно быть:

```text
[I][panel_dma:...]: panel DMA auto-reload enabled (channel 0)
```

Если канал не удалось перевести в auto-reload, компонент пишет предупреждение
и оставляет штатный перезапуск ESP-IDF. Если канал переключился, но не
продолжает работать сам, выполняется `esp_restart()`, а флаг в RTC_NOINIT
не даёт повторять попытку до сброса питания.

При первом ограничении PPA burst в логе появляется:

```text
[I][panel_dma:...]: PPA burst capped to 64 bytes (was 128)
```

Это значит, что `--wrap=ppa_register_client` сработал и клиенту PPA
(например, LVGL/PPA) выставлен `PPA_DATA_BURST_LENGTH_64`.

## Ограничения и совместимость

- Только ESP32-P4 + `display: platform: mipi_dsi` (ESP-IDF с драйвером
  `dw_gdma`). Проверено на ESPHome 2026.12.2 / ESP-IDF 6.1.1; исходный код
  референса также работает на ESP-IDF 5.5.x.
- Используются приватные заголовки IDF (`esp_private/dw_gdma.h`,
  `hal/dw_gdma_ll.h`, `soc/reg_base.h`, `soc/dw_gdma_struct.h`) и linker-wrap,
  поэтому при смене мажорной версии IDF код может потребовать адаптации.
- Фиксирует пропуск перезапуска кадра и ограничивает PPA burst до 64 байт.
  Для этого компоненту нужен `esp_driver_ppa` в сборке (на ESP32-P4 с LVGL/PPA
  он обычно уже присутствует). Реальный underrun из-за перегрузки PSRAM
  (камера, тяжёлые DMA2D) всё равно стоит контролировать по логу/счётчику
  underrun.
- Если другой компонент уже делает `--wrap` для `dw_gdma_new_channel` или
  `esp_lcd_new_panel_dpi`, не подключайте этот компонент одновременно с ним.
- `tick()` запускается каждые 50 мс, но реально работает только первый раз,
  когда панель и её DMA-канал уже созданы. В момент переключения возможна
  короткая пауза (~50–75 мс) — это нормально и происходит один раз при старте.
