// NORVI MARKETS - ESP32-2432S028 (two-USB CYD)
// Logo splash -> price board -> a chart page for each stock, sliding every 8 s.
// Board: ESP32 Dev Module.  Library: LovyanGFX 1.x.  No other libraries needed.

#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <time.h>
#include "norvi_logo.h"

// ---- Your settings ----
const char* WIFI_SSID   = "Delta6";        // 2.4 GHz only
const char* WIFI_PASS   = "bb2057756";
const char* FINNHUB_KEY = "dcb2kk1r01qikbr0atggdcb2kk1r01qikbr0ath0";      // free key from finnhub.io
const long  GMT_OFFSET  = 19800;                   // Sri Lanka, UTC+5:30

// ---- Watchlist (US stocks on the free Finnhub plan) ----
const int N = 6;
const char* SYMS[N]  = {"AAPL", "MSFT", "NVDA", "TSLA", "AMZN", "GOOGL"};
const char* NAMES[N] = {"Apple", "Microsoft", "NVIDIA", "Tesla", "Amazon", "Alphabet"};
const int PAGES = N + 1;                           // page 0 = prices, 1..N = charts

// ---- Behaviour ----
const unsigned long PAGE_MS = 8000;                // time on each page
const int SLIDE_FRAMES = 10;                       // more = smoother but slower
const bool SLIDE_FROM_RIGHT = true;                // false = pages enter from the left
const unsigned long HIST_REFRESH_MS = 600000UL;    // refresh chart data every 10 min
const int BRIGHTNESS = 110;                        // backlight 0..255 (lower = dimmer, 255 = full)

// ---- Fonts: smooth proportional fonts (much cleaner than the blocky built-in ones) ----
#define F_SM   (&fonts::FreeSans9pt7b)
#define F_SMB  (&fonts::FreeSansBold9pt7b)
#define F_MD   (&fonts::FreeSansBold12pt7b)
#define F_LG   (&fonts::FreeSansBold18pt7b)

// ---- Display (ST7789, two-USB board) ----
class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 panel;
  lgfx::Bus_SPI bus;
  lgfx::Light_PWM light;
public:
  LGFX() {
    auto b = bus.config();
    b.spi_host = SPI2_HOST;
    b.spi_mode = 0;
    b.freq_write = 40000000;                       // use 20000000 if the screen glitches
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
    p.invert = false;                              // true if colours look negative
    p.rgb_order = false;                           // true if red and blue are swapped
    p.bus_shared = false;
    panel.config(p);

    auto l = light.config();                       // backlight on GPIO21, dimmed with PWM
    l.pin_bl = 21;
    l.invert = false;
    l.freq = 12000;
    l.pwm_channel = 7;
    light.config(l);
    panel.setLight(&light);

    setPanel(&panel);
  }
};

LGFX tft;
LGFX_Sprite strip(&tft);
int SH = 60;                                       // strip height used for flicker-free drawing

// ---- Pins ----
const int TP_CLK = 25, TP_MISO = 39, TP_MOSI = 32, TP_CS = 33, TP_IRQ = 36;
const int ledPin[3] = {4, 16, 17};

// ---- Touch calibration ----
const int X_MIN = 220, X_MAX = 3810;
const int Y_MIN = 270, Y_MAX = 3820;

// ---- Colours (RGB565) ----
const uint16_t BG = 0x0000, CARD = 0x10A2, GRID = 0x2124, DIM = 0x8410, WHITE = 0xFFFF;
const uint16_t CYAN = 0x07FF, PURPLE = 0xA81F, UPC = 0x2E6E, DOWNC = 0xFA69, AMBER = 0xFD20;

// ---- Drawing target with an offset, so one page can be drawn anywhere ----
// (kept ABOVE the first function so the Arduino auto-prototypes can see the type)
enum { AL, AC, AR };

