// Reading and comparing release versions (kept apart so it can be tested on a computer)
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdio.h>
#include <string.h>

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
