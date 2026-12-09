// ESP32-2432S028 (two-USB CYD) - NORVI logo + Traffic Racer game
// Board: ESP32 Dev Module. Library: LovyanGFX. No User_Setup.h needed.

#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "norvi_logo.h"

class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 panel;
  lgfx::Bus_SPI bus;
public:
  LGFX() {
    auto b = bus.config();
    b.spi_host = SPI2_HOST;               // HSPI
    b.spi_mode = 0;
    b.freq_write = 40000000;           // use 20000000 if the screen glitches
    b.freq_read = 10000000;
    b.dma_channel = 0;                    // DMA off: stops doubled images
    b.pin_sclk = 14;
    b.pin_mosi = 13;
    b.pin_miso = 12;
    b.pin_dc = 2;
    bus.config(b);
    panel.setBus(&bus);

    auto p = panel.config();
    p.pin_cs = 15;
    p.pin_rst = -1;
    p.pin_busy = -1;
    p.panel_width = 240;
    p.panel_height = 320;
    p.invert = false;                     // true if colours look negative
    p.rgb_order = false;                  // true if red and blue are swapped
    p.bus_shared = false;
    panel.config(p);
    setPanel(&panel);
  }
};

LGFX tft;

// ---- Pins ----
const int BACKLIGHT = 21;
const int TP_CLK = 25, TP_MISO = 39, TP_MOSI = 32, TP_CS = 33, TP_IRQ = 36;
const int ledPin[3] = {4, 16, 17};        // R, G, B (active LOW)

// ---- Touch calibration ----
const int X_MIN = 220, X_MAX = 3810;
const int Y_MIN = 270, Y_MAX = 3820;

const uint16_t BLACK = 0x0000, WHITE = 0xFFFF, YELLOW = 0xFFE0;
const uint16_t RED = 0xF800, GREEN = 0x07E0;
const uint16_t NAVY = 0x000F, PURPLE_BTN = 0x780F;

bool wasTouched = false;

// ---- Touch reader (XPT2046, software SPI) ----
int xptRead(uint8_t cmd) {
  for (int i = 7; i >= 0; i--) {
    digitalWrite(TP_MOSI, (cmd >> i) & 1);
    digitalWrite(TP_CLK, HIGH);
    delayMicroseconds(1);
    digitalWrite(TP_CLK, LOW);
    delayMicroseconds(1);
  }
  digitalWrite(TP_MOSI, LOW);
  uint16_t v = 0;
  for (int i = 0; i < 16; i++) {
    digitalWrite(TP_CLK, HIGH);
    delayMicroseconds(1);
    v = (v << 1) | digitalRead(TP_MISO);
    digitalWrite(TP_CLK, LOW);
    delayMicroseconds(1);
  }
  return v >> 3;
}

int median3(int a, int b, int c) {
  return max(min(a, b), min(max(a, b), c));
}

bool readTouch(int &x, int &y) {
  if (digitalRead(TP_IRQ) == HIGH) return false;
  digitalWrite(TP_CS, LOW);
  int z = xptRead(0xB1) + 4095 - xptRead(0xC1);
  xptRead(0x91);                          // discard first reading
  int rx[3], ry[3];
  for (int i = 0; i < 3; i++) {
    rx[i] = xptRead(0x91);
    ry[i] = xptRead(0xD1);
  }
  xptRead(0xD0);                          // power down, keep IRQ enabled
  digitalWrite(TP_CS, HIGH);
  if (z < 300) return false;

  x = constrain(map(median3(rx[0], rx[1], rx[2]), X_MIN, X_MAX, 0, 319), 0, 319);
  y = constrain(map(median3(ry[0], ry[1], ry[2]), Y_MIN, Y_MAX, 0, 239), 0, 239);
  return true;
}

// ---- Screens ----
void drawButton(int x, int y, int w, int h, const char* text, uint16_t bg) {
  tft.fillRoundRect(x, y, w, h, 8, bg);
  tft.setFont(&fonts::Font4);
  tft.setTextPadding(0);
  tft.setTextDatum(middle_center);
  tft.setTextColor(WHITE, bg);
  tft.drawString(text, x + w / 2, y + h / 2);
}

#include "traffic_game.h"

// ---- Main menu ----
void showMenu() {
  tft.fillScreen(BLACK);
  tft.setFont(&fonts::Font4);
  tft.setTextPadding(0);
  tft.setTextDatum(middle_center);
  tft.setTextColor(WHITE, BLACK);
  tft.drawString("NORVI ARCADE", 160, 30);
  tft.fillRect(60, 50, 100, 3, race::CYAN);
  tft.fillRect(160, 50, 100, 3, race::PURPLE);
  drawButton(40, 90, 240, 80, "TRAFFIC RACER", PURPLE_BTN);
  tft.setFont(&fonts::Font2);
  tft.setTextColor(WHITE, BLACK);
  tft.drawString("v3", 160, 220);
}

// ---- Start screen: show logo, then slide it out to the right ----
void showSplash() {
  const lgfx::rgb565_t* img = (const lgfx::rgb565_t*)norvi_logo;
  const int startX = (tft.width() - NORVI_LOGO_W) / 2;
  const int y = (tft.height() - NORVI_LOGO_H) / 2;
  const int STEP = 8;                     // bigger = faster slide

  tft.fillScreen(BLACK);
  tft.pushImage(startX, y, NORVI_LOGO_W, NORVI_LOGO_H, img);
  delay(2500);                            // logo display time

  for (int x = startX + STEP; x < tft.width() + STEP; x += STEP) {
    tft.startWrite();
    tft.fillRect(x - STEP, y, STEP, NORVI_LOGO_H, BLACK);   // erase trail
    tft.pushImage(x, y, NORVI_LOGO_W, NORVI_LOGO_H, img);
    tft.endWrite();
    delay(5);
  }
}

void setup() {
  for (int i = 0; i < 3; i++) {
    pinMode(ledPin[i], OUTPUT);
    digitalWrite(ledPin[i], HIGH);
  }

  tft.init();
  tft.setRotation(1);
  pinMode(BACKLIGHT, OUTPUT);
  digitalWrite(BACKLIGHT, HIGH);

  pinMode(TP_CS, OUTPUT);
  digitalWrite(TP_CS, HIGH);
  pinMode(TP_CLK, OUTPUT);
  digitalWrite(TP_CLK, LOW);
  pinMode(TP_MOSI, OUTPUT);
  pinMode(TP_MISO, INPUT);
  pinMode(TP_IRQ, INPUT);

  showSplash();
  showMenu();
}

void loop() {
  int x = 0, y = 0;
  bool isTouched = readTouch(x, y);

  if (isTouched && !wasTouched && x >= 40 && x < 280 && y >= 90 && y < 170) {
    race::run();
    showMenu();
    isTouched = false;
  }
  wasTouched = isTouched;
  delay(15);
}