// Portable software renderer for the 1920x1080 screen (also used for host previews)
#pragma once
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

#define W 1920
#define H 1080
static uint32_t canvas[W * H];
static FT_Face uiFace;

static inline void blend(int x, int y, uint32_t c, int a) {
  if (x < 0 || y < 0 || x >= W || y >= H || a <= 0) return;
  uint32_t &d = canvas[y * W + x];
  if (a >= 255) { d = 0x80000000u | c; return; }
  uint32_t r = (((c >> 16) & 255) * a + ((d >> 16) & 255) * (255 - a)) / 255;
  uint32_t g = (((c >> 8) & 255) * a + ((d >> 8) & 255) * (255 - a)) / 255;
  uint32_t b = ((c & 255) * a + (d & 255) * (255 - a)) / 255;
  d = 0x80000000u | (r << 16) | (g << 8) | b;
}
static void background() {
  for (int y = 0; y < H; y++) {
    uint32_t r = 14 - 8 * y / H, g = 19 - 11 * y / H, b = 36 - 20 * y / H;
    for (int x = 0; x < W; x++) canvas[y * W + x] = 0x80000000u | (r << 16) | (g << 8) | b;
  }
}
// anti-aliased rounded rectangle
static void rrect(int x, int y, int w, int h, int rad, uint32_t c, int a = 255) {
  for (int j = 0; j < h; j++)
    for (int i = 0; i < w; i++) {
      float dx = i < rad ? rad - i - 0.5f : (i >= w - rad ? i - (w - rad) + 0.5f : 0);
      float dy = j < rad ? rad - j - 0.5f : (j >= h - rad ? j - (h - rad) + 0.5f : 0);
      float cov = 1;
      if (dx > 0 && dy > 0) cov = rad + 0.5f - sqrtf(dx * dx + dy * dy);
      if (cov > 1) cov = 1;
      if (cov > 0) blend(x + i, y + j, c, (int)(a * cov));
    }
}
static int nextCp(const unsigned char *&s) {
  int c = *s++, n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
  if (n) c &= 0x3F >> n;
  while (n-- && (*s & 0xC0) == 0x80) c = (c << 6) | (*s++ & 0x3F);
  return c;
}
static int textWidth(const char *str, int size) {
  FT_Set_Pixel_Sizes(uiFace, 0, size);
  int w = 0;
  for (const unsigned char *s = (const unsigned char *)str; *s;)
    if (!FT_Load_Char(uiFace, nextCp(s), FT_LOAD_DEFAULT)) w += uiFace->glyph->advance.x >> 6;
  return w;
}
// y is the baseline; text wider than maxW is cut off
static void text(const char *str, int x, int y, int size, uint32_t c, int maxW = W) {
  FT_Set_Pixel_Sizes(uiFace, 0, size);
  int start = x;
  for (const unsigned char *s = (const unsigned char *)str; *s;) {
    if (FT_Load_Char(uiFace, nextCp(s), FT_LOAD_RENDER)) continue;
    FT_GlyphSlot g = uiFace->glyph;
    if (x - start + (g->advance.x >> 6) > maxW) break;
    for (int j = 0; j < (int)g->bitmap.rows; j++)
      for (int i = 0; i < (int)g->bitmap.width; i++)
        blend(x + g->bitmap_left + i, y - g->bitmap_top + j, c, g->bitmap.buffer[j * g->bitmap.pitch + i]);
    x += g->advance.x >> 6;
  }
}
static void line(float x0, float y0, float x1, float y1, float t, uint32_t c) {
  for (int y = (int)(fminf(y0, y1) - t); y <= fmaxf(y0, y1) + t; y++)
    for (int x = (int)(fminf(x0, x1) - t); x <= fmaxf(x0, x1) + t; x++) {
      float vx = x1 - x0, vy = y1 - y0;
      float u = ((x - x0) * vx + (y - y0) * vy) / (vx * vx + vy * vy);
      u = u < 0 ? 0 : u > 1 ? 1 : u;
      float cov = t / 2 + 0.5f - hypotf(x - x0 - u * vx, y - y0 - u * vy);
      if (cov > 0) blend(x, y, c, (int)(255 * (cov > 1 ? 1 : cov)));
    }
}
enum Glyph { G_CROSS, G_SQUARE, G_TRIANGLE, G_CIRCLE };
static void button(Glyph g, int cx, int cy) {
  rrect(cx - 24, cy - 24, 48, 48, 24, 0x222B45);
  if (g == G_CROSS) { line(cx - 9, cy - 9, cx + 9, cy + 9, 4, 0x7EA8FF); line(cx + 9, cy - 9, cx - 9, cy + 9, 4, 0x7EA8FF); }
  if (g == G_SQUARE) { uint32_t c = 0xF29AD0; line(cx - 9, cy - 9, cx + 9, cy - 9, 4, c); line(cx + 9, cy - 9, cx + 9, cy + 9, 4, c);
    line(cx + 9, cy + 9, cx - 9, cy + 9, 4, c); line(cx - 9, cy + 9, cx - 9, cy - 9, 4, c); }
  if (g == G_TRIANGLE) { uint32_t c = 0x5FE0B0; line(cx, cy - 12, cx + 12, cy + 9, 4, c); line(cx + 12, cy + 9, cx - 12, cy + 9, 4, c); line(cx - 12, cy + 9, cx, cy - 12, 4, c); }
  if (g == G_CIRCLE) for (int y = -14; y <= 14; y++) for (int x = -14; x <= 14; x++) {
    float cov = 2.5f - fabsf(hypotf(x, y) - 11); if (cov > 0) blend(cx + x, cy + y, 0xFF7B7B, (int)(255 * (cov > 1 ? 1 : cov))); }
}

