# Описание проблемы и решения: вспышки MIPI-DSI на ESP32-P4

Документ относится к локальному компоненту `panel_dma` и тестовой прошивке
`panel_admin_test` (Guition JC8012P4A1, ESP32-P4 rev3.2, дисплей 800×1280,
ESPHome 2026.12.2, ESP-IDF 6.1.1).

---

## 1. Симптом

- Во время работы панели весь экран кратковременно вспыхивает белым, чёрным
  или пустым и сразу возвращается к обычной картинке.
- Вспышки появляются примерно раз в 15–60 секунд, чаще при обновлении
  интерфейса (часы, списки, настройки, уведомления).
- На статичном экране без перерисовок вспышки не воспроизводятся.
- Перезагрузки ESP32 нет: в логе нет паник, `Store access fault`, рестартов;
  `alive` продолжает идти.

## 2. Что показала диагностика

| Версия | Что изменено | Результат |
|---|---|---|
| `0.2.0` | Полный набор компонентов + API | Вспышки есть |
| `0.3.0` | Удалён API, HA-время, HA-сенсоры и HA-события | Вспышки остались |
| `0.4.0` | Дополнительно отключены Wi-Fi, C6/`esp32_hosted`, captive_portal, OTA, обновление C6 | Вспышки остались |
| `0.5.0` | Заморожены все периодические обновления (часы, списки, режимы, диагностика, сенсоры) | Вспышек нет |
| `0.6.0` | Включены только обновления часов | Проверка перерисовки |
| `0.7.0` | Добавлен фикс DMA auto-reload + настройки дисплея/LVGL/esp-hosted | Лог: `panel DMA auto-reload enabled (channel 0)` |

Вывод диагностики: проблема не в API и не в сетевых компонентах. Её вызывает
обновление изображения/активность прошивки, приводящая к срыву сканирования
кадра MIPI-DSI.

## 3. Причина

На ESP32-P4 панель MIPI-DSI выводит изображение через канал **DW-GDMA**,
который непрерывно читает framebuffer из PSRAM.

Штатный драйвер ESP-IDF запускает следующий кадр из прерывания «конец кадра»
(`mipi_dsi_dma_trans_done_cb`). Между кадрами есть только вертикальное
гашение, около **0,6 мс** при pixel clock 70 МГц.

Если прерывание задерживается (cache write-back/`esp_cache_msync`, копирование
LVGL-буфера через DMA2D, PPA, PSRAM-трафик, длинная критическая секция), канал
DW-GDMA не успевает перезапуститься. На один кадр панель не получает данные и
показывает пустой/белый/чёрный/синий кадр — это и видно как вспышку.

Особенности:

- флаг underrun в DSI bridge при этом может не срабатывать, потому что DMA
  просто не был запрошен на следующий кадр;
- MCU при этом не перезагружается;
- в логе ошибок нет;
- на полностью статичном экране без перерисовок проблема не проявляется.

