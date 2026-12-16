// Reading and comparing release versions (kept apart so it can be tested on a computer)
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

// "v1.02", "1.02" and "v1.0.2" all give 102. 0 means unreadable.
static int verNumber(const char *t) {
  int a = 0, b = 0, c = 0;
  if (*t == 'v') t++;
  int n = sscanf(t, "%d.%d.%d", &a, &b, &c);
  if (n < 2 || a < 0 || a > 99 || b < 0 || b > 99 || c < 0 || c > 9) return 0;
  return n == 3 ? a * 100 + b * 10 + c : a * 100 + b;
}
// the "tag_name" of a GitHub release reply; only digits, dots and a leading v are accepted
static bool releaseTag(const char *json, char *out, int max) {
  const char *p = strstr(json, "\"tag_name\"");
  if (!p) return false;
  p += 10;
  while (*p == ' ' || *p == ':') p++;
  if (*p++ != '"') return false;
  int n = 0;
  while ((*p == 'v' && !n) || *p == '.' || (*p >= '0' && *p <= '9')) {
    if (n >= max - 1) return false;
    out[n++] = *p++;
  }
  out[n] = 0;
  return n && *p == '"';
}

#define ASSET_PREFIX "https://github.com/spikespiegel1998/BetterWifi/releases/download/"
// The first .pkg of the release that lives in this repository, and its size in bytes.
static bool releaseAsset(const char *json, char *url, int max, long *size) {
  const char *p = json;
  while ((p = strstr(p, "\"browser_download_url\""))) {
    const char *key = p;
    p += 22;
    while (*p == ' ' || *p == ':') p++;
    if (*p++ != '"') continue;
    const char *end = strchr(p, '"');
    if (!end) return false;
    int n = (int)(end - p);
    if (n >= max || strncmp(p, ASSET_PREFIX, strlen(ASSET_PREFIX)) || n < 4 || strncmp(end - 4, ".pkg", 4)) continue;
    // "size" is listed just before the address inside the same asset
    const char *s = NULL;
    for (const char *q = json; (q = strstr(q, "\"size\"")) && q < key; q += 6) s = q;
    if (!s) return false;
    s += 6;
    while (*s == ' ' || *s == ':') s++;
    *size = 0;
    while (*s >= '0' && *s <= '9' && *size < (1L << 30)) *size = *size * 10 + (*s++ - '0');
    memcpy(url, p, n);
    url[n] = 0;
    return *size > 0;
  }
  return false;
}

