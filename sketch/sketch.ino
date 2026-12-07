// ESP32-2432S028 (two-USB CYD) - NORVI logo, arcade menu, Traffic Racer, Finnhub Markets + all tests
// Board: ESP32 Dev Module. Library: LovyanGFX. No User_Setup.h needed.
// Use a FAT32 formatted card (32 GB or smaller is safest).

#include <SPI.h>
#include <FS.h>
#include <SD.h>
#include <WiFi.h>
#include <time.h>
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "norvi_logo.h"

// ---- Enter your Wi-Fi details (2.4 GHz only) ----
const char* WIFI_SSID = "YOUR_WIFI_NAME";
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";

// ---- Free key from https://finnhub.io (Register > Dashboard) ----
const char* FINNHUB_KEY = "YOUR_FINNHUB_KEY";

const long GMT_OFFSET = 19800;            // Sri Lanka, UTC+5:30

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
    b.dma_channel = SPI_DMA_CH_AUTO;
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
SPIClass sdSPI(VSPI);                     // hardware SPI for the SD card

// ---- Pins ----
const int BACKLIGHT = 21, LDR = 34;
const int TP_CLK = 25, TP_MISO = 39, TP_MOSI = 32, TP_CS = 33, TP_IRQ = 36;
const int SD_SCK = 18, SD_MISO = 19, SD_MOSI = 23, SD_CS = 5;
const int ledPin[3] = {4, 16, 17};        // R, G, B (active LOW)

// ---- Touch calibration ----
const int X_MIN = 220, X_MAX = 3810;
const int Y_MIN = 270, Y_MAX = 3820;

const uint16_t BLACK = 0x0000, WHITE = 0xFFFF, YELLOW = 0xFFE0;
const uint16_t RED = 0xF800, GREEN = 0x07E0, BLUE = 0x001F;
const uint16_t NAVY = 0x000F, GREY = 0x7BEF;
const uint16_t PURPLE_BTN = 0x780F, TEAL_BTN = 0x03EF;

const uint16_t colour[3] = {RED, GREEN, BLUE};
const char* label[3] = {"RED", "GREEN", "BLUE"};
bool state[3] = {false, false, false};

enum Page { HOME, DRAW, SDPAGE, MENU };
Page page = HOME;
bool wasTouched = false;
unsigned long lastUpdate = 0;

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
#include "markets.h"

void drawLedButton(int i) {
  drawButton(10 + i * 103, 112, 94, 60, label[i], state[i] ? colour[i] : GREY);
}

void showStatus() {
  struct tm t;
  char timeText[16] = "--:--:--";
  char dateText[32] = "Waiting for time";
  if (getLocalTime(&t, 5)) {
    strftime(timeText, sizeof(timeText), "%H:%M:%S", &t);
    strftime(dateText, sizeof(dateText), "%a %d %b %Y", &t);
  }

  tft.setTextDatum(middle_center);
  tft.setTextPadding(320);
  tft.setFont(&fonts::Font4);
  tft.setTextColor(YELLOW, BLACK);
  tft.drawString(timeText, 160, 18);

  tft.setFont(&fonts::Font2);
  tft.setTextColor(WHITE, BLACK);
  tft.drawString(dateText, 160, 44);

  String wifi = "Wi-Fi: not connected";
  if (WiFi.status() == WL_CONNECTED) wifi = "Wi-Fi: " + WiFi.localIP().toString();
  tft.drawString(wifi.c_str(), 160, 64);

  int light = analogRead(LDR);
  String lightText = "Light raw: " + String(light) + "  (higher = darker)";
  tft.drawString(lightText.c_str(), 160, 90);
  Serial.printf("Time %s  Light %d  %s\n", timeText, light, wifi.c_str());
}

void showHome() {
  page = HOME;
  tft.fillScreen(BLACK);
  for (int i = 0; i < 3; i++) drawLedButton(i);
  drawButton(10, 184, 96, 48, "DRAW", NAVY);
  drawButton(112, 184, 96, 48, "SD", NAVY);
  drawButton(214, 184, 96, 48, "MENU", PURPLE_BTN);
  showStatus();
}

void showDrawPage() {
  page = DRAW;
  tft.fillScreen(BLACK);
  tft.setFont(&fonts::Font4);
  tft.setTextPadding(0);
  tft.setTextDatum(top_left);
  tft.setTextColor(YELLOW, BLACK);
  tft.drawString("Draw here", 10, 10);
  drawButton(220, 0, 100, 44, "BACK", NAVY);
}

// ---- SD card test ----
int sdLine = 0;

void sdPrint(const String &text, uint16_t c = WHITE) {
  tft.setFont(&fonts::Font2);
  tft.setTextPadding(0);
  tft.setTextDatum(top_left);
  tft.setTextColor(c, BLACK);
  tft.drawString(text.c_str(), 10, 52 + sdLine * 18);
  sdLine++;
  Serial.println(text);
}