struct Cv {
  lgfx::LGFXBase* g;
  int ox, oy;
  void rect(int x, int y, int w, int h, uint16_t c) { g->fillRect(x + ox, y + oy, w, h, c); }
  void rrect(int x, int y, int w, int h, int r, uint16_t c) { g->fillRoundRect(x + ox, y + oy, w, h, r, c); }
  void hline(int x, int y, int w, uint16_t c) { g->drawFastHLine(x + ox, y + oy, w, c); }
  void vline(int x, int y, int h, uint16_t c) { g->drawFastVLine(x + ox, y + oy, h, c); }
  void line(int x0, int y0, int x1, int y1, uint16_t c) { g->drawLine(x0 + ox, y0 + oy, x1 + ox, y1 + oy, c); }
  void disc(int x, int y, int r, uint16_t c) { g->fillCircle(x + ox, y + oy, r, c); }
  void tri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) {
    g->fillTriangle(x0 + ox, y0 + oy, x1 + ox, y1 + oy, x2 + ox, y2 + oy, c);
  }
  void txt(const char* s, int x, int y, const lgfx::IFont* f, uint16_t fg, int al = AL, int size = 1) {
    g->setFont(f);
    g->setTextSize(size);
    g->setTextPadding(0);
    g->setTextColor(fg, fg);                       // same colour = transparent background
    g->setTextDatum(al == AC ? middle_center : (al == AR ? middle_right : middle_left));
    g->drawString(s, x + ox, y + oy);
    g->setTextSize(1);
  }
  int tw(const char* s, const lgfx::IFont* f) { g->setFont(f); g->setTextSize(1); return g->textWidth(s); }
};

uint16_t mix(uint16_t a, uint16_t b, int t) {      // t: 0 = a ... 255 = b
  int ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
  int br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
  int r = ar + ((br - ar) * t) / 255;
  int g = ag + ((bg - ag) * t) / 255;
  int bl = ab + ((bb - ab) * t) / 255;
  return (uint16_t)((r << 11) | (g << 5) | bl);
}

// ---- Market data ----
struct Quote { bool ok; float c, d, dp, h, l, o, pc; long t; };
const int MAXH = 64;
struct Hist { bool ok; int n; float v[MAXH]; unsigned long at; };
const int MAXT = 40;

Quote q[N];
Hist hs[N];
float tk[N][MAXT];                                  // live ticks, used if chart history is missing
int tn[N];
int lastCode = 200;                                 // last Finnhub HTTP result

bool num(const String &j, const char* key, double &out) {
  String k = String("\"") + key + "\":";
  int i = j.indexOf(k);
  if (i < 0) return false;
  out = atof(j.c_str() + i + k.length());
  return true;
}

void addTick(int s, float v) {
  if (tn[s] == MAXT) {
    for (int i = 1; i < MAXT; i++) tk[s][i - 1] = tk[s][i];
    tn[s]--;
  }
  tk[s][tn[s]++] = v;
}

int fetchQuote(int i) {
  if (WiFi.status() != WL_CONNECTED) { lastCode = -1; return -1; }
  WiFiClientSecure client;
  client.setInsecure();                             // skips certificate check (price display only)
  HTTPClient http;
  http.setTimeout(6000);
  String url = String("https://finnhub.io/api/v1/quote?symbol=") + SYMS[i] + "&token=" + FINNHUB_KEY;
  if (!http.begin(client, url)) { lastCode = -2; return -2; }
  int code = http.GET();
  if (code == 200) {
    String b = http.getString();
    double c, d, dp, h, l, o, pc, t = 0;
    bool ok = num(b, "c", c) && num(b, "d", d) && num(b, "dp", dp) && num(b, "h", h) &&
              num(b, "l", l) && num(b, "o", o) && num(b, "pc", pc);
    num(b, "t", t);
    if (ok && c > 0) {
      q[i] = {true, (float)c, (float)d, (float)dp, (float)h, (float)l, (float)o, (float)pc, (long)t};
      addTick(i, (float)c);
    }
  }
  http.end();
  lastCode = code;
  return code;
}

