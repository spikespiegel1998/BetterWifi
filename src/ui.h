// Portable software renderer for the 1920x1080 screen (also used for host previews)
// The look follows the PS4's own Settings screens: blue gradient, light type, a list with a
// white highlight on the selected row. Nothing here is copied from Sony; it is drawn from scratch.
#pragma once
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include "qr_form.h"

// Seasonal build: a few small, static touches (no animation - a moving background and sliding
// highlight were both tried before and found too laggy, so this stays purely cosmetic and static).
// Delete this line after the holidays to go back to the plain look.
#define XMAS 1

#define W 1920
#define H 1080
static uint32_t canvas[W * H];  // what goes to the screen: the moving background with the layer on top
static uint32_t layer[W * H];   // everything the app draws: premultiplied ARGB, see through where nothing is drawn
static FT_Face uiFace;       // light, for most text
static FT_Face uiFaceB;      // regular, for the selected row and titles (falls back to the light one)

static const uint32_t WHITE = 0xFFFFFF, TXT = 0xEEF3FF, DIM = 0xA6B6DA, LINE = 0x5E74AB;
static const uint32_t GOOD = 0x5CE0A8, WARN = 0xFFC857, BAD = 0xFF7B7B;
static const uint32_t SOLID = 0x0B1634;  // dark bars that sit on top of the picture

// While `direct` is set, drawing goes straight onto the finished picture (used for the small things that
// move every frame, like the loading dots) instead of the layer.
static bool direct = false;
struct Direct { Direct() { direct = true; } ~Direct() { direct = false; } };

static inline void blend(int x, int y, uint32_t c, int a) {
  if (x < 0 || y < 0 || x >= W || y >= H || a <= 0) return;
  if (direct) {
    uint32_t &d = canvas[y * W + x];
    if (a >= 255) { d = 0x80000000u | c; return; }
    uint32_t r = (((c >> 16) & 255) * a + ((d >> 16) & 255) * (255 - a)) / 255;
    uint32_t g = (((c >> 8) & 255) * a + ((d >> 8) & 255) * (255 - a)) / 255;
    uint32_t b = ((c & 255) * a + (d & 255) * (255 - a)) / 255;
    d = 0x80000000u | (r << 16) | (g << 8) | b;
    return;
  }
  uint32_t &d = layer[y * W + x];
  if (a >= 255) { d = 0xFF000000u | c; return; }
  uint32_t ia = 255 - a;
  uint32_t oa = a + (d >> 24) * ia / 255;
  uint32_t r = ((c >> 16) & 255) * a / 255 + ((d >> 16) & 255) * ia / 255;
  uint32_t g = ((c >> 8) & 255) * a / 255 + ((d >> 8) & 255) * ia / 255;
  uint32_t b = (c & 255) * a / 255 + (d & 255) * ia / 255;
  d = (oa << 24) | (r << 16) | (g << 8) | b;
}

// ---- the background -------------------------------------------------------------------------
// The picture behind everything: the dark blue slope, a soft light in the top right corner and a few
// silky bands of light. It does not move, so it is worked out once (every 16 pixels, filled in between)
// and kept; putting a screen together is then just copying it and drawing the screen on top.
static uint32_t bgField(float x, float y, float t) {
  float fx = x / W, fy = y / H;
  float tt = 0.78f * fy + 0.22f * fx;                 // darker toward the bottom right
  float r = 26 + (7 - 26) * tt, g = 58 + (15 - 58) * tt, b = 124 + (38 - 124) * tt;
  float cx = 1500 + 110 * sinf(t * 0.11f), cy = 140 + 60 * sinf(t * 0.083f + 1.0f);
  float dx = (x - cx) / 1100.0f, dy = (y - cy) / 800.0f;
  float glow = 1 - sqrtf(dx * dx + dy * dy);          // soft light from the top right
  if (glow > 0) { glow *= glow * (0.42f + 0.05f * sinf(t * 0.19f)); r += 60 * glow; g += 112 * glow; b += 190 * glow; }
  float s1 = sinf(fx * 5.2f + fy * 2.3f + 1.3f * sinf(fy * 3.6f + t * 0.21f) - t * 0.29f);
  float s2 = sinf(fx * 8.1f - fy * 3.3f + 1.1f * sinf(fx * 3.1f + t * 0.16f) + t * 0.23f);
  float band = 0.5f + 0.5f * s1, ridge = 1 - fabsf(s1); ridge *= ridge; ridge *= ridge;   // broad sheen and a narrow bright edge
  float lift = (0.030f + 0.030f * (0.5f + 0.5f * s2)) * band + 0.085f * ridge * (0.55f + 0.45f * s2);
  lift *= 0.55f + 0.45f * (1 - fy);                   // stronger toward the top
  r += 70 * lift * 2.0f; g += 118 * lift * 2.0f; b += 190 * lift * 2.0f;
  int ri = (int)(r < 0 ? 0 : r > 255 ? 255 : r), gi = (int)(g < 0 ? 0 : g > 255 ? 255 : g), bi = (int)(b < 0 ? 0 : b > 255 ? 255 : b);
  return (ri << 16) | (gi << 8) | bi;
}