void runSdTest() {
  SD.end();
  if (!SD.begin(SD_CS, sdSPI, 4000000) || SD.cardType() == CARD_NONE) {
    sdPrint("Card not found or not readable", RED);
    sdPrint("Insert a FAT32 card, tap BACK, retry");
    return;
  }

  uint8_t type = SD.cardType();
  const char* name = type == CARD_MMC ? "MMC" : type == CARD_SD ? "SDSC"
                   : type == CARD_SDHC ? "SDHC/SDXC" : "Unknown";
  sdPrint(String("Card type: ") + name, GREEN);
  sdPrint("Card size: " + String((uint32_t)(SD.cardSize() / (1024 * 1024))) + " MB");

  const String message = "CYD SD test " + String(millis());
  File f = SD.open("/cyd_test.txt", FILE_WRITE);
  if (!f) {
    sdPrint("Write: FAILED", RED);
    return;
  }
  f.println(message);
  f.close();
  sdPrint("Write: OK", GREEN);

  f = SD.open("/cyd_test.txt");
  String back = f ? f.readStringUntil('\n') : String("");
  if (f) f.close();
  back.trim();
  if (back == message) sdPrint("Read back: OK", GREEN);
  else sdPrint("Read back: FAILED", RED);

  sdPrint("Files on card:", YELLOW);
  File root = SD.open("/");
  int count = 0;
  while (count < 4) {
    File e = root.openNextFile();
    if (!e) break;
    String item = String("  ") + e.name();
    if (e.isDirectory()) item += "/";
    else item += "  (" + String((uint32_t)e.size()) + " bytes)";
    sdPrint(item);
    e.close();
    count++;
  }
  root.close();
}

void showSdPage() {
  page = SDPAGE;
  sdLine = 0;
  tft.fillScreen(BLACK);
  tft.setFont(&fonts::Font4);
  tft.setTextPadding(0);
  tft.setTextDatum(top_left);
  tft.setTextColor(YELLOW, BLACK);
  tft.drawString("SD card", 10, 10);
  drawButton(220, 0, 100, 44, "BACK", NAVY);
  runSdTest();
}

// ---- Main menu ----
void showMenu() {
  page = MENU;
  tft.fillScreen(BLACK);
  tft.setFont(&fonts::Font4);
  tft.setTextPadding(0);
  tft.setTextDatum(middle_center);
  tft.setTextColor(WHITE, BLACK);
  tft.drawString("NORVI ARCADE", 160, 30);
  tft.fillRect(60, 50, 100, 3, race::CYAN);
  tft.fillRect(160, 50, 100, 3, race::PURPLE);
  drawButton(40, 66, 240, 52, "TRAFFIC RACER", PURPLE_BTN);
  drawButton(40, 126, 240, 52, "MARKETS", 0x0320);
  drawButton(40, 186, 240, 46, "TOOLS", TEAL_BTN);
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
  Serial.begin(115200);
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

  sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  configTime(GMT_OFFSET, 0, "pool.ntp.org", "time.google.com");

  showSplash();                           // Wi-Fi connects meanwhile
  showMenu();
}

void loop() {
  int x = 0, y = 0;
  bool isTouched = readTouch(x, y);

  if (isTouched) {
    bool newTap = !wasTouched;
    bool onBack = x >= 220 && y < 44;

    if (page == MENU) {
      if (newTap && x >= 40 && x < 280) {
        if (y >= 66 && y < 118) {
          race::run();
          for (int i = 0; i < 3; i++) digitalWrite(ledPin[i], !state[i]);
          showMenu();
          isTouched = false;
        } else if (y >= 126 && y < 178) {
          mk::run();
          showMenu();
          isTouched = false;
        } else if (y >= 186 && y < 232) {
          showHome();
        }
      }
    } else if (page != HOME && newTap && onBack) {
      showHome();
    } else if (page == DRAW) {
      if (!(x >= 217 && y < 47)) tft.fillCircle(x, y, 3, GREEN);
    } else if (page == HOME && newTap) {
      if (y >= 112 && y < 172) {
        for (int i = 0; i < 3; i++) {
          int bx = 10 + i * 103;
          if (x >= bx && x < bx + 94) {
            state[i] = !state[i];
            digitalWrite(ledPin[i], !state[i]);
            drawLedButton(i);
          }
        }
      } else if (y >= 184) {
        if (x < 109) showDrawPage();
        else if (x < 211) showSdPage();
        else showMenu();
      }
    }
  }
  wasTouched = isTouched;

  if (page == HOME && millis() - lastUpdate >= 1000) {
    lastUpdate = millis();
    showStatus();
  }
  delay(15);
}