// Daily closes for about one month from Yahoo Finance (unofficial, may stop working)
bool fetchHist(int i) {
  if (WiFi.status() != WL_CONNECTED) return false;
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(8000);
  String url = String("https://query1.finance.yahoo.com/v8/finance/chart/") + SYMS[i] + "?range=1mo&interval=1d";
  if (!http.begin(client, url)) return false;
  http.addHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64)");
  http.addHeader("Accept", "application/json");
  int code = http.GET();
  bool good = false;
  if (code == 200) {
    String b = http.getString();
    int p = b.indexOf("\"close\":[");
    if (p >= 0) {
      const char* s = b.c_str() + p + 9;
      float tmp[MAXH];
      int n = 0;
      while (*s && *s != ']') {
        if (*s == 'n') {                            // "null" (market holiday)
          s += 4;
        } else {
          char* e;
          float v = (float)strtod(s, &e);
          if (e == s) { s++; continue; }
          s = e;
          if (n < MAXH) tmp[n++] = v;
        }
        while (*s == ',' || *s == ' ') s++;
      }
      if (n >= 2) {
        hs[i].n = n;
        for (int k = 0; k < n; k++) hs[i].v[k] = tmp[k];
        hs[i].ok = true;
        hs[i].at = millis();
        good = true;
      }
    }
  }
  http.end();
  return good;
}

int getSeries(int s, const float*& v) {
  if (hs[s].n >= 2) { v = hs[s].v; return hs[s].n; }
  if (tn[s] >= 2) { v = tk[s]; return tn[s]; }
  v = nullptr;
  return 0;
}

// ---- Touch (XPT2046, software SPI) ----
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

int median3(int a, int b, int c) { return max(min(a, b), min(max(a, b), c)); }

bool readTouch(int &x, int &y) {
  if (digitalRead(TP_IRQ) == HIGH) return false;
  digitalWrite(TP_CS, LOW);
  int z = xptRead(0xB1) + 4095 - xptRead(0xC1);
  xptRead(0x91);
  int rx[3], ry[3];
  for (int i = 0; i < 3; i++) { rx[i] = xptRead(0x91); ry[i] = xptRead(0xD1); }
  xptRead(0xD0);
  digitalWrite(TP_CS, HIGH);
  if (z < 300) return false;
  x = constrain(map(median3(rx[0], rx[1], rx[2]), X_MIN, X_MAX, 0, 319), 0, 319);
  y = constrain(map(median3(ry[0], ry[1], ry[2]), Y_MIN, Y_MAX, 0, 239), 0, 239);
  return true;
}

bool touchTap(int &x, int &y) {                     // true once per new touch
  static bool was = false;
  static unsigned long last = 0;
  bool is = readTouch(x, y);
  bool fresh = is && !was && millis() - last > 150;
  if (fresh) last = millis();
  was = is;
  return fresh;
}

// ---- Small helpers ----
void clockText(char* out) {
  time_t now = time(nullptr);
  if (now < 1700000000) { strcpy(out, "--:--"); return; }
  struct tm t;
  localtime_r(&now, &t);
  snprintf(out, 8, "%02d:%02d", t.tm_hour, t.tm_min);
}

void netStatus(const char*& tag, uint16_t &col) {
  if (WiFi.status() != WL_CONNECTED) { tag = "OFFLINE"; col = DOWNC; return; }
  if (lastCode == 401 || lastCode == 403) { tag = "BAD KEY"; col = DOWNC; return; }
  if (lastCode == 429) { tag = "LIMIT"; col = AMBER; return; }
  long newest = 0;
  for (int i = 0; i < N; i++) if (q[i].ok && q[i].t > newest) newest = q[i].t;
  if (newest > 0 && (long)time(nullptr) - newest < 900) { tag = "LIVE"; col = UPC; return; }
  tag = "CLOSED"; col = DIM;
}

void fmtPrice(char* b, size_t n, float v) { snprintf(b, n, "%.2f", v); }
void fmtAxis(char* b, size_t n, float v) { snprintf(b, n, v >= 1000 ? "%.0f" : "%.2f", v); }