#define CELL 16
#define GW (W / CELL + 1)
#define GH (H / CELL + 2)
static uint32_t bgFull[W * H];
static inline uint32_t lerpPix(uint32_t a, uint32_t b, uint32_t w) {  // w: 0..256, two channels at a time
  uint32_t rb = (((a & 0xFF00FFu) * (256 - w) + (b & 0xFF00FFu) * w) >> 8) & 0xFF00FFu;
  uint32_t g = (((a & 0x00FF00u) * (256 - w) + (b & 0x00FF00u) * w) >> 8) & 0x00FF00u;
  return rb | g;
}
static void initBackground() {
  static uint32_t grid[GH][W];
  uint32_t col[GW];
  for (int gy = 0; gy < GH; gy++) {
    for (int gx = 0; gx < GW; gx++) col[gx] = bgField((float)(gx * CELL), (float)(gy * CELL), 6.0f);
    for (int x = 0; x < W; x++) grid[gy][x] = lerpPix(col[x / CELL], col[x / CELL + 1], (x % CELL) * 16);
  }
  for (int y = 0; y < H; y++) {
    uint32_t w = (y % CELL) * 16;
    for (int x = 0; x < W; x++) bgFull[y * W + x] = 0x80000000u | (w ? lerpPix(grid[y / CELL][x], grid[y / CELL + 1][x], w) : grid[y / CELL][x]);
  }
}
// background first, then whatever the app drew on the layer
static void composeFrame() {
  for (int y = 0; y < H; y++) {
    const uint32_t *bgr = bgFull + y * W, *l = layer + y * W;
    uint32_t *o = canvas + y * W;
    for (int x = 0; x < W; x++) {
      uint32_t p = l[x], la = p >> 24;
      if (!la) { o[x] = bgr[x]; continue; }
      if (la == 255) { o[x] = 0x80000000u | (p & 0xFFFFFFu); continue; }
      uint32_t bg = bgr[x] & 0xFFFFFFu;
      uint32_t inv = ((255 - la) * 257) >> 8;
      uint32_t rbp = (((bg & 0xFF00FFu) * inv) >> 8) & 0xFF00FFu, gp = (((bg & 0x00FF00u) * inv) >> 8) & 0x00FF00u;
      o[x] = 0x80000000u | ((p & 0xFFFFFFu) + (rbp | gp));
    }
  }
}
// start a fresh drawing: nothing on the layer yet
static void background() { memset(layer, 0, sizeof(layer)); }

// a horizontal run of one colour (clipped)
static void span(int x, int y, int w, uint32_t c, int a) {
  if (y < 0 || y >= H || a <= 0) return;
  if (x < 0) { w += x; x = 0; }
  if (x + w > W) w = W - x;
  if (w <= 0) return;
  if (a >= 255 && !direct) { uint32_t *p = layer + y * W + x, v = 0xFF000000u | c; for (int i = 0; i < w; i++) p[i] = v; return; }
  for (int i = 0; i < w; i++) blend(x + i, y, c, a);
}
// anti-aliased rounded rectangle: only the corners need per-pixel coverage, the rest is filled in runs
static void rrect(int x, int y, int w, int h, int rad, uint32_t c, int a = 255) {
  for (int j = 0; j < h; j++) {
    float dy = j < rad ? rad - j - 0.5f : (j >= h - rad ? j - (h - rad) + 0.5f : 0);
    int cz = dy > 0 ? rad : 0;  // columns at each end that belong to a corner
    if (cz * 2 > w) cz = w / 2;
    for (int i = 0; i < cz; i++) {
      float dx = rad - i - 0.5f;
      float cov = rad + 0.5f - sqrtf(dx * dx + dy * dy);
      if (cov > 1) cov = 1;
      if (cov > 0) { int aa = (int)(a * cov); blend(x + i, y + j, c, aa); blend(x + w - 1 - i, y + j, c, aa); }
    }
    span(x + cz, y + j, w - 2 * cz, c, a);
  }
}
// distance from a point to the edge of a rounded rectangle centered on the origin (negative inside)
static float sdRound(float px, float py, float hw, float hh, float r) {
  float qx = fabsf(px) - hw + r, qy = fabsf(py) - hh + r;
  float ox = fmaxf(qx, 0), oy = fmaxf(qy, 0);
  float len = (ox == 0 || oy == 0) ? ox + oy : sqrtf(ox * ox + oy * oy);  // only the corners need a square root
  return len + fminf(fmaxf(qx, qy), 0) - r;
}
// thin outline of a rounded rectangle: only the pixels near the edge are looked at
static void ring(int x, int y, int w, int h, int rad, float thick, uint32_t c, int a = 255) {
  const int B = (int)thick + 2;
  auto pix = [&](int i, int j) {
    float d = sdRound(i + 0.5f - w / 2.0f, j + 0.5f - h / 2.0f, w / 2.0f, h / 2.0f, rad);
    float cov = thick / 2 + 0.5f - fabsf(d + thick / 2);
    if (cov > 0) blend(x + i, y + j, c, (int)(a * (cov > 1 ? 1 : cov)));
  };
  for (int j = -1; j <= h; j++) {
    bool rim = j <= B || j >= h - 1 - B;                           // along the top or bottom edge
    int zone = (j < rad + B || j >= h - rad - B) ? rad + B : B;     // how far in from each side the edge can be
    if (rim || 2 * zone + 2 >= w + 2) { for (int i = -1; i <= w; i++) pix(i, j); }
    else {
      for (int i = -1; i <= zone; i++) pix(i, j);
      for (int i = w - 1 - zone; i <= w; i++) pix(i, j);
    }
  }
}
// the selected row: a pale glass fill, a bright edge and a soft glow around it
static float selAlpha(float d) {
  if (d > 0) return 0.30f * expf(-d / 6.5f) * (d < 1 ? d : 1);
  float fill = 0.17f * (d < -0.5f ? 1 : 0.5f - d);
  float edge = 2.0f - fabsf(d + 2.0f); edge = edge < 0 ? 0 : edge > 1 ? 1 : edge;
  return fmaxf(fill, 0.95f * edge);
}
static void select_(int x, int y, int w, int h, int rad) {
  const int G = 20;
  for (int j = -G; j < h + G; j++) {
    float py = j + 0.5f - h / 2.0f;
    int lo = -G, hi = w + G;
    if (rad >= 5 && w > 2 * rad + 2) {  // between the rounded ends the distance only depends on the row
      float a = selAlpha(fabsf(py) - h / 2.0f);
      if (a > 0.004f) span(x + rad, y + j, w - 2 * rad, WHITE, (int)(255 * (a > 1 ? 1 : a)));
      for (int i = -G; i < rad; i++) {
        float d = sdRound(i + 0.5f - w / 2.0f, py, w / 2.0f, h / 2.0f, rad);
        if (d > G) continue;
        float aa = selAlpha(d);
        if (aa > 0.004f) { int v = (int)(255 * (aa > 1 ? 1 : aa)); blend(x + i, y + j, WHITE, v); }
      }
      for (int i = w - rad; i < w + G; i++) {
        float d = sdRound(i + 0.5f - w / 2.0f, py, w / 2.0f, h / 2.0f, rad);
        if (d > G) continue;
        float aa = selAlpha(d);
        if (aa > 0.004f) { int v = (int)(255 * (aa > 1 ? 1 : aa)); blend(x + i, y + j, WHITE, v); }
      }
      continue;
    }
    for (int i = lo; i < hi; i++) {
      float d = sdRound(i + 0.5f - w / 2.0f, py, w / 2.0f, h / 2.0f, rad);
      if (d > G) continue;
      float a = selAlpha(d);
      if (a > 0.004f) blend(x + i, y + j, WHITE, (int)(255 * (a > 1 ? 1 : a)));
    }
  }
}
static void hline(int x, int y, int w, uint32_t c, int a) { for (int i = 0; i < w; i++) blend(x + i, y, c, a); }