// ---- release notes ---------------------------------------------------------
// One character of a release's text; anything the font cannot show is turned into plain ASCII or dropped.
static void notePut(char *out, int &n, int max, unsigned cp) {
  const char *rep = NULL;
  if (cp == 0x2022 || cp == 0x2013 || cp == 0x2014) rep = "-";
  else if (cp == 0x2018 || cp == 0x2019) rep = "'";
  else if (cp == 0x201C || cp == 0x201D) rep = "\"";
  else if (cp == 0x2026) rep = "...";
  else if (cp == 0xA0) rep = " ";
  char one[2] = {0, 0};
  if (!rep && cp < 128 && (cp >= 32 || cp == '\n')) { one[0] = (char)cp; rep = one; }
  for (; rep && *rep && n < max - 1; rep++) out[n++] = *rep;
}
static int hexDigit(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

// Copies text into dst (max bytes) with the markdown marks taken out: ** __ ` are dropped, [text](address)
// keeps its text, web addresses become a pointer to the GitHub page, "* item" becomes "- item", and runs
// of blank lines become one. Headings keep their leading #.
static void cleanNotes(const char *s, char *dst, int max) {
  char *w = dst, *wend = dst + max - 2;
  const char *r = s;
  bool blank = true;  // also drops blank lines at the start
  while (*r && w < wend) {
    const char *e = strchr(r, '\n');
    size_t len = e ? (size_t)(e - r) : strlen(r);
    char line[400];
    int m = 0;
    for (size_t i = 0; i < len && m < (int)sizeof(line) - 30;) {
      char c = r[i];
      bool image = c == '!' && i + 1 < len && r[i + 1] == '[';
      if (c == '[' || image) {
        const char *open = r + i + (image ? 1 : 0), *end = r + len;
        const char *close = (const char *)memchr(open, ']', end - open);
        if (close && close + 1 < end && close[1] == '(') {
          const char *paren = (const char *)memchr(close + 2, ')', end - (close + 2));
          if (paren) {
            for (const char *q = open + 1; q < close && m < (int)sizeof(line) - 30 && !image; q++) line[m++] = *q;
            i = paren - r + 1;
            continue;
          }
        }
      }
      if ((c == '*' && i + 1 < len && r[i + 1] == '*') || (c == '_' && i + 1 < len && r[i + 1] == '_')) { i += 2; continue; }
      if (c == '`') { i++; continue; }
      if (c == 'h' && len - i > 8 && (!strncmp(r + i, "http://", 7) || !strncmp(r + i, "https://", 8))) {  // an address is no use on the console
        static const char there[] = "(link on the GitHub page)";
        for (const char *q = there; *q; q++) line[m++] = *q;
        while (i < len && r[i] != ' ' && r[i] != ')' && r[i] != '>') i++;
        continue;
      }
      if (c == ' ' && m && line[m - 1] == ' ') { i++; continue; }  // a dropped emoji can leave two spaces
      line[m++] = c;
      i++;
    }
    line[m] = 0;
    char *t = line;
    while (*t == ' ') t++;
    for (int k = (int)strlen(t); k > 0 && t[k - 1] == ' '; k--) t[k - 1] = 0;
    if ((t[0] == '*' || t[0] == '+') && t[1] == ' ') t[0] = '-';
    if (!*t) {
      if (!blank) *w++ = '\n';
      blank = true;
    } else {
      size_t l = strlen(t);
      if (l > (size_t)(wend - w - 1)) l = (size_t)(wend - w - 1);
      memcpy(w, t, l);
      w += l;
      *w++ = '\n';
      blank = false;
    }
    r = e ? e + 1 : r + len;
  }
  while (w > dst && w[-1] == '\n') w--;
  *w = 0;
}

// The text of a release (its "body") as plain lines. Returns false when there is none.
static bool releaseNotes(const char *json, char *out, int max) {
  const char *p = strstr(json, "\"body\"");
  if (!p || max < 8) return false;
  p += 6;
  while (*p == ' ' || *p == ':') p++;
  if (*p++ != '"') return false;
  char *raw = (char *)malloc(max);
  if (!raw) return false;
  char *keep = out;
  out = raw;
  int n = 0;
  while (*p && *p != '"' && n < max - 8) {
    unsigned char c = (unsigned char)*p++;
    if (c == '\\') {
      c = (unsigned char)*p++;
      if (c == 'n') notePut(out, n, max, '\n');
      else if (c == 't') notePut(out, n, max, ' ');
      else if (c == '"' || c == '\\' || c == '/') notePut(out, n, max, c);
      else if (c == 'u') {
        unsigned v = 0;
        int k = 0;
        for (; k < 4 && hexDigit(p[k]) >= 0; k++) v = v * 16 + hexDigit(p[k]);
        if (k < 4) break;
        p += 4;
        if (v >= 0xD800 && v < 0xDC00 && p[0] == '\\' && p[1] == 'u' && hexDigit(p[2]) >= 0 && hexDigit(p[3]) >= 0 && hexDigit(p[4]) >= 0 && hexDigit(p[5]) >= 0) p += 6;  // second half of a pair, such as an emoji
        else notePut(out, n, max, v);
      } else if (!c) break;
    } else if (c < 0x80) {
      notePut(out, n, max, c);
    } else {  // a character sent as UTF-8
      unsigned cp = c >= 0xF0 ? c & 7 : c >= 0xE0 ? c & 15 : c & 31;
      int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
      while (more-- && (*p & 0xC0) == 0x80) cp = (cp << 6) | (*p++ & 0x3F);
      notePut(out, n, max, cp);
    }
  }
  out[n] = 0;
  cleanNotes(raw, keep, max);
  free(raw);
  return keep[0] != 0;
}
