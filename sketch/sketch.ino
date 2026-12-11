// ESP32-2432S028 (two-USB CYD) - Traffic Racer game (single file)
// Board: ESP32 Dev Module. Library: LovyanGFX. No User_Setup.h needed.

#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <Preferences.h>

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

// ================= TRAFFIC RACER GAME =================
// 4 lane touch game with F1 start lights

namespace race {

const int PANEL_W = 80;
const int LANE_W = 60, LANES = 4;
const int ROAD_W = LANE_W * LANES;      // 240 px, road runs from x = 80 to x = 320
const int STRIP_H = 40;                 // road is drawn in 6 full-width strips
const int PLAYER_W = 32, PLAYER_H = 48, PLAYER_Y = 184;
const int MAX_V = 8;

const uint16_t ROAD = 0x2945, LINE = 0xFFFF, EDGE = 0xFD20, PANEL = 0x0809;
const uint16_t CYAN = 0x07FF, PURPLE = 0xA81F, DARK = 0x18C3, GLASS = 0x5D1F;
const uint16_t ORANGE = 0xFD20, SILVER = 0xC618;

struct Vehicle { bool on; int lane; int type; float y; uint16_t body; };
struct Size { int w, h; };
const Size SIZES[3] = {{32, 46}, {38, 74}, {38, 86}};   // car, lorry, bus

Vehicle v[MAX_V];
LGFX_Sprite strip(&tft);
Preferences prefs;
int bestScore = 0, bestTime = 0;

void setLed(bool r, bool g, bool b) {
  digitalWrite(ledPin[0], !r);
  digitalWrite(ledPin[1], !g);
  digitalWrite(ledPin[2], !b);
}

// true only once for each new touch
bool tapped(int &x, int &y) {
  static bool was = false;
  static unsigned long last = 0;
  bool is = readTouch(x, y);
  bool fresh = is && !was && millis() - last > 90;
  if (fresh) last = millis();
  was = is;
  return fresh;
}

void waitRelease() {
  int x, y;
  unsigned long quiet = millis();
  while (millis() - quiet < 120) {
    if (readTouch(x, y)) quiet = millis();
    delay(10);
  }
}

void centreText(const char* s, int x, int y, const lgfx::IFont* font, uint16_t fg, uint16_t bg) {
  tft.setFont(font);
  tft.setTextPadding(0);
  tft.setTextDatum(middle_center);
  tft.setTextColor(fg, bg);
  tft.drawString(s, x, y);
}

// ---- F1 start lights ----
void drawLamp(int i, bool lit) {
  int x = 48 + i * 56;
  for (int row = 0; row < 2; row++) {
    int y = 92 + row * 44;
    tft.fillCircle(x, y, 18, lit ? RED : DARK);
    tft.drawCircle(x, y, 19, SILVER);
    if (lit) tft.fillCircle(x - 6, y - 6, 4, ORANGE);
  }
}

void startLights() {
  tft.fillScreen(BLACK);
  centreText("GET READY", 160, 28, &fonts::Font4, WHITE, BLACK);
  for (int i = 0; i < 5; i++) {
    tft.fillRoundRect(23 + i * 56, 66, 50, 96, 8, BLACK);
    tft.drawRoundRect(23 + i * 56, 66, 50, 96, 8, SILVER);
    drawLamp(i, false);
  }
  centreText("Tap LEFT or RIGHT to change lane", 160, 200, &fonts::Font2, CYAN, BLACK);
  delay(900);
  for (int i = 0; i < 5; i++) {
    drawLamp(i, true);
    setLed(true, false, false);
    delay(150);
    setLed(false, false, false);
    delay(750);
  }
  delay(random(500, 2500));               // random hold, like real F1
  for (int i = 0; i < 5; i++) drawLamp(i, false);
  setLed(false, true, false);
  tft.fillRect(0, 10, 320, 40, BLACK);
  centreText("LIGHTS OUT!  GO!", 160, 28, &fonts::Font4, GREEN, BLACK);
  delay(650);
  setLed(false, false, false);
}

// ---- Left panel ----
void panelBlock(int y, const char* title, uint16_t c) {
  centreText(title, 39, y, &fonts::Font2, c, PANEL);
}

void panelValue(int y, const String &s) {
  tft.setFont(&fonts::Font4);
  tft.setTextDatum(middle_center);
  tft.setTextPadding(74);
  tft.setTextColor(WHITE, PANEL);
  tft.drawString(s.c_str(), 39, y);
  tft.setTextPadding(0);
}

void drawPanel() {
  tft.fillRect(0, 0, PANEL_W, 240, PANEL);
  tft.drawFastVLine(PANEL_W - 2, 0, 240, PURPLE);
  tft.drawFastVLine(PANEL_W - 1, 0, 240, CYAN);
  panelBlock(10, "SCORE", CYAN);
  panelBlock(58, "BEST", PURPLE);
  panelBlock(106, "TIME s", CYAN);
  panelBlock(154, "BEST s", PURPLE);
  panelValue(78, String(bestScore));
  panelValue(174, String(bestTime));
  tft.fillRoundRect(8, 200, 62, 32, 6, RED);
  centreText("EXIT", 39, 216, &fonts::Font2, WHITE, RED);
}

// ---- Vehicles (drawn into the road strip; x is road-relative, y is strip-relative) ----
void wheels(int x, int y, int w, int h) {
  strip.fillRect(x - 3, y + 6, 4, 11, BLACK);
  strip.fillRect(x + w - 1, y + 6, 4, 11, BLACK);
  strip.fillRect(x - 3, y + h - 17, 4, 11, BLACK);
  strip.fillRect(x + w - 1, y + h - 17, 4, 11, BLACK);
}

void drawPlayer(int x, int y) {
  wheels(x, y, PLAYER_W, PLAYER_H);
  strip.fillRoundRect(x, y, PLAYER_W, PLAYER_H, 10, CYAN);
  strip.fillRect(x + 13, y + 2, 6, PLAYER_H - 4, PURPLE);
  strip.fillRoundRect(x + 5, y + 13, 22, 11, 3, DARK);
  strip.fillRoundRect(x + 6, y + 33, 20, 7, 2, DARK);
  strip.fillRect(x + 4, y + 1, 6, 3, YELLOW);
  strip.fillRect(x + 22, y + 1, 6, 3, YELLOW);
  strip.fillRect(x - 1, y + PLAYER_H - 3, PLAYER_W + 2, 4, PURPLE);
}

// Oncoming traffic faces down the screen
void drawVehicle(const Vehicle &o, int x, int y) {
  int w = SIZES[o.type].w, h = SIZES[o.type].h;
  wheels(x, y, w, h);
  if (o.type == 0) {                      // car
    strip.fillRoundRect(x, y, w, h, 9, o.body);
    strip.fillRoundRect(x + 4, y + 9, w - 8, 7, 2, DARK);
    strip.fillRoundRect(x + 4, y + 24, w - 8, 11, 3, GLASS);
  } else if (o.type == 1) {               // lorry: cargo box + cab
    strip.fillRect(x, y, w, h - 24, SILVER);
    for (int i = 8; i < h - 28; i += 10) strip.drawFastHLine(x + 3, y + i, w - 6, DARK);
    strip.fillRect(x + 14, y + h - 24, 10, 4, DARK);
    strip.fillRoundRect(x + 1, y + h - 20, w - 2, 20, 5, o.body);
    strip.fillRect(x + 5, y + h - 12, w - 10, 6, GLASS);
  } else {                                // bus
    strip.fillRoundRect(x, y, w, h, 6, o.body);
    strip.fillRect(x + 6, y + 8, w - 12, h - 28, WHITE);
    for (int i = 14; i < h - 26; i += 13) {
      strip.fillRect(x + 2, y + i, 3, 8, DARK);
      strip.fillRect(x + w - 5, y + i, 3, 8, DARK);
    }
    strip.fillRect(x + 4, y + h - 15, w - 8, 9, GLASS);
  }
  strip.fillRect(x + 4, y + h - 3, 7, 3, YELLOW);        // headlights
  strip.fillRect(x + w - 11, y + h - 3, 7, 3, YELLOW);
}

// Draw the whole 240 px wide road in horizontal strips: small RAM, no flicker,
// and every sprite is full width so lanes can never be cut or repeated.
void render(float playerX, float scroll) {
  const int px = (int)playerX - PANEL_W;                 // player x inside the road
  tft.startWrite();
  for (int sy = 0; sy < 240; sy += STRIP_H) {
    strip.fillScreen(ROAD);

    // dashed lane lines between lanes
    for (int b = 1; b < LANES; b++) {
      int x = b * LANE_W - 1;
      for (int y = (int)scroll - 40; y < 240; y += 40) {
        int top = max(y, sy), bot = min(y + 20, sy + STRIP_H);
        if (bot > top) strip.fillRect(x, top - sy, 2, bot - top, LINE);
      }
    }
    // solid orange road edges
    strip.fillRect(0, 0, 3, STRIP_H, EDGE);
    strip.fillRect(ROAD_W - 3, 0, 3, STRIP_H, EDGE);

    // oncoming vehicles that touch this strip
    for (int i = 0; i < MAX_V; i++) {
      if (!v[i].on) continue;
      int w = SIZES[v[i].type].w, h = SIZES[v[i].type].h;
      int y = (int)v[i].y;
      if (y + h <= sy || y >= sy + STRIP_H) continue;
      drawVehicle(v[i], v[i].lane * LANE_W + (LANE_W - w) / 2, y - sy);
    }

    // player car
    if (PLAYER_Y + PLAYER_H + 2 > sy && PLAYER_Y < sy + STRIP_H)
      drawPlayer(px, PLAYER_Y - sy);

    strip.pushSprite(PANEL_W, sy);
    tft.waitDMA();                        // finish sending before redrawing
  }
  tft.endWrite();
}

// Adds 1 or 2 vehicles, so at least two lanes are always open
void spawnWave(int elapsed) {
  const uint16_t paint[5] = {RED, ORANGE, GREEN, YELLOW, PURPLE};
  int count = (random(100) < min(25 + elapsed, 70)) ? 2 : 1;
  int used = -1;
  for (int i = 0; i < MAX_V && count > 0; i++) {
    if (v[i].on) continue;
    int l;
    do { l = random(LANES); } while (l == used);
    used = l;
    int type = random(3);
    v[i] = {true, l, type, (float)-SIZES[type].h, paint[random(5)]};
    count--;
  }
}

float laneX(int l) { return PANEL_W + l * LANE_W + (LANE_W - PLAYER_W) / 2; }

// Returns true for RETRY, false for MENU
bool gameOver(int score, int secs) {
  bool record = score > bestScore || secs > bestTime;
  if (score > bestScore) { bestScore = score; prefs.putInt("score", score); }
  if (secs > bestTime) { bestTime = secs; prefs.putInt("time", secs); }
  panelValue(78, String(bestScore));
  panelValue(174, String(bestTime));

  tft.fillRoundRect(94, 40, 212, 164, 10, BLACK);
  tft.drawRoundRect(94, 40, 212, 164, 10, record ? YELLOW : RED);
  centreText("CRASH!", 200, 62, &fonts::Font4, RED, BLACK);
  String s = "Score " + String(score) + "    Time " + String(secs) + " s";
  centreText(s.c_str(), 200, 94, &fonts::Font2, WHITE, BLACK);
  centreText(record ? "NEW RECORD!" : "Try again!", 200, 116, &fonts::Font2,
             record ? YELLOW : CYAN, BLACK);
  drawButton(106, 140, 90, 48, "RETRY", 0x0480);
  drawButton(204, 140, 90, 48, "MENU", NAVY);

  for (int i = 0; i < 3; i++) {
    setLed(true, false, false); delay(120);
    setLed(false, false, false); delay(120);
  }
  waitRelease();
  int x, y;
  while (true) {
    if (tapped(x, y) && y >= 130 && y <= 200) {
      if (x >= 106 && x < 198) return true;
      if (x >= 202 && x <= 300) return false;
    }
    delay(15);
  }
}

// One race. Returns true to play again.
bool playOnce() {
  startLights();
  for (int i = 0; i < MAX_V; i++) v[i].on = false;
  int current = 1, score = 0, shownScore = -1, shownSecs = -1;
  float playerX = laneX(current), scroll = 0;
  tft.fillScreen(BLACK);
  drawPanel();
  unsigned long start = millis(), prev = start;
  int x, y;

  while (true) {
    unsigned long now = millis();
    float dt = min((now - prev) / 1000.0f, 0.05f);
    prev = now;
    int secs = (now - start) / 1000;
    float speed = min(100.0f + secs * 3.0f, 260.0f);    // pixels per second
    float gap = 100.0f + speed * 0.25f;

    if (tapped(x, y)) {
      if (x < PANEL_W) {
        if (y >= 190) return false;                     // EXIT
      } else if (x < PANEL_W + LANES * LANE_W / 2) {
        if (current > 0) current--;
      } else if (current < LANES - 1) {
        current++;
      }
    }

    float target = laneX(current), step = 450.0f * dt;
    if (playerX < target) playerX = min(playerX + step, target);
    else playerX = max(playerX - step, target);

    float highest = 1000;
    for (int i = 0; i < MAX_V; i++) {
      if (!v[i].on) continue;
      v[i].y += speed * dt;
      if (v[i].y > 240) { v[i].on = false; score += 10; continue; }
      highest = min(highest, v[i].y);
    }
    if (highest >= gap) spawnWave(secs);

    scroll += speed * dt;
    while (scroll >= 40) scroll -= 40;
    render(playerX, scroll);

    if (score != shownScore) { shownScore = score; panelValue(30, String(score)); }
    if (secs != shownSecs) { shownSecs = secs; panelValue(126, String(secs)); }

    for (int i = 0; i < MAX_V; i++) {
      if (!v[i].on) continue;
      float vx = PANEL_W + v[i].lane * LANE_W + (LANE_W - SIZES[v[i].type].w) / 2;
      bool hitX = playerX + 3 < vx + SIZES[v[i].type].w && playerX + PLAYER_W - 3 > vx;
      bool hitY = PLAYER_Y + 3 < v[i].y + SIZES[v[i].type].h && PLAYER_Y + PLAYER_H - 3 > v[i].y;
      if (hitX && hitY) {
        int cx = (int)playerX + PLAYER_W / 2;
        for (int r = 4; r <= 28; r += 4) {
          tft.fillCircle(cx, PLAYER_Y + 8, r, (r % 8) ? YELLOW : ORANGE);
          delay(35);
        }
        return gameOver(score, secs);
      }
    }
    delay(1);
  }
}

void run() {
  prefs.begin("race", false);
  bestScore = prefs.getInt("score", 0);
  bestTime = prefs.getInt("time", 0);
  strip.setColorDepth(16);
  if (!strip.createSprite(ROAD_W, STRIP_H)) {
    tft.fillScreen(BLACK);
    centreText("Not enough memory", 160, 120, &fonts::Font4, RED, BLACK);
    delay(2000);
  } else {
    waitRelease();
    randomSeed(esp_random());
    while (playOnce()) {}
    strip.deleteSprite();
  }
  setLed(false, false, false);
  prefs.end();
  waitRelease();
}

}  // namespace race

// ---- Main menu ----
void showMenu() {
  tft.fillScreen(BLACK);
  tft.setFont(&fonts::Font4);
  tft.setTextPadding(0);
  tft.setTextDatum(middle_center);
  tft.setTextColor(WHITE, BLACK);
  tft.drawString("TRAFFIC RACER", 160, 30);
  tft.fillRect(60, 50, 100, 3, race::CYAN);
  tft.fillRect(160, 50, 100, 3, race::PURPLE);
  drawButton(40, 90, 240, 80, "PLAY", PURPLE_BTN);
  tft.setFont(&fonts::Font2);
  tft.setTextColor(WHITE, BLACK);
  tft.drawString("v3", 160, 220);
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