static int nextCp(const unsigned char *&s) {
  int c = *s++, n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
  if (n) c &= 0x3F >> n;
  while (n-- && (*s & 0xC0) == 0x80) c = (c << 6) | (*s++ & 0x3F);
  return c;
}
static FT_Face faceOf(bool bold) { return bold && uiFaceB ? uiFaceB : uiFace; }
// Letters are drawn many times with the same size: keep each one's picture and width after the first time.
struct Glyph1 { int key; int w, h, left, top, adv; unsigned char *bits; };
#define GCACHE 2048
static Glyph1 gcache[GCACHE];
static const Glyph1 *glyphOf(FT_Face f, bool bold, int size, int cp) {
  int key = (bold ? 1 << 30 : 0) | (size << 21) | cp;  // size < 512, cp < 2^21
  unsigned h = ((unsigned)key * 2654435761u) >> 21;
  for (int n = 0; n < GCACHE; n++, h = (h + 1) % GCACHE) {
    Glyph1 &g = gcache[h];
    if (g.key == key + 1) return &g;
    if (!g.key) {
      FT_Set_Pixel_Sizes(f, 0, size);
      if (FT_Load_Char(f, cp, FT_LOAD_RENDER)) return NULL;
      FT_GlyphSlot s = f->glyph;
      g.key = key + 1; g.w = s->bitmap.width; g.h = s->bitmap.rows; g.left = s->bitmap_left; g.top = s->bitmap_top; g.adv = s->advance.x >> 6;
      g.bits = NULL;
      if (g.w && g.h) {
        g.bits = (unsigned char *)malloc(g.w * g.h);
        if (g.bits) for (int j = 0; j < g.h; j++) memcpy(g.bits + j * g.w, s->bitmap.buffer + j * s->bitmap.pitch, g.w);
        else g.w = g.h = 0;
      }
      return &g;
    }
  }
  return NULL;
}
static int textWidth(const char *str, int size, bool bold = false) {
  FT_Face f = faceOf(bold);
  int w = 0;
  for (const unsigned char *s = (const unsigned char *)str; *s;) {
    const Glyph1 *g = glyphOf(f, bold && uiFaceB, size, nextCp(s));
    if (g) w += g->adv;
  }
  return w;
}
// y is the baseline; text wider than maxW is cut off
static void text(const char *str, int x, int y, int size, uint32_t c, int maxW = W, bool bold = false) {
  FT_Face f = faceOf(bold);
  int start = x;
  for (const unsigned char *s = (const unsigned char *)str; *s;) {
    const Glyph1 *g = glyphOf(f, bold && uiFaceB, size, nextCp(s));
    if (!g) continue;
    if (x - start + g->adv > maxW) break;
    for (int j = 0; j < g->h; j++) {
      const unsigned char *row = g->bits + j * g->w;
      for (int i = 0; i < g->w; i++) if (row[i]) blend(x + g->left + i, y - g->top + j, c, row[i]);
    }
    x += g->adv;
  }
}
static void textRight(const char *str, int right, int y, int size, uint32_t c, int maxW = W, bool bold = false) {
  int w = textWidth(str, size, bold);
  if (w > maxW) w = maxW;
  text(str, right - w, y, size, c, maxW, bold);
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
static void disc(float cx, float cy, float r, uint32_t c) {
  for (int y = (int)(cy - r - 1); y <= cy + r + 1; y++)
    for (int x = (int)(cx - r - 1); x <= cx + r + 1; x++) {
      float cov = r + 0.5f - hypotf(x + 0.5f - cx, y + 0.5f - cy);
      if (cov > 0) blend(x, y, c, (int)(255 * (cov > 1 ? 1 : cov)));
    }
}
// part of a circle outline, angles in degrees (0 = right, 90 = down)
static void arc(float cx, float cy, float r, float a0, float a1, float t, uint32_t c) {
  const int n = 28;
  for (int i = 0; i < n; i++) {
    float p = (a0 + (a1 - a0) * i / n) * 0.0174533f, q = (a0 + (a1 - a0) * (i + 1) / n) * 0.0174533f;
    line(cx + cosf(p) * r, cy + sinf(p) * r, cx + cosf(q) * r, cy + sinf(q) * r, t, c);
  }
}

enum Glyph { G_CROSS, G_SQUARE, G_TRIANGLE, G_CIRCLE };
static void button(Glyph g, int cx, int cy) {
  ring(cx - 24, cy - 24, 48, 48, 24, 2.2f, WHITE, 200);
  const uint32_t c = WHITE;
  if (g == G_CROSS) { line(cx - 9, cy - 9, cx + 9, cy + 9, 3.4f, c); line(cx + 9, cy - 9, cx - 9, cy + 9, 3.4f, c); }
  if (g == G_SQUARE) { line(cx - 9, cy - 9, cx + 9, cy - 9, 3.4f, c); line(cx + 9, cy - 9, cx + 9, cy + 9, 3.4f, c);
    line(cx + 9, cy + 9, cx - 9, cy + 9, 3.4f, c); line(cx - 9, cy + 9, cx - 9, cy - 9, 3.4f, c); }
  if (g == G_TRIANGLE) { line(cx, cy - 12, cx + 12, cy + 9, 3.4f, c); line(cx + 12, cy + 9, cx - 12, cy + 9, 3.4f, c); line(cx - 12, cy + 9, cx, cy - 12, 3.4f, c); }
  if (g == G_CIRCLE) arc(cx, cy, 11, 0, 360, 3.4f, c);
}
// a shoulder button or Options, in a small outlined pill
static void pill(int x, int y, int w, const char *label, int size, bool lit = false) {
  rrect(x, y, w, 48, 24, WHITE, lit ? 70 : 28);
  ring(x, y, w, 48, 24, 2.0f, WHITE, lit ? 255 : 170);
  text(label, x + w / 2 - textWidth(label, size, true) / 2, y + 32, size, WHITE, W, true);
}

struct Nearby { char ssid[33]; int percent, bands, saved; };
static const char *bandName(int b) { return b == 3 ? "2.4 + 5 GHz" : b == 2 ? "5 GHz" : b == 1 ? "2.4 GHz" : ""; }
static void bars(int x, int y, int p, uint32_t on) {
  int lit = p > 75 ? 4 : p > 50 ? 3 : p > 25 ? 2 : p > 0 ? 1 : 0;
  for (int b = 0; b < 4; b++) rrect(x + b * 11, y + 38 - b * 8, 8, 12 + b * 8, 3, b < lit ? on : 0x7F92C4, b < lit ? 255 : 90);
}
// a network jack, for the cable entry
static void jack(int cx, int cy, uint32_t c) {
  const float t = 3.0f;
  float px[8] = {-18, 18, 18, 9, 9, -9, -9, -18}, py[8] = {-12, -12, 5, 5, 13, 13, 5, 5};
  for (int i = 0; i < 8; i++) line(cx + px[i], cy + py[i], cx + px[(i + 1) % 8], cy + py[(i + 1) % 8], t, c);
  for (int i = 0; i < 4; i++) line(cx - 9 + i * 6, cy - 12, cx - 9 + i * 6, cy - 4, 2.6f, c);
}
// five pointed star: filled when a favorite, a thin outline when not
static void star(int cx, int cy, bool filled) {
  float px[10], py[10];
  for (int i = 0; i < 10; i++) {
    float an = -1.5708f + i * 0.628319f, r = i & 1 ? 8.5f : 19;
    px[i] = cx + cosf(an) * r; py[i] = cy + sinf(an) * r;
  }
  if (!filled) {
    for (int i = 0; i < 10; i++) line(px[i], py[i], px[(i + 1) % 10], py[(i + 1) % 10], 2.3f, DIM);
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
      if (hits) blend(x, y, WARN, 255 * hits / 9);
    }
}

// Title block shared by every screen: the title and a line of small print.
static void header(const char *title, const char *sub, uint32_t subColor = DIM) {
  text(title, 100, 136, 58, WHITE, 1400, true);
  if (sub && sub[0]) text(sub, 102, 182, 28, subColor, 1600);
  hline(100, 206, 1720, LINE, 90);
#ifdef XMAS
  static const uint32_t XC[3] = {0xD8453A, 0x3FA66B, 0xE8C34C};
  for (int x = 112; x < 1810; x += 30) disc((float)x, 206, 2.6f, XC[(x / 30) % 3]);
#endif
}

// The message bar can fade out: keep the strip with and without it, and mix the two.
#define BAR_Y 884
#define BAR_H 68
static uint32_t barUnder[W * BAR_H], barOver[W * BAR_H];
static int barAlpha = 255;  // 255 = fully visible
static void fadeBar() {
  for (int i = 0; i < W * BAR_H; i++) {
    uint32_t a = barUnder[i], b = barOver[i], out = 0;
    for (int s = 0; s <= 24; s += 8)
      out |= ((((a >> s) & 255) * (255 - barAlpha) + ((b >> s) & 255) * barAlpha) / 255) << s;
    layer[BAR_Y * W + i] = out;
  }
}

struct UiState {
  int bands[10];
  int fav[10];
  int wired[10];                       // 1 = this entry is the cable, not a Wi-Fi network
  int count, sel;
  const char *names[10];
  int connected;                       // index of the network in use, or -1
  int signal[10];                      // strength in percent, 0 = not seen
  int scanned;                         // a scan has completed
  int online, onCable;                 // the PS4 has an address, and it is on the cable
  const char *ssid, *ip;               // live connection ("" if none)
  const char *rowLabel[3], *rowValue[3];  // details of the selected entry
  const char *dnsChoice, *msg;
  const char *realName;                // the network's own name, if the selected one was renamed
  int tone;                            // 0 info, 1 good, 2 problem, 3 working
  int menu, menuSel, menuConfirm;      // the Options panel
  const char *forgetText;              // third item of the Options panel
  const char *update;                  // notice about a newer release, or ""
  int updateReady;                     // a newer release can be downloaded; 2 = and it has notes to read
  int dnsMode;                         // Cross sets the DNS instead of switching
};

static void drawUi(const UiState &u) {
  char buf[200];
  background();
  header("Networks", u.update && u.update[0] ? u.update : "Connect to Wi-Fi/Lan, view available networks, and manage settings for joining networks and nearby hotspots.", u.update && u.update[0] ? WARN : DIM);

  // what the PS4 is connected to now, top right
  if (u.online) snprintf(buf, sizeof(buf), "%.32s    %s", u.onCable ? "Wired" : u.ssid, u.ip);
  else snprintf(buf, sizeof(buf), "Not connected");
  textRight(buf, 1820, 132, 30, TXT, 900);
  disc(1820 - textWidth(buf, 30) - 28, 121, 8, u.online ? GOOD : BAD);

  if (!u.count) {
    rrect(100, 240, 1000, 560, 22, 0x050B1E, 90);
    text("Nothing saved yet", 160, 480, 46, WHITE, 900, true);
    text("Press R1 to add a Wi-Fi network, or Square to save", 160, 545, 28, DIM, 900);
    text("the connection this PS4 is using now.", 160, 585, 28, DIM, 900);
  }
  // the list scrolls and the highlight slides, so rows are placed by a fractional position
  int first = u.sel > 5 ? u.sel - 5 : 0;
  if (u.count) select_(100, 236 + (u.sel - first) * 94, 1000, 84, 20);
  for (int i = first; i < u.count && i < first + 6; i++) {
    int y = 236 + (i - first) * 94;
    bool s = i == u.sel;
    if (i + 1 < u.count && i + 1 != u.sel && i != u.sel) hline(132, y + 89, 936, LINE, 70);
    int p = u.signal[i];
    bool away = !u.wired[i] && u.scanned && !p && i != u.connected;
    uint32_t ink = away ? DIM : s ? WHITE : TXT;
    if (u.wired[i]) jack(158, y + 42, ink); else bars(136, y + 14, p, ink);
    text(u.names[i], 214, y + 54, 36, ink, 470, s);
    if (!u.wired[i]) star(722, y + 43, u.fav[i]);
    if (i == u.connected) {
      textRight("Connected", 1060, y + 52, 26, GOOD);
      disc(1060 - textWidth("Connected", 26) - 22, y + 43, 7, GOOD);
    } else if (u.wired[i]) textRight("Cable", 1060, y + 52, 26, DIM);
    else if (away) textRight("Not in range", 1060, y + 52, 26, DIM);
    else textRight(bandName(u.bands[i]), 1060, y + 52, 26, DIM, 180);
  }
  if (u.count > 6) {
    snprintf(buf, sizeof(buf), "%d of %d", u.sel + 1, u.count);
    text(buf, 100, 842, 24, DIM);
  }

  // right side: either the Options panel, or the details of the selected entry
  if (u.menu) {
    const char *item[3] = {"Rename", "Custom DNS", u.forgetText};
    rrect(1150, 236, 670, 590, 22, 0x050B1E, 120);
    text(u.count ? u.names[u.sel] : "Options", 1190, 300, 38, WHITE, 590, true);
    hline(1190, 330, 590, LINE, 100);
    for (int i = 0; i < 3; i++) {
      int y = 356 + i * 100;
      bool s = i == u.menuSel, off = !u.count && (i == 0 || i == 2);
      if (s) select_(1172, y, 626, 84, 20);
      text(item[i], 1210, y + 54, 34, off ? DIM : i == 2 && !s ? BAD : WHITE, 560, s);
    }
    button(G_CROSS, 124, 1010); text("Select", 162, 1020, 28, TXT);
    button(G_CIRCLE, 340, 1010); text("Close", 378, 1020, 28, TXT);
    return;
  }
  rrect(1150, 236, 670, 590, 22, 0x050B1E, 100);
  if (u.count) {
    text(u.names[u.sel], 1190, 300, 38, WHITE, 590, true);
    if (u.realName) text(u.realName, 1192, 328, 22, DIM, 590);
    hline(1190, 340, 590, LINE, 100);
    for (int i = 0; i < 3; i++) {
      int y = 352 + i * 76;
      text(u.rowLabel[i], 1190, y + 46, 24, DIM, 345);
      textRight(u.rowValue[i], 1780, y + 46, 30, WHITE, 240);
      hline(1190, y + 75, 590, LINE, 60);
    }
  }
  // DNS picker
  if (u.dnsMode) select_(1172, 618, 626, 168, 20);
  text("DNS  (LEFT / RIGHT)", 1210, 664, 24, DIM);
  text("<", 1210, 744, 38, u.dnsMode ? WHITE : DIM);
  text(u.dnsChoice, 1262, 741, 29, WHITE, 470, u.dnsMode);
  textRight(">", 1768, 744, 38, u.dnsMode ? WHITE : DIM);

  uint32_t tone = u.tone == 1 ? GOOD : u.tone == 2 ? BAD : u.tone == 3 ? WARN : 0x7EA8FF;
  if (u.msg[0]) {
    memcpy(barUnder, layer + BAR_Y * W, sizeof(barUnder));
    rrect(100, 884, 1720, 68, 20, SOLID);
    ring(100, 884, 1720, 68, 20, 1.6f, WHITE, 60);
    rrect(122, 900, 7, 36, 3, tone);
    text(u.msg, 152, 929, 28, WHITE, 1540);
    memcpy(barOver, layer + BAR_Y * W, sizeof(barOver));
    if (barAlpha < 255) fadeBar();
  }

  const char *hint[3] = {u.dnsMode ? "Set DNS" : "Switch", "Save current", u.count && u.fav[u.sel] ? "Unfavorite" : "Favorite"};
  for (int i = 0, x = 124; i < 3; i++) {  // cross, square, triangle
    if (i == 2 && (!u.count || u.wired[u.sel])) break;  // nothing to favorite, or the cable
    button((Glyph)i, x, 1010);
    text(hint[i], x + 38, 1020, 28, TXT);
    x += 38 + textWidth(hint[i], 28) + 56;
  }
  const char *key[3] = {"R1", "OPTIONS", "R3"};
  const char *does[3] = {"Add network", "More", u.updateReady == 2 ? "What's new" : u.updateReady ? "Download update" : "Updates"};
  const int box[3] = {76, 130, 76};
  int x = 1820;
  for (int i = 2; i >= 0; i--) x -= box[i] + 14 + textWidth(does[i], 28) + (i ? 40 : 0);
  for (int i = 0; i < 3; i++) {
    pill(x, 986, box[i], key[i], i == 1 ? 21 : 24, i == 2 && u.updateReady);
    text(does[i], x + box[i] + 14, 1020, 28, TXT);
    x += box[i] + 14 + textWidth(does[i], 28) + 40;
  }
}

// three pulsing dots at the right end of the message bar; cheap enough for every frame
static void drawSpinner(int frame, int x, int y) {
  rrect(x, y, 92, 44, 8, SOLID);
  for (int i = 0; i < 3; i++)
    rrect(x + 10 + i * 28, y + 14, 16, 16, 8, WARN, (frame / 15) % 3 == i ? 255 : 80);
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
  background();
  header("Add a network", !scanning ? "Pick a password-protected network nearby" : count ? "Scanning" : "");
  if (!count && scanning) text("Scanning", scanTextX(), 500, 44, WHITE);
  else if (!count) text("Nothing found yet. The list refreshes on its own.", 180, 480, 36, DIM);
  int first = sel > 6 ? sel - 6 : 0;
  if (count) select_(100, 232 + (sel - first) * 96, 1720, 84, 20);
  for (int i = first; i < count && i < first + 7; i++) {
    int y = 232 + (i - first) * 96;
    bool s = i == sel;
    if (i != sel && i + 1 != sel) hline(132, y + 89, 1656, LINE, 60);
    bars(136, y + 14, n[i].percent, s ? WHITE : TXT);
    text(n[i].ssid, 214, y + 54, 36, s ? WHITE : TXT, 1000, s);
    text(bandName(n[i].bands), 1300, y + 53, 27, DIM);
    char pct[8]; snprintf(pct, sizeof(pct), "%d%%", n[i].percent);
    text(pct, 1530, y + 53, 27, DIM);
    if (n[i].saved) text("Saved", 1680, y + 53, 26, GOOD);
  }
  button(G_CROSS, 124, 1010); text("Choose", 162, 1020, 28, TXT);
  button(G_CIRCLE, 340, 1010); text("Back", 378, 1020, 28, TXT);
}

static void drawKeyboard(const char *ssid, const char *pass, int row, int col, int page, bool shift, bool show, const char *error, bool rename = false) {
  background();
  header(rename ? "Rename" : "Password", ssid);
  rrect(100, 232, 1720, 104, 22, 0x050B1E, 120);
  ring(100, 232, 1720, 104, 22, 2.0f, WHITE, 150);
  char shown[64];
  size_t n = strlen(pass);
  for (size_t i = 0; i < n; i++) shown[i] = show ? pass[i] : '*';
  shown[n] = 0;
  if (n) text(shown, 140, 298, 36, WHITE, 1500);
  else text(rename ? "Leave empty to use the network's own name" : "8 to 63 characters", 140, 298, 36, DIM);
  char cnt[8]; snprintf(cnt, sizeof(cnt), "%d", (int)n);
  textRight(cnt, 1780, 298, 28, DIM);
  for (int r = 0; r < 4; r++)
    for (int c = 0; KB[page][r][c]; c++) {
      int x = 220 + c * 150, y = 380 + r * 118;
      bool s = r == row && c == col;
      if (s) select_(x, y, 130, 98, 18);
      else { rrect(x, y, 130, 98, 18, 0x050B1E, 110); ring(x, y, 130, 98, 18, 1.4f, WHITE, 50); }
      char k[2] = {kbChar(page, r, c, shift), 0};
      text(k, x + 65 - textWidth(k, 46, s) / 2, y + 64, 46, WHITE, W, s);
    }
  if (error[0]) text(error, 220, 880, 30, BAD, 1500);
  button(G_CROSS, 124, 965); text("Type", 162, 975, 28, TXT);
  button(G_SQUARE, 290, 965); text("Delete", 328, 975, 28, TXT);
  button(G_TRIANGLE, 488, 965); text("Space", 526, 975, 28, TXT);
  button(G_CIRCLE, 680, 965); text("Back", 718, 975, 28, TXT);
  text(shift ? "L3: lowercase" : "L3: CAPITALS", 870, 975, 27, DIM);
  text(page ? "R3: letters" : "R3: symbols", 1130, 975, 27, DIM);
  if (!rename) text(show ? "L2: hide" : "L2: show", 1350, 975, 27, DIM);
  pill(1500, 942, 320, rename ? "OPTIONS: save" : "OPTIONS: connect", 25, true);
}

static const char DNSKEYS[] = "123456789.0<";
static void drawDnsEntry(const char *first, const char *second, int field, int key, const char *error) {
  background();
  header("Custom DNS", "Applies to your current connection, and is remembered as a choice");
  const char *label[2] = {"PRIMARY", "SECONDARY (OPTIONAL)"}, *val[2] = {first, second};
  for (int i = 0; i < 2; i++) {
    int y = 250 + i * 200;
    rrect(100, y, 850, 160, 22, 0x050B1E, 120);
    if (i == field) select_(100, y, 850, 160, 22); else ring(100, y, 850, 160, 22, 1.4f, WHITE, 50);
    text(label[i], 140, y + 48, 24, DIM);
    text(val[i], 140, y + 122, 56, WHITE, 780, i == field);
  }
  for (int i = 0; i < 12; i++) {
    int x = 1120 + i % 3 * 230, y = 250 + i / 3 * 140;
    if (i == key) select_(x, y, 210, 120, 20);
    else { rrect(x, y, 210, 120, 20, 0x050B1E, 110); ring(x, y, 210, 120, 20, 1.4f, WHITE, 50); }
    char k[4] = {DNSKEYS[i], 0};
    const char *t = DNSKEYS[i] == '<' ? "Del" : k;
    text(t, x + 105 - textWidth(t, 44, i == key) / 2, y + 76, 44, WHITE, W, i == key);
  }
  if (error[0]) text(error, 100, 870, 30, BAD, 1700);
  button(G_CROSS, 124, 965); text("Type", 162, 975, 28, TXT);
  button(G_SQUARE, 290, 965); text("Delete", 328, 975, 28, TXT);
  button(G_TRIANGLE, 488, 965); text("Other box", 526, 975, 28, TXT);
  button(G_CIRCLE, 740, 965); text("Cancel", 778, 975, 28, TXT);
  pill(1560, 942, 260, "OPTIONS: apply", 25, true);
}

static void drawConnecting(const char *title, const char *ssid) {
  background();
  rrect(460, 380, 1000, 320, 28, SOLID);
  ring(460, 380, 1000, 320, 28, 1.8f, WHITE, 70);
  text(title, 960 - textWidth(title, 36) / 2, 468, 36, DIM);
  int w = textWidth(ssid, 54, true);
  text(ssid, w < 900 ? 960 - w / 2 : 510, 550, 54, WHITE, 900, true);
}

// ---- "What's new": the notes of a newer release, wrapped to fit and scrolled by whole lines
struct NoteLine { const char *p; int len, kind; };  // kind: 0 text, 1 first line of a bullet, 2 rest of a bullet, 3 heading, 4 gap
#define NOTE_SIZE 32
#define NOTE_MAX 200
#define NOTE_AREA 570   // height the lines can use inside the panel
static int noteWidth(const char *s, int n, int size, bool bold) {
  FT_Face f = faceOf(bold);
  FT_Set_Pixel_Sizes(f, 0, size);
  int w = 0;
  const unsigned char *e = (const unsigned char *)s + n;
  for (const unsigned char *p = (const unsigned char *)s; p < e;)
    if (!FT_Load_Char(f, nextCp(p), FT_LOAD_DEFAULT)) w += f->glyph->advance.x >> 6;
  return w;
}
static int noteHeight(int kind) { return kind == 4 ? 26 : kind == 3 ? 60 : 46; }
static int wrapNotes(const char *s, NoteLine *out, int max, int width = 1540) {
  int n = 0;
  while (*s && n < max) {
    const char *e = strchr(s, '\n');
    int len = e ? (int)(e - s) : (int)strlen(s);
    const char *p = s;
    int kind = 0, indent = 0;
    if (!len) { if (n) out[n++] = {p, 0, 4}; }
    else {
      if (len > 1 && p[0] == '-' && p[1] == ' ') { p += 2; len -= 2; kind = 1; indent = 36; }
      else if (p[0] == '#') { while (len && *p == '#') { p++; len--; } while (len && *p == ' ') { p++; len--; } kind = 3; }
      bool first = true;
      while (len > 0 && n < max) {
        int fit = 0, brk = -1, w = 0;
        FT_Face f = faceOf(kind == 3);
        FT_Set_Pixel_Sizes(f, 0, kind == 3 ? 38 : NOTE_SIZE);
        for (const unsigned char *q = (const unsigned char *)p; q < (const unsigned char *)p + len;) {
          const unsigned char *at = q;
          if (FT_Load_Char(f, nextCp(q), FT_LOAD_DEFAULT)) continue;
          w += f->glyph->advance.x >> 6;
          if (w > width - indent && fit) break;
          fit = (int)(q - (const unsigned char *)p);
          if (*at == ' ') brk = (int)(at - (const unsigned char *)p);
        }
        int cut = fit;
        if (fit < len && brk > 0) cut = brk;
        out[n++] = {p, cut, kind == 3 ? 3 : kind ? (first ? 1 : 2) : 0};
        first = false;
        p += cut; len -= cut;
        while (len > 0 && *p == ' ') { p++; len--; }
      }
    }
    s = e ? e + 1 : s + (e ? 0 : strlen(s));
  }
  while (n && out[n - 1].kind == 4) n--;
  return n;
}
// the first line to show when scrolled all the way down
static int notesMaxTop(const NoteLine *l, int n) {
  int h = 0, t = n;
  while (t > 0 && h + noteHeight(l[t - 1].kind) <= NOTE_AREA) h += noteHeight(l[--t].kind);
  return t;
}
static void drawWhatsNew(const char *tag, const char *notes, int top) {
  static NoteLine l[NOTE_MAX];
  int n = wrapNotes(notes, l, NOTE_MAX);
  int maxTop = notesMaxTop(l, n);
  if (top > maxTop) top = maxTop;
  background();
  char title[48];
  snprintf(title, sizeof(title), "What's new in %s", tag);
  header(title, "Read what changed, then download the update when you are ready.");
  rrect(100, 232, 1720, 610, 22, 0x050B1E, 120);
  ring(100, 232, 1720, 610, 22, 1.4f, WHITE, 50);
  int y = 232 + 20;
  for (int i = top; i < n; i++) {
    int h = noteHeight(l[i].kind);
    if (y - (232 + 20) + h > NOTE_AREA) break;
    char buf[400];
    int len = l[i].len < (int)sizeof(buf) - 1 ? l[i].len : (int)sizeof(buf) - 1;
    memcpy(buf, l[i].p, len); buf[len] = 0;
    if (l[i].kind == 3) text(buf, 140, y + 44, 38, WHITE, 1560, true);
    else if (l[i].kind) {
      if (l[i].kind == 1) disc(152, y + 25, 5, WHITE);
      text(buf, 176, y + 34, NOTE_SIZE, TXT, 1540);
    } else if (l[i].kind == 0) text(buf, 140, y + 34, NOTE_SIZE, TXT, 1560);
    y += h;
  }
  if (maxTop > 0) {  // scroll bar
    int track = 570, thumb = track * 3 / (3 + maxTop);
    if (thumb < 48) thumb = 48;
    int ty = 252 + (track - thumb) * top / maxTop;
    rrect(1792, 252, 6, track, 3, WHITE, 40);
    rrect(1792, ty, 6, thumb, 3, WHITE, 200);
  }
  button(G_CROSS, 124, 1010); text("Download", 162, 1020, 28, TXT);
  button(G_CIRCLE, 394, 1010); text("Not now", 432, 1020, 28, TXT);
  if (maxTop > 0) { pill(1560, 986, 170, "UP / DOWN", 22); text("Scroll", 1744, 1020, 28, TXT); }
}

// a QR code from qr_form.h's bit-packed modules, with its required white quiet zone
static void drawQr(int x, int y, int px) {
  const int quiet = 4 * px, side = QR_N * px;
  rrect(x - quiet, y - quiet, side + 2 * quiet, side + 2 * quiet, 10, WHITE);
  for (int ry = 0; ry < QR_N; ry++) {
    uint64_t row = qrRows[ry];
    for (int rx = 0; rx < QR_N;) {
      if (!((row >> rx) & 1ULL)) { rx++; continue; }
      int start = rx;
      while (rx < QR_N && ((row >> rx) & 1ULL)) rx++;
      rrect(x + start * px, y + ry * px, (rx - start) * px, px, 0, 0x111111);
    }
  }
}

// ---- Holiday "what's new": shown once the first time a new version is opened
static void drawChristmas() {
  background();
  header("Merry Christmas from BetterWifi!", "Thanks for using the app this year. Here is what changed, and a way to tell me what you want next.");

  rrect(100, 232, 1720, 610, 22, 0x050B1E, 120);
  ring(100, 232, 1720, 610, 22, 1.4f, WHITE, 50);

  text("What's in this update", 140, 300, 38, WHITE, 800, true);
  hline(140, 332, 800, LINE, 90);
  static const char *lines[] = {
    "- A few small holiday touches, just for December",
    "- This screen, so you don't miss what's new",
    "- The usual bug fixes and small improvements",
  };
  int ly = 382;
  for (unsigned i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) { text(lines[i], 140, ly, 30, TXT, 800); ly += 54; }
  text("Happy holidays, and thanks for flying BetterWifi!", 140, ly + 36, 26, DIM, 800);

  text("Got feedback, or found a bug?", 1020, 300, 34, WHITE, 760, true);
  text("Scan with your phone to open the form", 1020, 334, 24, DIM, 760);
  drawQr(1020 + (760 - QR_N * 8) / 2, 388, 8);
  text("Or go to:", 1020, 780, 22, DIM, 760);
  text("https://docs.google.com/forms/d/", 1020, 806, 21, TXT, 760);
  text("1AdT_9NX1Jzbo-OvjPmWUq82sSXYF0OkJC4HeRKzOcL0/viewform", 1020, 830, 21, TXT, 760);

  button(G_CIRCLE, 124, 1010); text("Close", 162, 1020, 28, TXT);
}

// where the loading dots go on the "add network" screen: right after the word "Scanning"
static void drawScanDots(int frame, int count) {
  if (count) drawSpinner(frame, 102 + textWidth("Scanning", 28) + 14, 152);
  else drawSpinner(frame, scanTextX() + textWidth("Scanning", 44) + 20, 463);
}