struct Nearby { char ssid[33]; int percent, bands, saved; };
static const char *bandName(int b) { return b == 3 ? "2.4 + 5 GHz" : b == 2 ? "5 GHz" : b == 1 ? "2.4 GHz" : ""; }
static void bars(int x, int y, int p, uint32_t on) {
  int lit = p > 75 ? 4 : p > 50 ? 3 : p > 25 ? 2 : p > 0 ? 1 : 0;
  for (int b = 0; b < 4; b++) rrect(x + b * 13, y + 52 - b * 9, 9, 14 + b * 9, 4, b < lit ? on : 0x3D4666);
}

// five pointed star: gold when filled, a thin outline when not
static void star(int cx, int cy, bool filled) {
  float px[10], py[10];
  for (int i = 0; i < 10; i++) {
    float an = -1.5708f + i * 0.628319f, r = i & 1 ? 8.5f : 19;
    px[i] = cx + cosf(an) * r; py[i] = cy + sinf(an) * r;
  }
  if (!filled) {
    for (int i = 0; i < 10; i++) line(px[i], py[i], px[(i + 1) % 10], py[(i + 1) % 10], 2.5f, 0x8B94B3);
    return;
  }
  for (int y = cy - 20; y <= cy + 20; y++)
    for (int x = cx - 20; x <= cx + 20; x++) {
      int hits = 0;
      for (int sy = 0; sy < 3; sy++) for (int sx = 0; sx < 3; sx++) {
        float qx = x + (sx + .5f) / 3, qy = y + (sy + .5f) / 3; bool in = false;
        for (int i = 0, j = 9; i < 10; j = i++)
          if ((py[i] > qy) != (py[j] > qy) && qx < (px[j] - px[i]) * (qy - py[i]) / (py[j] - py[i]) + px[i]) in = !in;
        hits += in;
      }
      if (hits) blend(x, y, 0xFFC857, 255 * hits / 9);
    }
}