// ---- Shared page parts ----
// Logo on the left, status pill on the right (the clock now lives in the footer,
// so nothing can overlap the logo any more).
void drawHeader(Cv &c) {
  c.txt("NORVI", 12, 17, F_SMB, CYAN, AL);
  int w = c.tw("NORVI", F_SMB);
  c.txt("MARKETS", 12 + w + 6, 17, F_SMB, WHITE, AL);

  const char* tag;
  uint16_t col;
  netStatus(tag, col);
  int tgw = c.tw(tag, F_SM);
  int pw = tgw + 28;
  int px = 312 - pw;
  c.rrect(px, 5, pw, 24, 12, mix(col, BG, 215));
  c.disc(px + 12, 17, 3, col);
  c.txt(tag, px + 21, 17, F_SM, col, AL);

  for (int x = 0; x < 320; x += 4) c.rect(x, 33, 4, 2, mix(CYAN, PURPLE, x * 255 / 319));
}

// Footer: clock on the left, page dots in the centre
void drawDots(Cv &c, int p) {
  char tb[8];
  clockText(tb);
  c.txt(tb, 12, 229, F_SM, DIM, AL);

  int x0 = 160 - (PAGES - 1) * 7;
  for (int i = 0; i < PAGES; i++) {
    if (i == p) c.rrect(x0 + i * 14 - 6, 226, 12, 6, 3, CYAN);
    else c.disc(x0 + i * 14, 229, 2, 0x4208);
  }
}

void sparkline(Cv &c, int x, int y, int w, int h, const float* v, int n, uint16_t col) {
  if (n < 2) { c.hline(x, y + h / 2, w, GRID); return; }
  float mn = v[0], mx = v[0];
  for (int i = 1; i < n; i++) { if (v[i] < mn) mn = v[i]; if (v[i] > mx) mx = v[i]; }
  float span = mx - mn;
  if (span < 0.0001f) span = 1;
  int px = x, py = y + h - (int)((v[0] - mn) / span * h);
  for (int i = 1; i < n; i++) {
    int nx = x + i * (w - 1) / (n - 1);
    int ny = y + h - (int)((v[i] - mn) / span * h);
    c.line(px, py, nx, ny, col);
    px = nx; py = ny;
  }
  c.disc(px, py, 2, col);
}

// ---- Page 0: price board ----
void drawPricePage(Cv &c) {
  drawHeader(c);
  for (int i = 0; i < N; i++) {
    int y = 40 + i * 30;
    c.rrect(6, y, 308, 27, 7, CARD);
    if (!q[i].ok) {
      c.rrect(9, y + 6, 3, 15, 1, DIM);
      c.txt(SYMS[i], 20, y + 14, F_SMB, WHITE, AL);
      c.txt("--", 300, y + 14, F_SMB, DIM, AR);
      continue;
    }
    bool up = q[i].dp >= 0;
    uint16_t col = up ? UPC : DOWNC;

    c.rrect(9, y + 6, 3, 15, 1, col);                       // colour accent bar
    c.txt(SYMS[i], 20, y + 14, F_SMB, WHITE, AL);

    const float* v;
    int n = getSeries(i, v);
    sparkline(c, 106, y + 5, 42, 17, v, n, col);

    char pb[16];
    snprintf(pb, sizeof(pb), "%s%.2f%%", up ? "+" : "", q[i].dp);
    int bw = c.tw(pb, F_SM) + 12;
    if (bw < 60) bw = 60;
    int bx = 308 - bw;
    c.rrect(bx, y + 3, bw, 21, 10, mix(col, CARD, 190));
    c.txt(pb, bx + bw / 2, y + 14, F_SM, col, AC);

    char b[20];
    fmtPrice(b, sizeof(b), q[i].c);
    c.txt(b, bx - 8, y + 14, F_SMB, WHITE, AR);
  }
  drawDots(c, 0);
}

