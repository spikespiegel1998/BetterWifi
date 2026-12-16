// Looks on GitHub for a newer release and, when asked, downloads its package.
// Nothing is installed by the app: the package goes to /data/pkg for GoldHEN's installer.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <orbis/Http.h>
#include <orbis/Net.h>
#include <orbis/Ssl.h>
#include <orbis/Sysmodule.h>
#include <orbis/libkernel.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "version.h"

#ifndef APP_VERSION
#define APP_VERSION "1.03"
#endif
#define RELEASE_API "https://api.github.com/repos/spikespiegel1998/BetterWifi/releases/latest"
#define PKG_DIR "/data/pkg"
#define PKG_MAX (64L << 20)

enum { UPD_IDLE, UPD_CHECKING, UPD_DOWNLOADING };
enum { UPD_NONE, UPD_LATEST, UPD_NEWER, UPD_NOCHECK, UPD_GOT, UPD_NOGET };

static int updHttp = -1;
static int updJob = UPD_IDLE, updDone = 0;
static bool updStarted = false;
// written by the worker before updDone is set, read by the screen only afterwards
static int updResult = UPD_NONE, updError = 0, updStatus = 0;
static char updTag[16] = "", updUrl[256] = "";
static char updNotes[1600] = "";  // what is new in that release, as plain lines
static long updSize = 0;
static unsigned char *updData = NULL;
// owned by the screen's thread
static char updNote[96] = "";
static bool updAvailable = false;

// call at startup, before any elevated access
static void updateInit() {
  sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
  sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SSL);
  sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_HTTP);
  sceNetInit();
  int pool = sceNetPoolCreate("update", 32 * 1024, 0);
  int ssl = sceSslInit(512 * 1024);
  if (pool >= 0 && ssl >= 0) updHttp = sceHttpInit(pool, ssl, 512 * 1024);
}

// Reads up to max bytes of url into buf. Returns the length, or -1 with updError / updStatus set.
// The server's certificate is always checked, because a package may come through here.
static long updFetch(const char *url, unsigned char *buf, long max) {
  int tmpl = -1, conn = -1, req = -1, rc = updHttp, status = 0;
  long len = 0;
  if (rc >= 0) rc = tmpl = sceHttpCreateTemplate(updHttp, "BetterWifi/" APP_VERSION, 2 /* HTTP 1.1 */, 1);
  if (rc >= 0) {
    sceHttpsEnableOption(tmpl, 0x01 | 0x04 | 0x08 | 0x10);  // verify certificate, name and dates
    // downloads are redirected to another GitHub host with a long address
    ((int (*)(int, int))sceHttpSetAutoRedirect)(tmpl, 1);
    ((int (*)(int, size_t))sceHttpSetResponseHeaderMaxSize)(tmpl, 32 * 1024);
    sceHttpSetResolveTimeOut(tmpl, 8000000);
    sceHttpSetConnectTimeOut(tmpl, 8000000);
    sceHttpSetSendTimeOut(tmpl, 8000000);
    rc = conn = sceHttpCreateConnectionWithURL(tmpl, url, 0);
  }
  if (rc >= 0) rc = req = sceHttpCreateRequestWithURL(conn, 0 /* GET */, url, 0);
  if (rc >= 0) rc = sceHttpSendRequest(req, NULL, 0);
  if (rc >= 0) rc = sceHttpGetStatusCode(req, &status);
  while (rc >= 0 && status == 200 && len < max) {
    long want = max - len > 65536 ? 65536 : max - len;
    rc = sceHttpReadData(req, buf + len, (uint32_t)want);
    if (rc <= 0) break;
    len += rc;
  }
  if (req >= 0) sceHttpDeleteRequest(req);
  if (conn >= 0) sceHttpDeleteConnection(conn);
  if (tmpl >= 0) sceHttpDeleteTemplate(tmpl);
  updError = rc < 0 ? rc : 0;
  updStatus = status;
  return rc < 0 || status != 200 ? -1 : len;
}

static void *updCheckWorker(void *) {
  static unsigned char body[65536];
  long len = updFetch(RELEASE_API, body, sizeof(body) - 1);
  updResult = UPD_NOCHECK;
  if (len >= 0) {
    body[len] = 0;
    char tag[16];
    if (releaseTag((const char *)body, tag, sizeof(tag)) && verNumber(tag)) {
      updResult = UPD_LATEST;
      if (verNumber(tag) > verNumber(APP_VERSION) &&
          releaseAsset((const char *)body, updUrl, sizeof(updUrl), &updSize) && updSize <= PKG_MAX) {
        snprintf(updTag, sizeof(updTag), "%s", tag);
        if (!releaseNotes((const char *)body, updNotes, sizeof(updNotes))) updNotes[0] = 0;
        updResult = UPD_NEWER;
      }
    }
  }
  __atomic_store_n(&updDone, 1, __ATOMIC_RELEASE);
  return NULL;
}

static void *updGetWorker(void *) {
  updResult = UPD_NOGET;
  updError = updStatus = 0;
  updData = (unsigned char *)malloc(updSize);
  if (updData && updFetch(updUrl, updData, updSize) == updSize) updResult = UPD_GOT;  // whole file or nothing
  __atomic_store_n(&updDone, 1, __ATOMIC_RELEASE);
  return NULL;
}

static bool updStart(int job) {
  if (updJob != UPD_IDLE) return false;
  OrbisPthread t;
  updDone = 0;
  updJob = job;
  if (scePthreadCreate(&t, NULL, job == UPD_CHECKING ? updCheckWorker : updGetWorker, NULL, "update") != 0) {
    updJob = UPD_IDLE;
    return false;
  }
  scePthreadDetach(t);
  return true;
}

// call every frame: checks once the console has an address, and returns a result once
static int updateStep(bool online) {
  if (!updStarted && online) {
    updStarted = true;
    updStart(UPD_CHECKING);
  }
  if (updJob == UPD_IDLE || !__atomic_load_n(&updDone, __ATOMIC_ACQUIRE)) return UPD_NONE;
  updJob = UPD_IDLE;
  if (updResult == UPD_NEWER) {
    updAvailable = true;
    snprintf(updNote, sizeof(updNote), "Update %s is out. Click the right stick to %s.", updTag, updNotes[0] ? "see what's new" : "download it");
  }
#ifdef UPDATE_DEBUG
  if (updResult == UPD_NOCHECK)
    snprintf(updNote, sizeof(updNote), "TEST: update check failed (0x%08X, status %d)", updError, updStatus);
#endif
  return updResult;
}

// writes the downloaded package where GoldHEN looks for it; needs elevated access
static bool updSave(char *path, size_t max) {
  char part[128];
  snprintf(path, max, PKG_DIR "/BetterWifi_%s.pkg", updTag);
  snprintf(part, sizeof(part), "%s.part", path);
  mkdir(PKG_DIR, 0777);
  FILE *f = updData ? fopen(part, "wb") : NULL;
  bool ok = f && fwrite(updData, 1, updSize, f) == (size_t)updSize;
  if (f) ok = fclose(f) == 0 && ok;
  if (ok) {
    remove(path);
    ok = rename(part, path) == 0;
  }
  if (!ok) remove(part);
  return ok;
}
static void updDrop() {
  free(updData);
  updData = NULL;
}