// The message bar can fade out: keep the strip with and without it, and mix the two.
#define BAR_Y 884
#define BAR_H 68
static uint32_t barUnder[W * BAR_H], barOver[W * BAR_H];
static int barAlpha = 255;  // 255 = fully visible
static void fadeBar() {
  for (int i = 0; i < W * BAR_H; i++) {
    uint32_t a = barUnder[i], b = barOver[i], out = 0x80000000u;
    for (int s = 0; s <= 16; s += 8)
      out |= ((((a >> s) & 255) * (255 - barAlpha) + ((b >> s) & 255) * barAlpha) / 255) << s;
    canvas[BAR_Y * W + i] = out;
  }
}

struct UiState {
  int bands[10];
  int fav[10];
  int count, sel;
  const char *names[10];
  int connected;                       // index of the network in use, or -1
  int signal[10];                      // strength in percent, 0 = not seen
  int scanned;                         // a scan has completed
  const char *ssid, *ip;               // live connection ("" if none)
  const char *password, *dns1, *dns2;  // details of the selected profile
  const char *dnsChoice, *msg;
  const char *realName;                // the network's own name, if the selected one was renamed
  int tone;                            // 0 info, 1 good, 2 problem, 3 working
  int menu, menuSel, menuConfirm;      // the Options panel
  int inUse;                           // dns1 / dns2 are what the console is using now
  const char *update;                  // notice about a newer release, or ""
  int updateReady;                     // a newer release can be downloaded
  int dnsMode;                         // Cross sets the DNS instead of switching
};