// ---- Pages 1..N: chart ----
void drawChartArea(Cv &c, int x0, int y0, int w, int h, const float* v, int n, uint16_t col) {
  float mn = v[0], mx = v[0];
  for (int i = 1; i < n; i++) { if (v[i] < mn) mn = v[i]; if (v[i] > mx) mx = v[i]; }
  float pad = (mx - mn) * 0.08f;
  if (pad <= 0) pad = mx * 0.002f + 0.01f;
  mn -= pad; mx += pad;
  float span = mx - mn;
  int bottom = y0 + h - 1;

  for (int k = 0; k < 4; k++) {                      // grid + price labels
    int gy = y0 + k * (h - 1) / 3;
    c.hline(x0, gy, w, GRID);
    char b[12];
    fmtAxis(b, sizeof(b), mx - span * k / 3.0f);
    c.txt(b, x0 - 6, gy, F_SM, DIM, AR);
  }

  int px[MAXH], py[MAXH];
  for (int i = 0; i < n; i++) {
    px[i] = x0 + i * (w - 1) / (n - 1);
    py[i] = y0 + (int)((mx - v[i]) / span * (h - 1));
  }

  uint16_t b1 = mix(col, BG, 170), b2 = mix(col, BG, 205), b3 = mix(col, BG, 232);
  for (int i = 0; i < n - 1; i++) {                  // soft fill under the line
    for (int x = px[i]; x <= px[i + 1]; x++) {
      int dx = px[i + 1] - px[i];
      int yy = dx ? py[i] + (py[i + 1] - py[i]) * (x - px[i]) / dx : py[i];
      int len = bottom - yy + 1;
      if (len <= 0) continue;
      int l1 = len < 14 ? len : 14;
      c.vline(x, yy, l1, b1);
      int l2 = len - l1 < 22 ? len - l1 : 22;
      if (l2 > 0) c.vline(x, yy + l1, l2, b2);
      int l3 = len - l1 - l2;
      if (l3 > 0) c.vline(x, yy + l1 + l2, l3, b3);
    }
  }
  for (int i = 0; i < n - 1; i++) {                  // the line itself
    c.line(px[i], py[i], px[i + 1], py[i + 1], col);
    c.line(px[i], py[i] + 1, px[i + 1], py[i + 1] + 1, col);
  }
  c.disc(px[n - 1], py[n - 1], 6, mix(col, BG, 150));
  c.disc(px[n - 1], py[n - 1], 3, WHITE);
}

void statItem(Cv &c, int x, int y, const char* k, float v) {   // "O 345.87"
  c.txt(k, x, y, F_SM, DIM, AL);
  char b[16];
  fmtPrice(b, sizeof(b), v);
  c.txt(b, x + 17, y, F_SMB, WHITE, AL);
}

void drawChartPage(Cv &c, int s) {
  drawHeader(c);

  // symbol + range pill, company name
  c.txt(SYMS[s], 12, 54, F_MD, WHITE, AL);
  int sw = c.tw(SYMS[s], F_MD);
  const char* ptag = hs[s].n >= 2 ? "1M" : "LIVE";
  int pw = c.tw(ptag, F_SM) + 16;
  c.rrect(12 + sw + 10, 44, pw, 20, 10, mix(CYAN, BG, 215));
  c.txt(ptag, 12 + sw + 10 + pw / 2, 54, F_SM, CYAN, AC);
  c.txt(NAMES[s], 12, 80, F_SM, DIM, AL);

  if (!q[s].ok) {
    c.txt("Waiting for price...", 160, 150, F_SMB, DIM, AC);
    drawDots(c, s + 1);
    return;
  }
  bool up = q[s].d >= 0;
  uint16_t col = up ? UPC : DOWNC;
  char b[40];

  fmtPrice(b, sizeof(b), q[s].c);                    // big price
  c.txt(b, 312, 58, F_LG, WHITE, AR);

  snprintf(b, sizeof(b), "%s%.2f  (%s%.2f%%)", up ? "+" : "", q[s].d, up ? "+" : "", q[s].dp);
  int cw = c.tw(b, F_SMB);
  c.txt(b, 312, 84, F_SMB, col, AR);
  int tx = 312 - cw - 12;                            // little arrow before the change
  if (up) c.tri(tx, 89, tx + 10, 89, tx + 5, 79, col);
  else c.tri(tx, 79, tx + 10, 79, tx + 5, 89, col);

  const float* v;
  int n = getSeries(s, v);
  if (n >= 2) {
    float trend = v[n - 1] - v[0];
    drawChartArea(c, 72, 106, 236, 80, v, n, trend >= 0 ? UPC : DOWNC);
  } else {
    c.txt("Chart loading...", 190, 146, F_SMB, DIM, AC);
  }

  statItem(c, 12, 206, "O", q[s].o);
  statItem(c, 112, 206, "H", q[s].h);
  statItem(c, 212, 206, "L", q[s].l);
  drawDots(c, s + 1);
}