Похожее решение и подробное описание механизма есть в проекте
`MaxGramser/homeassistant_espscreen` (`screens-v0.4.122`):
`components/smart_display/glass_dsi_refresh.cpp`, `glass_dsi.cpp`,
`docs/CAMERA.md` (раздел «A frame's restart»).

## 4. Решение

Компонент переводит канал DW-GDMA панели в аппаратный режим **auto-reload**:
канал сам повторяет весь framebuffer в памяти, без прерывания между кадрами.

### Как работает компонент

1. **Перехват канала DMA**
   - linker-wrap `-Wl,--wrap=dw_gdma_new_channel`;
   - при создании канала с `config->dst.role == DW_GDMA_ROLE_PERIPH_DSI`
     сохраняется его handle.

2. **Перехват панели**
   - linker-wrap `-Wl,--wrap=esp_lcd_new_panel_dpi`;
   - сохраняются `esp_lcd_panel_handle_t`, ширина и высота панели из
     `panel_config->video_timing`.

3. **Однократный запуск**
   - `panel_dma::tick()` вызывается из YAML-интервала каждые 50 мс;
   - работает только один раз, когда панель и DMA-канал уже созданы;
   - получает framebuffer через
     `esp_lcd_dpi_panel_get_frame_buffer(panel, 1, &fb)`.

4. **Перевод канала в auto-reload**
   - проверяется, что канал настроен как link-list и размер блока
     соответствует размеру framebuffer;
   - учитывается возможное другое представление адреса на rev3:
     базовый адрес вычисляется через маску `0x0FFFFFFF`;
   - канал дожидается фазы 20–66 % кадра, отключается propagation
     прерываний;
   - в критической секции дожидается конца кадра;
   - выставляется `DW_GDMA_BLOCK_TRANSFER_RELOAD` для source и destination;
   - прописываются `SAR = base`, `DAR = MIPI_DSI_BRG_MEM_BASE`, сбрасываются
     маркеры, канал включается.

5. **Проверка**
   - через 50 мс проверяется, что канал включён и `SAR` меняется за 3 мс;
   - при успехе в лог пишется:
     `panel DMA auto-reload enabled (channel 0)`;
   - если переключение не удалось — пишется предупреждение и остаётся
     штатный механизм ESP-IDF;
   - если канал переключился, но не продолжил работу — выставляется флаг в
     `RTC_NOINIT` и выполняется `esp_restart()`, чтобы не оставить панель без
     изображения; после рестарта повторная попытка не выполняется.

После включения auto-reload поздние прерывания, cache write-back и DMA2D
больше не приводят к пропуску кадра.

### Ограничение PPA burst до 64 байт

Компонент также перехватывает `ppa_register_client`. Для каждого PPA-клиента
`ppa_client_config_t.data_burst_length` принудительно становится
`PPA_DATA_BURST_LENGTH_64`, если исходно было 0 (значение по умолчанию
ESP-IDF — 128 байт) или больше 64. Более короткие burst-транзакции PPA/DMA2D
оставляют панельному DW-GDMA доступ к PSRAM между сериями, снижая вероятность
реального underrun при повороте/копировании кадра (например, LVGL через PPA).
При первом срабатывании в лог пишется
`PPA burst capped to 64 bytes (was 128)`.

### Дополнительные настройки, применённые в тестовой прошивке

- `display`:
  ```yaml
  update_interval: never
  auto_clear_enabled: false
  ```
- `lvgl`:
  ```yaml
  buffer_size: 50%
  ```
- Параметры esp-hosted для P4 + C6:
  ```yaml
  CONFIG_ESP_HOSTED_USE_MEMPOOL: "n"
  CONFIG_ESP_HOSTED_DFLT_TASK_FROM_SPIRAM: "y"
  CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM: "y"
  CONFIG_FREERTOS_THREAD_LOCAL_STORAGE_POINTERS: "1"
  ```

## 5. Используемые инструменты и API

- **ESPHome 2026.12.2**, **ESP-IDF 6.1.1**.
- Команды ESPHome CLI:
  ```powershell
  python -m esphome config panel_admin_test.yaml
  python -m esphome compile panel_admin_test.yaml
  python -m esphome upload panel_admin_test.yaml --device COM14
  ```
- **Linker-wrap** через локальный ESPHome-компонент:
  ```python
  cg.add_build_flag("-Wl,--wrap=dw_gdma_new_channel")
  cg.add_build_flag("-Wl,--wrap=esp_lcd_new_panel_dpi")
  cg.add_build_flag("-Wl,--wrap=ppa_register_client")
  ```
- API ESP-IDF / FreeRTOS:
  - `dw_gdma_new_channel`, `dw_gdma_channel_get_id`;
  - `DW_GDMA`, `dw_gdma_ll_channel_*`;
  - `esp_lcd_new_panel_dpi`, `esp_lcd_dpi_panel_get_frame_buffer`;
  - `MIPI_DSI_BRG_MEM_BASE`, `DW_GDMA_BLOCK_TRANSFER_RELOAD`;
  - `ppa_register_client`, `ppa_client_config_t.data_burst_length`,
    `PPA_DATA_BURST_LENGTH_64`;
  - `esp_rom_delay_us`, `esp_timer_get_time`;
  - `portENTER_CRITICAL` / `portEXIT_CRITICAL`;
  - `RTC_NOINIT_ATTR`.
- Приватные заголовки IDF:
  - `<esp_private/dw_gdma.h>`;
  - `<hal/dw_gdma_ll.h>`;
  - `<soc/reg_base.h>`;
  - `<soc/dw_gdma_struct.h>` (через `dw_gdma_ll.h`);
  - `<driver/ppa.h>`.
- **PowerShell + .NET `System.IO.Ports.SerialPort`** на COM14, 115200, с
  импульсом RTS для сброса и съёмом лога загрузки.
- `git clone` референсного проекта
  `https://github.com/MaxGramser/homeassistant_espscreen` на теге
  `screens-v0.4.122`.

## 6. Состав компонента

```text
components/panel_dma/
├── __init__.py     # добавляет linker-wrap флаги (3 wrap)
├── panel_dma.h     # C++ фикс: DMA auto-reload + PPA burst 64
├── README.md       # краткая инструкция
└── SOLUTION.md     # этот файл
```

ESPHome автоматически включает `panel_dma.h` в сгенерированный `esphome.h`.
Не добавляйте его дополнительно в `esphome: includes:` — будет повторное
определение символов.

## 7. Использование в другом проекте

1. Скопируйте папку `panel_dma` в целевой проект:

   ```text
   your_project/components/panel_dma/
   ```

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

3. Рекомендуемые настройки дисплея и LVGL:

   ```yaml
   display:
     - platform: mipi_dsi
       model: JC8012P4A1-V2
       # ...
       update_interval: never
       auto_clear_enabled: false

   lvgl:
     buffer_size: 50%
   ```

4. После прошивки проверьте лог:

   ```text
   [I][panel_dma:...]: panel DMA auto-reload enabled (channel 0)
   ```

   Если в логе `not enabled (driver restart stays)` — фикс не применился,
   но остался штатный механизм. Если `restarting without it` — устройство
   выполнит рестарт и на следующем старте не будет повторять попытку.

## 8. Ограничения

- Только ESP32-P4 + `display: platform: mipi_dsi` + ESP-IDF с драйвером
  `dw_gdma`. Проверено на ESPHome 2026.12.2 / ESP-IDF 6.1.1; исходный код
  референса также используется на ESP-IDF 5.5.x.
- Используются приватные заголовки IDF и linker-wrap, поэтому при смене
  мажорной версии IDF код может потребовать адаптации.
- Не подключайте одновременно другой компонент, который делает `--wrap` для
  `dw_gdma_new_channel` или `esp_lcd_new_panel_dpi`.
- Фикс устраняет пропуск перезапуска кадра и дополнительно ограничивает PPA
  burst до 64 байт (нужен `esp_driver_ppa` в сборке; на ESP32-P4 с LVGL/PPA он
  обычно уже линкуется). Реальный underrun из-за перегрузки PSRAM (камера,
  тяжёлые DMA2D) всё равно стоит контролировать по логу/счётчику underrun.
- В момент переключения DMA один раз при старте возможна короткая пауза
  ~50–75 мс (в логе может быть предупреждение `interval took a long time`).
- Текущая версия тестовой прошивки: `0.7.0`, API удалён, сеть и остальные
  функции восстановлены. Рабочая панель и HA-конфиг не изменялись.