static void drawUi(const UiState &u) {
  const uint32_t CARD = 0x171E33, ACC = 0x4F7DFF, WHITE = 0xF4F6FF, DIM = 0x8B94B3, GOOD = 0x3DDC97;
  char buf[200];
  background();
  text("BetterWifi", 100, 130, 60, WHITE);
  if (u.update && u.update[0]) text(u.update, 102, 175, 28, 0xFFC857, 1700);
  else text("Saved networks for your PS4", 102, 175, 28, DIM);

  bool on = u.ip[0] != 0;
  if (on) snprintf(buf, sizeof(buf), "%.32s   %s", u.ssid, u.ip);
  else snprintf(buf, sizeof(buf), "Not connected");
  int pw = textWidth(buf, 28) + 90;
  rrect(1820 - pw, 90, pw, 62, 31, CARD);
  rrect(1820 - pw + 28, 112, 18, 18, 9, on ? GOOD : 0xFF7B7B);
  text(buf, 1820 - pw + 62, 131, 28, WHITE);

  if (!u.count) {
    rrect(100, 230, 1000, 600, 28, CARD);
    text("No networks saved yet", 180, 480, 44, WHITE);
    text("Press R1 to add one, or Square to save this one.", 180, 545, 28, DIM);
  }
  int first = u.sel > 5 ? u.sel - 5 : 0;
  for (int i = first; i < u.count && i < first + 6; i++) {
    int y = 230 + (i - first) * 102;
    bool s = i == u.sel;
    if (s) rrect(96, y - 4, 1008, 96, 26, ACC);
    rrect(100, y, 1000, 88, 22, s ? 0x222C4E : CARD);
    // signal bars: white up to the live strength, gray otherwise
    int p = u.signal[i];
    bars(130, y, p, WHITE);
    bool away = u.scanned && !p && i != u.connected;
    text(u.names[i], 208, y + 56, 36, away ? DIM : s ? WHITE : 0xC9CFE6, 440);
    star(682, y + 44, u.fav[i]);
    if (!away) text(bandName(u.bands[i]), 730, y + 53, 24, DIM, 150);
    if (away) text("Not in range", 900, y + 53, 24, DIM);
    if (i == u.connected) {
      rrect(890, y + 24, 180, 40, 20, GOOD, 45);
      text("Connected", 914, y + 52, 24, GOOD);
    }
  }
  if (u.count > 6) {
    snprintf(buf, sizeof(buf), "%d of %d", u.sel + 1, u.count);
    text(buf, 1010, 867, 24, DIM);
  }

  rrect(1150, 230, 670, 600, 28, CARD);
  if (u.count) {
    text(u.names[u.sel], 1195, 305, 42, WHITE, 580);
    if (u.realName) text(u.realName, 1197, 337, 22, DIM, 580);
    const char *label[3] = {"PASSWORD", u.inUse ? "PRIMARY DNS (IN USE)" : "PRIMARY DNS (SAVED)",
                            u.inUse ? "SECONDARY DNS (IN USE)" : "SECONDARY DNS (SAVED)"};
    const char *val[3] = {u.password, u.dns1, u.dns2};
    for (int i = 0; i < 3; i++) {
      text(label[i], 1195, 375 + i * 92, 22, DIM);
      text(val[i], 1195, 415 + i * 92, 32, WHITE, 580);
    }
  }
  rrect(1185, 670, 600, 130, 22, 0x0E1326);
  text("DNS  (LEFT / RIGHT)", 1215, 712, 22, DIM);
  text("<", 1215, 770, 36, ACC);
  text(u.dnsChoice, 1255, 767, 27, WHITE, 480);
  text(">", 1745, 770, 36, ACC);

  uint32_t tone = u.tone == 1 ? GOOD : u.tone == 2 ? 0xFF7B7B : u.tone == 3 ? 0xFFC857 : ACC;
  if (u.msg[0]) {
    memcpy(barUnder, canvas + BAR_Y * W, sizeof(barUnder));
    rrect(100, 884, 1720, 68, 20, CARD);
    rrect(120, 900, 8, 36, 4, tone);
    text(u.msg, 152, 929, 28, WHITE, 1540);
    memcpy(barOver, canvas + BAR_Y * W, sizeof(barOver));
    if (barAlpha < 255) fadeBar();
  }

  if (u.menu) {
    const char *item[3] = {"Rename", "Custom DNS",
                           u.menuConfirm ? "Press again to forget" : "Forget Wi-Fi"};
    rrect(1150, 230, 670, 600, 28, 0x222B45);
    text(u.count ? u.names[u.sel] : "Options", 1195, 292, 36, WHITE, 580);
    for (int i = 0; i < 3; i++) {
      int y = 344 + i * 90;
      bool s = i == u.menuSel, off = !u.count && (i == 0 || i == 2);
      if (s) rrect(1175, y, 620, 76, 18, ACC);
      text(item[i], 1205, y + 49, 32, off ? DIM : i == 2 && !s ? 0xFF7B7B : WHITE, 560);
    }
    button(G_CROSS, 124, 1010); text("Select", 162, 1020, 28, DIM);
    button(G_CIRCLE, 340, 1010); text("Close", 378, 1020, 28, DIM);
    return;
  }
  const char *hint[3] = {u.dnsMode ? "Set DNS" : "Switch", "Save current", u.count && u.fav[u.sel] ? "Unfavorite" : "Favorite"};
  for (int i = 0, x = 124; i < 3; i++) {  // cross, square, triangle
    button((Glyph)i, x, 1010);
    text(hint[i], x + 38, 1020, 28, DIM);
    x += 38 + textWidth(hint[i], 28) + 56;
  }
  const char *key[3] = {"R1", "OPTIONS", "R3"};
  const char *does[3] = {"Add network", "More", u.updateReady ? "Download update" : "Updates"};
  const int box[3] = {76, 130, 76};
  int x = 1820;
  for (int i = 2; i >= 0; i--) x -= box[i] + 14 + textWidth(does[i], 28) + (i ? 40 : 0);
  for (int i = 0; i < 3; i++) {
    int size = i == 1 ? 22 : 24;
    rrect(x, 986, box[i], 48, 24, i == 2 && u.updateReady ? 0x4F7DFF : 0x222B45);
    text(key[i], x + box[i] / 2 - textWidth(key[i], size) / 2, i == 1 ? 1018 : 1019, size, WHITE);
    text(does[i], x + box[i] + 14, 1020, 28, DIM);
    x += box[i] + 14 + textWidth(does[i], 28) + 40;
  }
}