void drawPageAt(Cv &c, int p) {
  if (p == 0) drawPricePage(c);
  else drawChartPage(c, p - 1);
}

// Draw through a small sprite, strip by strip: no flicker and little memory
void paint(int pageA, int offA, int pageB, int offB) {
  for (int s = 0; s < 240; s += SH) {
    strip.fillScreen(BG);
    Cv c{&strip, 0, -s};
    c.ox = offA;
    drawPageAt(c, pageA);
    if (pageB >= 0) {
      c.ox = offB;
      drawPageAt(c, pageB);
    }
    strip.pushSprite(0, s);
  }
}

void redraw(int p) { paint(p, 0, -1, 0); }

void slide(int from, int to, int dir) {
  if (!SLIDE_FROM_RIGHT) dir = -dir;
  for (int f = 1; f <= SLIDE_FRAMES; f++) {
    float t = f / (float)SLIDE_FRAMES;
    float e = 1 - (1 - t) * (1 - t) * (1 - t);       // ease-out
    int off = (int)(320 * e);
    if (dir > 0) paint(from, -off, to, 320 - off);
    else paint(from, off, to, off - 320);
  }
}

// ---- Start-up screens ----
void showSplash() {
  const lgfx::rgb565_t* img = (const lgfx::rgb565_t*)norvi_logo;
  const int startX = (tft.width() - NORVI_LOGO_W) / 2;
  const int y = (tft.height() - NORVI_LOGO_H) / 2;
  const int STEP = 8;
  tft.fillScreen(BG);
  tft.pushImage(startX, y, NORVI_LOGO_W, NORVI_LOGO_H, img);
  delay(2500);
  for (int x = startX + STEP; x < tft.width() + STEP; x += STEP) {
    tft.startWrite();
    tft.fillRect(x - STEP, y, STEP, NORVI_LOGO_H, BG);
    tft.pushImage(x, y, NORVI_LOGO_W, NORVI_LOGO_H, img);
    tft.endWrite();
    delay(5);
  }
}

// "NORVI MARKETS" is centred from its real measured width
void loadInit() {
  Cv c{&tft, 0, 0};
  tft.fillScreen(BG);
  int w1 = c.tw("NORVI", F_MD), w2 = c.tw("MARKETS", F_MD), gap = 9;
  int total = w1 + gap + w2;
  int x0 = (320 - total) / 2;
  c.txt("NORVI", x0, 78, F_MD, CYAN, AL);
  c.txt("MARKETS", x0 + w1 + gap, 78, F_MD, WHITE, AL);
  for (int x = 0; x < total; x += 4)
    c.rect(x0 + x, 100, min(4, total - x), 2, mix(CYAN, PURPLE, x * 255 / max(1, total - 1)));
  c.rrect(40, 168, 240, 8, 4, CARD);
}

void loadUpdate(const char* msg, int pct) {
  Cv c{&tft, 0, 0};
  tft.fillRect(0, 128, 320, 28, BG);
  c.txt(msg, 160, 142, F_SM, DIM, AC);
  int w = 240 * constrain(pct, 0, 100) / 100;
  for (int x = 0; x < w; x += 4) c.rrect(40 + x, 168, min(4, w - x), 8, 0, mix(CYAN, PURPLE, x * 255 / 239));
}

