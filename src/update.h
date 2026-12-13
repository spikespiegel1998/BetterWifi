// Asks GitHub, once per launch, whether a newer release exists. It only shows a line
// of text: nothing is downloaded or installed.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <orbis/Http.h>
#include <orbis/Net.h>
#include <orbis/Ssl.h>
#include <orbis/Sysmodule.h>
#include <orbis/libkernel.h>
#include <stdint.h>
#include "version.h"

#ifndef APP_VERSION
#define APP_VERSION "1.02"
#endif
#define RELEASE_API "https://api.github.com/repos/spikespiegel1998/BetterWifi/releases/latest"

static int updHttp = -1;
static char updNote[96] = "";  // written by the worker before updDone is set
static int updDone = 0;
static bool updStarted = false;

// call at startup, before any elevated access
static void updateInit() {
  sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
  sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SSL);
  sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_HTTP);
  sceNetInit();
  int pool = sceNetPoolCreate("update", 32 * 1024, 0);
  int ssl = sceSslInit(256 * 1024);
  if (pool >= 0 && ssl >= 0) updHttp = sceHttpInit(pool, ssl, 256 * 1024);
}

static void *updateWorker(void *) {
  static char body[16384];
  int tmpl = -1, conn = -1, req = -1, rc = updHttp, status = 0, len = 0;
  if (rc >= 0) rc = tmpl = sceHttpCreateTemplate(updHttp, "BetterWifi/" APP_VERSION, 2 /* HTTP 1.1 */, 1);
  if (rc >= 0) {
    // The console's certificate list may not cover GitHub, so verification is off.
    // All that is read is a version number to display.
    sceHttpsDisableOption(tmpl, 0x01 | 0x04 | 0x08 | 0x10 | 0x20);
    sceHttpSetResolveTimeOut(tmpl, 8000000);
    sceHttpSetConnectTimeOut(tmpl, 8000000);
    sceHttpSetSendTimeOut(tmpl, 8000000);
    rc = conn = sceHttpCreateConnectionWithURL(tmpl, RELEASE_API, 0);
  }
  if (rc >= 0) rc = req = sceHttpCreateRequestWithURL(conn, 0 /* GET */, RELEASE_API, 0);
  if (rc >= 0) rc = sceHttpSendRequest(req, NULL, 0);
  if (rc >= 0) rc = sceHttpGetStatusCode(req, &status);
  while (rc >= 0 && status == 200 && len < (int)sizeof(body) - 1) {
    rc = sceHttpReadData(req, body + len, sizeof(body) - 1 - len);
    if (rc <= 0) break;
    len += rc;
  }
  body[len] = 0;
  char tag[16];
  if (status == 200 && releaseTag(body, tag, sizeof(tag))) {
    if (verNumber(tag) > verNumber(APP_VERSION))
      snprintf(updNote, sizeof(updNote), "Update %s is out: github.com/spikespiegel1998/BetterWifi", tag);
  }
#ifdef UPDATE_DEBUG
  else snprintf(updNote, sizeof(updNote), "TEST: update check failed (0x%08X, status %d)", rc, status);
#endif
  if (req >= 0) sceHttpDeleteRequest(req);
  if (conn >= 0) sceHttpDeleteConnection(conn);
  if (tmpl >= 0) sceHttpDeleteTemplate(tmpl);
  __atomic_store_n(&updDone, 1, __ATOMIC_RELEASE);
  return NULL;
}

// call every frame; starts the check once the console has an address
static bool updateStep(bool online) {
  static bool shown = false;
  if (!updStarted && online) {
    updStarted = true;
    OrbisPthread t;
    if (scePthreadCreate(&t, NULL, updateWorker, NULL, "updateCheck") == 0) scePthreadDetach(t);
  }
  if (!shown && __atomic_load_n(&updDone, __ATOMIC_ACQUIRE)) return shown = true;  // redraw once
  return false;
}
static const char *updateNote() { return __atomic_load_n(&updDone, __ATOMIC_ACQUIRE) ? updNote : ""; }