// three pulsing dots at the right end of the message bar; cheap enough for every frame
static void drawSpinner(int frame, int x, int y) {
  rrect(x, y, 92, 44, 8, 0x171E33);
  for (int i = 0; i < 3; i++)
    rrect(x + 10 + i * 28, y + 14, 16, 16, 8, 0xFFC857, (frame / 15) % 3 == i ? 255 : 80);
}

// ---- add network screens --------------------------------------------------
static const char *KB[2][4] = {
  {"1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm._@"},
  {"!@#$%^&*()", "-_=+[]{}\\|", ";:'\",.<>/?", "`~"},
};
static char kbChar(int page, int row, int col, bool shift) {
  char c = KB[page][row][col];
  return shift && c >= 'a' && c <= 'z' ? c - 32 : c;
}

static int scanTextX() { return 960 - (textWidth("Scanning", 44) + 112) / 2; }
static void drawNearby(const Nearby *n, int count, int sel, int scanning) {
  const uint32_t CARD = 0x171E33, ACC = 0x4F7DFF, WHITE = 0xF4F6FF, DIM = 0x8B94B3;
  background();
  text("Add a network", 100, 130, 60, WHITE);
  if (!scanning) text("Pick a password-protected network nearby", 102, 175, 28, DIM);
  else if (count) text("Scanning", 102, 175, 28, DIM);
  if (!count && scanning) text("Scanning", scanTextX(), 500, 44, WHITE);
  else if (!count) text("Nothing found yet. The list refreshes on its own.", 180, 480, 36, DIM);
  int first = sel > 6 ? sel - 6 : 0;
  for (int i = first; i < count && i < first + 7; i++) {
    int y = 215 + (i - first) * 100;
    bool s = i == sel;
    if (s) rrect(96, y - 4, 1728, 96, 26, ACC);
    rrect(100, y, 1720, 88, 22, s ? 0x222C4E : CARD);
    bars(130, y, n[i].percent, WHITE);
    text(n[i].ssid, 208, y + 56, 36, WHITE, 1000);
    text(bandName(n[i].bands), 1300, y + 54, 28, DIM);
    char pct[8]; snprintf(pct, sizeof(pct), "%d%%", n[i].percent);
    text(pct, 1530, y + 54, 28, DIM);
    if (n[i].saved) text("Saved", 1680, y + 54, 26, 0x3DDC97);
  }
  button(G_CROSS, 124, 1010); text("Choose", 162, 1020, 28, DIM);
  button(G_CIRCLE, 340, 1010); text("Back", 378, 1020, 28, DIM);
}

