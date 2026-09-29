#pragma once
// Troll Bot — LovyanGFX device definition for the 128x128 face display.
//
// Default panel: 1.44" ST7735S TFT (128x128 inside a 132x132 frame memory).
// Build with -DTROLL_PANEL_SSD1351 for the 1.5" SSD1351 OLED (128x128, no offsets).
// Only face.cpp includes this header, so LovyanGFX stays out of every other module.
#include <LovyanGFX.hpp>
#include "config.h"

namespace troll {

class LGFX : public lgfx::LGFX_Device {
 public:
  LGFX() {
    {
      auto cfg = _bus_instance.config();
      cfg.spi_host    = SPI2_HOST;         // the S3 has SPI2/SPI3 free for peripherals
      cfg.spi_mode    = 0;
      cfg.freq_write  = kSpiHz;
      cfg.freq_read   = 16000000;          // unused: the panel is write-only (no MISO wired)
      cfg.spi_3wire   = true;              // MOSI only, DC on its own line
      cfg.use_lock    = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk    = PIN_TFT_SCK;
      cfg.pin_mosi    = PIN_TFT_MOSI;
      cfg.pin_miso    = -1;
      cfg.pin_dc      = PIN_TFT_DC;
      _bus_instance.config(cfg);
      _panel_instance.setBus(&_bus_instance);
    }
    {
      auto cfg = _panel_instance.config();
      cfg.pin_cs       = PIN_TFT_CS;
      cfg.pin_rst      = PIN_TFT_RST;
      cfg.pin_busy     = -1;
      cfg.panel_width  = TFT_W;
      cfg.panel_height = TFT_H;
#ifndef TROLL_PANEL_SSD1351
      // 1.44" ST7735S modules keep a 128x128 picture inside 132x132 frame memory.
      // The visible window offset differs between batches: most "green tab" 1.44" boards want
      // 2/1 (which becomes 2/3 when the picture is rotated 180°, since LovyanGFX mirrors the
      // offset against memory_height); some want 0/0. If you see a 2–3 px garbage stripe along
      // one edge, try offset_x/offset_y = 0/0 or 2/3 here.
      cfg.memory_width  = 132;
      cfg.memory_height = 132;
      cfg.offset_x      = 2;
      cfg.offset_y      = 1;
#else
      cfg.memory_width  = 128;
      cfg.memory_height = 128;
      cfg.offset_x      = 0;
      cfg.offset_y      = 0;
#endif
      cfg.offset_rotation = 0;
      cfg.readable        = false;         // nothing is ever read back from the panel
      cfg.invert          = false;         // some ST7735S batches need true (colours look negative)
      cfg.rgb_order       = false;         // set true if red and blue are swapped on your module
      cfg.dlen_16bit      = false;
      cfg.bus_shared      = false;         // the display is alone on this SPI bus
      _panel_instance.config(cfg);
    }
    setPanel(&_panel_instance);
  }

 private:
#ifndef TROLL_PANEL_SSD1351
  static constexpr uint32_t kSpiHz = TFT_SPI_HZ;
  lgfx::Panel_ST7735S _panel_instance;
#else
  // The SSD1351 controller tops out around 20 MHz; do not push the TFT clock into it.
  static constexpr uint32_t kSpiHz = (TFT_SPI_HZ < 20000000u) ? (uint32_t)TFT_SPI_HZ : 20000000u;
  lgfx::Panel_SSD1351 _panel_instance;
#endif
  lgfx::Bus_SPI _bus_instance;
};

}  // namespace troll
