// "Type on your phone": a one-page web server that runs only while its screen is open
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>

#define PHONEPORT 8080
static int phoneListen = -1, phoneClient = -1, phoneLen = 0, phoneAge = 0, phoneBad = 0;
static char phoneReq[2048];
static unsigned phoneCode = 0;

static void phoneStop() {
  if (phoneClient >= 0) close(phoneClient);
  if (phoneListen >= 0) close(phoneListen);
  phoneClient = phoneListen = -1;
  memset(phoneReq, 0, sizeof(phoneReq));  // it may have held the password
}
static bool phoneStart(unsigned seed) {
  phoneStop();
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return false;
  int on = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
  struct sockaddr_in a; memset(&a, 0, sizeof(a));
  a.sin_family = AF_INET;
  a.sin_port = htons(PHONEPORT);
  if (bind(fd, (struct sockaddr *)&a, sizeof(a)) || listen(fd, 8)) { close(fd); return false; }
  phoneListen = fd;
  phoneCode = 1000 + (seed * 2654435761u >> 8) % 9000;
  phoneBad = 0;
  return true;
}

// value of name= in a form body, URL decoded, printable ASCII only
static void formValue(const char *body, const char *name, char *out, int max) {
  int n = 0, len = strlen(name);
  for (const char *p = body; p; p = strchr(p, '&'), p = p ? p + 1 : 0)
    if (!strncmp(p, name, len) && p[len] == '=') {
      for (p += len + 1; *p && *p != '&' && n < max; p++) {
        unsigned char c = *p;
        if (c == '+') c = ' ';
        else if (c == '%' && p[1] && p[2]) { char h[3] = {p[1], p[2], 0}; c = strtoul(h, 0, 16); p += 2; }
        if (c >= 32 && c <= 126) out[n++] = c;
      }
      break;
    }
  out[n] = 0;
}

static void phoneSend(int fd, const char *s) {
  size_t n = strlen(s);
  while (n) { ssize_t w = send(fd, s, n, MSG_NOSIGNAL); if (w <= 0) return; s += w; n -= w; }
}
static void phonePage(int fd, const char *ssid, const char *note, bool form) {
  char name[200]; int k = 0;
  for (const char *p = ssid; *p && k < 190; p++) {  // HTML escape
    const char *e = *p == '&' ? "&amp;" : *p == '<' ? "&lt;" : *p == '>' ? "&gt;" : *p == '"' ? "&quot;" : 0;
    if (e) k += sprintf(name + k, "%s", e); else name[k++] = *p;
  }
  name[k] = 0;
  static char body[2400], head[200];
  snprintf(body, sizeof(body),
    "<!DOCTYPE html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>BetterWifi</title>"
    "<style>body{background:#0b1020;color:#f4f6ff;font-family:sans-serif;max-width:420px;margin:0 auto;padding:30px 20px}"
    "h1{margin:0}p{color:#8b94b3}input,button{box-sizing:border-box;width:100%%;font-size:20px;padding:14px;margin-top:12px;border-radius:10px;border:0}"
    "button{background:#4f7dff;color:#fff}label input{width:auto}</style>"
    "<h1>BetterWifi</h1><p>%s</p><h2>%s</h2>%s",
    note, name,
    form ? "<form method=post action=/p autocomplete=off><input id=p name=p type=password placeholder='Wi-Fi password' minlength=8 maxlength=63 required autocapitalize=off autocorrect=off>"
           "<label><p><input type=checkbox onclick=\"p.type=this.checked?'text':'password'\"> Show password</p></label>"
           "<input type=hidden name=k id=k><button>Connect</button></form><script>k.value=new URLSearchParams(location.search).get('k')||sessionStorage.k||'';sessionStorage.k=k.value</script>" : "");
  snprintf(head, sizeof(head), "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %d\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", (int)strlen(body));
  phoneSend(fd, head);
  phoneSend(fd, body);
}

// call once per frame; never blocks. Returns true when a password has arrived in pass[64].
static bool phoneStep(const char *ssid, char *pass) {
  if (phoneListen < 0) return false;
  int fd = phoneClient >= 0 ? phoneClient : phoneListen;
  if (phoneClient >= 0 && ++phoneAge > 300) { close(phoneClient); phoneClient = -1; return false; }
  fd_set r; FD_ZERO(&r); FD_SET(fd, &r);
  struct timeval tv = {0, 0};
  if (select(fd + 1, &r, 0, 0, &tv) <= 0) return false;
  if (phoneClient < 0) { phoneClient = accept(phoneListen, 0, 0); phoneLen = phoneAge = 0; return false; }
  ssize_t n = recv(fd, phoneReq + phoneLen, sizeof(phoneReq) - 1 - phoneLen, 0);
  if (n <= 0) { close(fd); phoneClient = -1; return false; }
  phoneLen += n;
  phoneReq[phoneLen] = 0;
  char *body = strstr(phoneReq, "\r\n\r\n");
  bool full = phoneLen >= (int)sizeof(phoneReq) - 1;
  if (!body && !full) return false;
  bool post = !strncmp(phoneReq, "POST /p ", 8), got = false;
  if (post && body) {
    body += 4;
    const char *cl = 0;  // header names are not case sensitive
    for (const char *h = phoneReq; h < body && !cl; h++)
      if (!strncasecmp(h, "Content-Length:", 15)) cl = h;
    if ((int)strlen(body) < (cl ? atoi(cl + 15) : 0) && !full) return false;  // wait for the rest
    char code[8], pw[65];
    formValue(body, "k", code, 7);
    formValue(body, "p", pw, 64);
    if ((unsigned)atoi(code) != phoneCode) {
      phonePage(fd, ssid, "That link has expired. Scan the code on the TV again.", false);
      if (++phoneBad >= 10) { phoneStop(); return false; }
    } else if (strlen(pw) < 8 || strlen(pw) > 63) phonePage(fd, ssid, "A Wi-Fi password is 8 to 63 characters.", true);
    else {
      snprintf(pass, 64, "%s", pw);
      phonePage(fd, ssid, "Sent. Watch the TV.", false);
      got = true;
    }
    memset(pw, 0, sizeof(pw));
  } else if (!strncmp(phoneReq, "GET / ", 6) || !strncmp(phoneReq, "GET /?", 6) || !strncmp(phoneReq, "GET /p", 6))
    phonePage(fd, ssid, "Type the password for", true);
  else phoneSend(fd, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
  close(fd); phoneClient = -1;
  memset(phoneReq, 0, sizeof(phoneReq));
  if (got) phoneStop();
  return got;
}