static void drawKeyboard(const char *ssid, const char *pass, int row, int col, int page, bool shift, bool show, const char *error, bool rename = false) {
  const uint32_t CARD = 0x171E33, ACC = 0x4F7DFF, WHITE = 0xF4F6FF, DIM = 0x8B94B3;
  background();
  text(rename ? "Rename" : "Password", 100, 130, 60, WHITE);
  text(ssid, 102, 175, 28, DIM, 1700);
  rrect(100, 210, 1720, 110, 24, CARD);
  char shown[64];
  size_t n = strlen(pass);
  for (size_t i = 0; i < n; i++) shown[i] = show ? pass[i] : '*';
  shown[n] = 0;
  if (n) text(shown, 140, 278, 34, WHITE, 1500);
  else text(rename ? "Leave empty to use the network's own name" : "8 to 63 characters", 140, 278, 34, DIM);
  char cnt[8]; snprintf(cnt, sizeof(cnt), "%d", (int)n);
  text(cnt, 1740, 278, 28, DIM);
  for (int r = 0; r < 4; r++)
    for (int c = 0; KB[page][r][c]; c++) {
      int x = 220 + c * 150, y = 365 + r * 125;
      bool s = r == row && c == col;
      rrect(x, y, 130, 105, 20, s ? ACC : CARD);
      char k[2] = {kbChar(page, r, c, shift), 0};
      text(k, x + 65 - textWidth(k, 46) / 2, y + 68, 46, WHITE);
    }
  if (error[0]) text(error, 220, 905, 30, 0xFF7B7B, 1500);
  button(G_CROSS, 124, 965); text("Type", 162, 975, 28, DIM);
  button(G_SQUARE, 290, 965); text("Delete", 328, 975, 28, DIM);
  button(G_TRIANGLE, 488, 965); text("Space", 526, 975, 28, DIM);
  button(G_CIRCLE, 680, 965); text("Back", 718, 975, 28, DIM);
  text(shift ? "L3: lowercase" : "L3: CAPITALS", 870, 975, 28, DIM);
  text(page ? "R3: letters" : "R3: symbols", 1130, 975, 28, DIM);
  if (!rename) text(show ? "L2: hide" : "L2: show", 1360, 975, 28, DIM);
  rrect(1540, 942, 280, 48, 24, ACC);
  text(rename ? "OPTIONS: save" : "OPTIONS: connect", 1560, 975, 26, WHITE);
}

static const char DNSKEYS[] = "123456789.0<";
static void drawDnsEntry(const char *first, const char *second, int field, int key, const char *error) {
  const uint32_t CARD = 0x171E33, ACC = 0x4F7DFF, WHITE = 0xF4F6FF, DIM = 0x8B94B3;
  background();
  text("Custom DNS", 100, 130, 60, WHITE);
  text("Applies to your current network, and is remembered as a choice", 102, 175, 28, DIM);
  const char *label[2] = {"PRIMARY", "SECONDARY (OPTIONAL)"}, *val[2] = {first, second};
  for (int i = 0; i < 2; i++) {
    int y = 250 + i * 200;
    if (i == field) rrect(96, y - 4, 858, 168, 30, ACC);
    rrect(100, y, 850, 160, 26, CARD);
    text(label[i], 140, y + 48, 24, DIM);
    text(val[i], 140, y + 122, 56, WHITE, 780);
  }
  for (int i = 0; i < 12; i++) {
    int x = 1120 + i % 3 * 230, y = 250 + i / 3 * 140;
    rrect(x, y, 210, 120, 22, i == key ? ACC : CARD);
    char k[4] = {DNSKEYS[i], 0};
    const char *t = DNSKEYS[i] == '<' ? "Del" : k;
    text(t, x + 105 - textWidth(t, 44) / 2, y + 76, 44, WHITE);
  }
  if (error[0]) text(error, 100, 870, 30, 0xFF7B7B, 1700);
  button(G_CROSS, 124, 965); text("Type", 162, 975, 28, DIM);
  button(G_SQUARE, 290, 965); text("Delete", 328, 975, 28, DIM);
  button(G_TRIANGLE, 488, 965); text("Other box", 526, 975, 28, DIM);
  button(G_CIRCLE, 740, 965); text("Cancel", 778, 975, 28, DIM);
  text("OPTIONS: apply", 1560, 975, 26, WHITE);
}

static void drawConnecting(const char *title, const char *ssid) {
  background();
  rrect(460, 380, 1000, 320, 32, 0x171E33);
  text(title, 960 - textWidth(title, 36) / 2, 468, 36, 0x8B94B3);
  int w = textWidth(ssid, 54);
  text(ssid, w < 900 ? 960 - w / 2 : 510, 550, 54, 0xF4F6FF, 900);
}

// where the loading dots go on the "add network" screen: right after the word "Scanning"
static void drawScanDots(int frame, int count) {
  if (count) drawSpinner(frame, 102 + textWidth("Scanning", 28) + 14, 144);
  else drawSpinner(frame, scanTextX() + textWidth("Scanning", 44) + 20, 463);
}