void showKeyHelp() {
  Cv c{&tft, 0, 0};
  tft.fillScreen(BG);
  c.txt("Add your Finnhub key", 160, 80, F_MD, WHITE, AC);
  c.txt("1. Register free at finnhub.io", 160, 125, F_SM, CYAN, AC);
  c.txt("2. Copy the API key", 160, 147, F_SM, CYAN, AC);
  c.txt("3. Put it in FINNHUB_KEY and upload", 160, 169, F_SM, CYAN, AC);
  while (true) delay(1000);
}

// ---- Main flow ----
int page = 0;
int rr = 0;                                          // round-robin quote on the price page
unsigned long pageStart = 0;
int barW = 0;

void refreshFor(int p) {
  if (p == 0) {
    fetchQuote(rr);
    rr = (rr + 1) % N;
  } else {
    int s = p - 1;
    if (!hs[s].ok || millis() - hs[s].at > HIST_REFRESH_MS) fetchHist(s);
    fetchQuote(s);
  }
  redraw(p);
}

void arrive() {
  barW = 0;
  refreshFor(page);                                  // updates data while the page is on screen
  pageStart = millis();
}

void goTo(int target, int dir) {
  slide(page, target, dir);
  page = target;
  arrive();
}

void progressBar() {
  int w = (int)(320UL * (millis() - pageStart) / PAGE_MS);
  if (w > 320) w = 320;
  for (; barW < w; barW += 4) {
    int cw = min(4, 320 - barW);
    tft.fillRect(barW, 236, cw, 3, mix(CYAN, PURPLE, barW * 255 / 319));
  }
}

void setup() {
  Serial.begin(115200);
  for (int i = 0; i < 3; i++) { pinMode(ledPin[i], OUTPUT); digitalWrite(ledPin[i], HIGH); }

  tft.init();
  tft.setRotation(1);
  tft.setBrightness(BRIGHTNESS);                     // dim the backlight

  pinMode(TP_CS, OUTPUT);
  digitalWrite(TP_CS, HIGH);
  pinMode(TP_CLK, OUTPUT);
  digitalWrite(TP_CLK, LOW);
  pinMode(TP_MOSI, OUTPUT);
  pinMode(TP_MISO, INPUT);
  pinMode(TP_IRQ, INPUT);

  strip.setColorDepth(16);
  if (!strip.createSprite(320, 60)) {
    SH = 40;
    if (!strip.createSprite(320, 40)) {
      SH = 20;
      strip.createSprite(320, 20);
    }
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  configTime(GMT_OFFSET, 0, "pool.ntp.org", "time.google.com");

  showSplash();                                      // Wi-Fi connects meanwhile

  if (strcmp(FINNHUB_KEY, "YOUR_FINNHUB_KEY") == 0) showKeyHelp();

  loadInit();
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
    loadUpdate("Connecting to Wi-Fi...", (int)((millis() - t0) / 1500));
    delay(200);
  }
  while (time(nullptr) < 1700000000 && millis() - t0 < 25000) delay(100);

  for (int i = 0; i < N; i++) {
    char m[32];
    snprintf(m, sizeof(m), "Loading %s...", SYMS[i]);
    loadUpdate(m, 15 + (i * 2) * 85 / (N * 2));
    int code = fetchQuote(i);
    loadUpdate(m, 15 + (i * 2 + 1) * 85 / (N * 2));
    if (code == 401 || code == 403 || code == 429 || code < 0) continue;   // do not hammer on errors
    fetchHist(i);
  }
  loadUpdate("Ready", 100);
  delay(300);

  redraw(0);
  pageStart = millis();
  barW = 0;
}

void loop() {
  int x, y;
  if (touchTap(x, y)) {
    if (x < 90) {
      goTo((page + PAGES - 1) % PAGES, -1);          // left edge = previous
    } else if (page == 0 && y >= 40 && y < 220 && (y - 40) / 30 < N) {
      goTo((y - 40) / 30 + 1, 1);                    // tap a row = open its chart
    } else {
      goTo((page + 1) % PAGES, 1);                   // anywhere else = next
    }
  }
  if (millis() - pageStart >= PAGE_MS) goTo((page + 1) % PAGES, 1);
  progressBar();
  delay(10);
}
