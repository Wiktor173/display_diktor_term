"""Local ESPHome helper: MIPI-DSI panel DMA auto-reload fix for ESP32-P4.

Adds the linker wraps used by panel_dma.h. ESPHome automatically includes
panel_dma.h into the generated esphome.h, so the C++ is compiled there.
"""

import esphome.codegen as cg
import esphome.config_validation as cv

CODEOWNERS = ["@local"]
CONFIG_SCHEMA = cv.Schema({})


async def to_code(config):
    # Take over the DSI panel's DW-GDMA channel and the DPI panel handle.
    cg.add_build_flag("-Wl,--wrap=dw_gdma_new_channel")
    cg.add_build_flag("-Wl,--wrap=esp_lcd_new_panel_dpi")
    # Shorten PPA bursts so the panel DMA keeps its share of the PSRAM bus.
    cg.add_build_flag("-Wl,--wrap=ppa_register_client")
