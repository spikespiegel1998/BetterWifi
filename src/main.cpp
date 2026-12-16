// BetterWifi: save, switch and add PS4 Wi-Fi networks (GoldHEN required)
// SPDX-License-Identifier: GPL-3.0-only
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <stdint.h>
#include <orbis/RegMgr.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <sstream>
#include <orbis/NetCtl.h>
#include "graphics.h"
#include "ui.h"
#include "update.h"
std::stringstream debugLogStream;

extern "C" int orbis_syscall(int num, ...);
// Undocumented calls exported by libSceNetCtl. Signatures are not published; zeros are
// passed so a no-argument function ignores them and a pointer argument gets NULL.
extern "C" int sceNetCtlDisconnectIpcInt(long, long, long);
extern "C" int sceNetCtlConnectIpcInt(long, long, long);
// Undocumented scan calls; argument lists were worked out by testing on a console.
// Unused argument registers are passed as zero.
extern "C" int sceNetCtlScanIpcInt(long, long, long, long, long, long);
extern "C" int sceNetCtlGetScanInfoBssidIpcInt(void *, int *, long, long, long, long);
extern "C" int sceNetCtlGetScanInfoByBssidIpcInt(const void *, void *, long, long, long, long);

// layout must match GoldHEN_Plugins_SDK struct jailbreak_backup
struct Jb { uint32_t uid, ruid, rgid, groups; uint64_t paid, caps[2]; void *prison, *cdir, *jdir, *rdir; };

enum { INT, STR };
struct Key { int32_t id; int type; int size; };
// IDs and sizes from oct0xor/ps4_registry_editor
static const Key KEYS[] = {
  {0x141E0100,STR,0x21}, // ssid      (must stay first)
  {0x141E0200,INT,4},    // security  (must stay second)
  {0x141E0300,STR,0x1B}, {0x141E0400,STR,0x41}, {0x141E0500,INT,4}, {0x141E4001,INT,4},
  {0x14190100,INT,4}, {0x14190600,INT,4}, {0x14190700,INT,4},
  {0x141E6001,INT,4}, {0x141E6002,STR,0x100}, {0x141E6003,STR,0x80}, {0x141E6004,STR,0x80},
  {0x141E6005,STR,0x10}, {0x141E6006,STR,0x10}, {0x141E6007,STR,0x10}, {0x141E6008,INT,4},
  {0x141E6009,STR,0x10}, {0x141E600A,STR,0x10},
  {0x141E8001,INT,4}, {0x141E8002,STR,0x100}, {0x141E8003,INT,4},
  {0x14140100,STR,0x10}, {0x14140200,STR,0x10}, {0x14140300,STR,0x10}, {0x14140400,INT,4},
  {0x14140500,STR,0x10}, {0x14140600,STR,0x10}, {0x14140700,INT,4}, {0x14140800,STR,0x100},
  {0x14140C00,STR,0x80}, {0x14140D00,STR,0x80},
  {0x14280100,INT,4}, {0x14280200,STR,0x100}, {0x14280300,INT,4},
};
#define NKEYS ((int)(sizeof(KEYS)/sizeof(KEYS[0])))
#define MAXP 10

struct Val { uint8_t present; int32_t i; char s[0x101]; };
struct Profile { Val v[NKEYS]; };
struct Store { uint32_t magic, count; Profile p[MAXP]; };

#define MAGIC 0x57494632
#define DATADIR "/data/BetterWifi"  // everything the app keeps lives in this one folder
#define STORE DATADIR "/profiles.bin"
#define UNDO  DATADIR "/undo.bin"

static Store store;
static char msg[256] = "";  // the message bar is hidden while this is empty
static int tone = 0;
static int netStep = 0, netTime = 0, netRc1 = 0, netRc2 = 0;
static char target[40] = "";

static Jb jb;
static int elevations = 0;
static bool elevate() {  // GoldHEN jailbreak
  if (!elevations && orbis_syscall(500, (uint64_t)2, &jb) != 0) return false;
  elevations++;
  return true;
}
static void restore() {  // and undo it once the last user is done
  if (elevations && !--elevations) orbis_syscall(500, (uint64_t)3, &jb);
}

static const char *ssidOf(const Profile &p) { return p.v[0].s; }

// The cable is kept in the same list, under a name no Wi-Fi network can have.
#define WIRED_ID "\x01wired"
#define WIRED_NAME "Wired (LAN cable)"
static const char *shownName(const char *ssid) { return !strcmp(ssid, WIRED_ID) ? WIRED_NAME : ssid; }

// what the PS4 reports about its connection right now (see pollNet)
static char liveSsid[40] = "", liveIp[20] = "";
static int liveSignal = 0;  // percent, for the network in use
static int liveBand = 0;
static int liveDevice = -1;
static bool liveWired = false;  // online, and not on Wi-Fi
static char undoTarget[40] = "";  // what the undo backup was connected to: a network name or the cable
static int keyIndex(int32_t id);
static bool wiredNow(const Profile &cur);
static void makeWired(Profile &p);

// Favorites are kept by network name in their own file, and listed first.
#define FAVFILE DATADIR "/favorites.bin"
struct Favs { uint32_t magic; char ssid[MAXP][33]; };
static Favs favs;
static bool isFav(const char *ssid) {
  for (int i = 0; i < MAXP; i++) if (favs.ssid[i][0] && !strcmp(favs.ssid[i], ssid)) return true;
  return false;
}
static void setFav(const char *ssid, bool on) {
  for (int i = 0; i < MAXP; i++) if (!strcmp(favs.ssid[i], ssid)) memset(favs.ssid[i], 0, 33);
  for (int i = 0; on && i < MAXP; i++)
    if (!favs.ssid[i][0]) { snprintf(favs.ssid[i], 33, "%s", ssid); break; }
}
// move favorites to the top, keeping the order otherwise; returns where entry "sel" went
static int sortFavs(int sel) {
  int top = 0;
  for (int i = 0; i < (int)store.count; i++) {
    if (!isFav(ssidOf(store.p[i]))) continue;
    static Profile t;
    t = store.p[i];
    memmove(&store.p[top + 1], &store.p[top], (i - top) * sizeof(Profile));
    store.p[top] = t;
    if (sel == i) sel = top; else if (sel >= top && sel < i) sel++;
    top++;
  }
  return sel;
}

// Nicknames live in their own file, so the saved networks file is unchanged.
#define NICKFILE DATADIR "/names.bin"
#define NICKLEN 24
struct Nick { char ssid[33]; char name[NICKLEN + 1]; };
struct Nicks { uint32_t magic; Nick e[MAXP]; };
static Nicks nicks;

static const char *nickOf(const char *ssid) {
  for (int i = 0; i < MAXP; i++)
    if (nicks.e[i].name[0] && !strcmp(nicks.e[i].ssid, ssid)) return nicks.e[i].name;
  return shownName(ssid);
}
// an empty name, or the network's own name, removes the nickname
static void setNick(const char *ssid, const char *name) {
  Nick *slot = NULL;
  for (int i = 0; i < MAXP; i++)
    if (!strcmp(nicks.e[i].ssid, ssid)) { slot = &nicks.e[i]; break; }
    else if (!slot && !nicks.e[i].name[0]) slot = &nicks.e[i];
  if (!slot) return;
  memset(slot, 0, sizeof(*slot));
  if (!name[0] || !strcmp(name, ssid)) return;
  snprintf(slot->ssid, sizeof(slot->ssid), "%s", ssid);
  snprintf(slot->name, sizeof(slot->name), "%s", name);
}

static int readCurrent(Profile &p) {
  memset(&p, 0, sizeof(p));
  int err = 0;
  for (int k = 0; k < NKEYS; k++) {
    Val &v = p.v[k];
    int rc = KEYS[k].type == INT ? sceRegMgrGetInt(KEYS[k].id, &v.i)
                                 : sceRegMgrGetStr(KEYS[k].id, v.s, KEYS[k].size);
    v.present = rc == 0;
    if (k < 2 && rc) err = rc;
  }
  return err;
}

static int writeProfile(const Profile &p, int &firstErr) {
  int fails = 0; firstErr = 0;
  for (int k = 0; k < NKEYS; k++) {
    const Val &v = p.v[k];
    if (!v.present) continue;
    int rc = KEYS[k].type == INT ? sceRegMgrSetInt(KEYS[k].id, v.i)
                                 : sceRegMgrSetStr(KEYS[k].id, v.s, KEYS[k].size);
    if (rc) { if (!fails) firstErr = rc; fails++; }
  }
  return fails;
}

static bool saveFile(const char *path, const void *d, size_t n) {
  char tmp[128]; snprintf(tmp, sizeof(tmp), "%s.tmp", path);
  FILE *f = fopen(tmp, "wb");
  if (!f) return false;
  bool ok = fwrite(d, 1, n, f) == n;
  ok = (fclose(f) == 0) && ok;
  if (!ok) return false;
  remove(path);
  return rename(tmp, path) == 0;
}
static bool loadFile(const char *path, void *d, size_t n) {
  FILE *f = fopen(path, "rb");
  if (!f) return false;
  bool ok = fread(d, 1, n, f) == n;
  fclose(f);
  return ok;
}

// Suggest saving only when the PS4 is set up on a network that isn't in the list.
// Needs elevated access.
static void suggestSave() {
  static Profile cur;
  if (readCurrent(cur)) return;
  bool cable = wiredNow(cur);
  const char *id = cable ? WIRED_ID : ssidOf(cur);
  if (!id[0]) return;
  for (uint32_t i = 0; i < store.count; i++) if (!strcmp(ssidOf(store.p[i]), id)) return;
  snprintf(msg, sizeof(msg), cable ? "Press Square to save your cable setup." : "Press Square to save the network you are set up on now.");
}

static void doSave(int &sel) {
  static Profile cur;
  int rc = readCurrent(cur);
  if (rc) { snprintf(msg, sizeof(msg), "Could not read settings (0x%08X)", rc); return; }
  if (wiredNow(cur)) {
    if (!liveIp[0]) { snprintf(msg, sizeof(msg), "Plug in the cable and let the PS4 connect first, then press Square."); return; }
    makeWired(cur);
  } else if (!ssidOf(cur)[0]) {
    snprintf(msg, sizeof(msg), "No connection is set up right now (type %d, address %s).", liveDevice, liveIp[0] ? "yes" : "none");
    return;
  }
  uint32_t i = 0;
  while (i < store.count && strcmp(ssidOf(store.p[i]), ssidOf(cur))) i++;
  if (i >= MAXP) { snprintf(msg, sizeof(msg), "List full. Delete one first."); return; }
  store.p[i] = cur;
  if (i == store.count) store.count++;
  sel = i;
  snprintf(msg, sizeof(msg), saveFile(STORE, &store, sizeof(store)) ? "Saved %s" : "FAILED to write file for %s", nickOf(ssidOf(cur)));
}

// DNS choices. 0 leaves each profile exactly as it was saved.
struct Dns { const char *name; int manual; const char *a, *b; };
#define CUSTOMFILE DATADIR "/dnscustom.bin"
struct Custom { uint32_t magic; char p[16], s[16]; };
static Custom custom;
static char customName[40] = "Custom: not set yet";
static void nameCustom() {
  if (custom.p[0]) snprintf(customName, sizeof(customName), "Custom: %s", custom.p);
}
static const Dns DNS[] = {
  {"As saved in profile", 0, "", ""},
  {"Automatic (PSN NOT blocked)", 0, "", ""},
  {"Block PSN 1: 62.210.38.117", 1, "62.210.38.117", "62.210.38.117"},
  {"Block PSN 2: Al-Azif", 1, "165.227.83.145", "192.241.221.79"},
  {"Block PSN 3: 45.56.67.85", 1, "45.56.67.85", "45.56.67.85"},
  {customName, 1, custom.p, custom.s},
  {"nanoDNS (this PS4)", 1, "127.0.0.1", "127.0.0.1"},  // needs the nanoDNS payload running
};
#define CUSTOMDNS 5
#define NDNS ((int)(sizeof(DNS)/sizeof(DNS[0])))
#define DNSFILE DATADIR "/dns.bin"
#define SETTINGS DATADIR "/settings.bin"
struct Settings { uint32_t magic; int32_t anim; };
static bool animOn = true;  // the background moves
static int dns = 0;

static void setKey(Profile &p, int32_t id, int i, const char *str) {
  for (int k = 0; k < NKEYS; k++)
    if (KEYS[k].id == id) {
      p.v[k].present = 1;
      p.v[k].i = i;
      snprintf(p.v[k].s, sizeof(p.v[k].s), "%s", str);
    }
}
// ---- the cable -------------------------------------------------------------
// A cable entry keeps only what a cable uses (connection type, IP, DNS and proxy). Its Wi-Fi
// name is left unset, so switching to it never touches the Wi-Fi settings.
static bool isWired(const Profile &p) { return !strcmp(ssidOf(p), WIRED_ID); }
static bool wiredKey(int32_t id) { int g = id >> 16; return g == 0x1419 || g == 0x1414 || g == 0x1428; }
static void makeWired(Profile &p) {
  for (int k = 0; k < NKEYS; k++) if (!wiredKey(KEYS[k].id)) memset(&p.v[k], 0, sizeof(p.v[k]));
  snprintf(p.v[0].s, sizeof(p.v[0].s), "%s", WIRED_ID);
}
// Is the PS4 set up on the cable? While online, the connection itself says so. Otherwise
// compare the connection type with the saved entries.
static bool wiredNow(const Profile &cur) {
  if (liveIp[0]) return liveWired;
  int dk = keyIndex(0x14190100);
  if (!cur.v[dk].present) return false;
  bool anyWifi = false;
  for (uint32_t i = 0; i < store.count; i++) {
    const Profile &q = store.p[i];
    if (!q.v[dk].present) continue;
    if (q.v[dk].i == cur.v[dk].i) return isWired(q);
    if (!isWired(q)) anyWifi = true;
  }
  return anyWifi;  // unlike every saved Wi-Fi network
}
static bool connectedTo(const char *id) {
  return liveIp[0] && (!strcmp(id, WIRED_ID) ? liveWired : !strcmp(liveSsid, id));
}
static bool saveUndo(const Profile &cur) {
  snprintf(undoTarget, sizeof(undoTarget), "%s", wiredNow(cur) ? WIRED_ID : ssidOf(cur));
  return saveFile(UNDO, &cur, sizeof(cur));
}

// four numbers 0-255 with dots between them
static bool validIp(const char *t) {
  int n[4], end = 0;
  for (const char *c = t; *c; c++) if (*c != '.' && (*c < '0' || *c > '9')) return false;
  if (sscanf(t, "%3d.%3d.%3d.%3d%n", &n[0], &n[1], &n[2], &n[3], &end) != 4 || t[end]) return false;
  return n[0] < 256 && n[1] < 256 && n[2] < 256 && n[3] < 256;
}
static void useDns(Profile &p, bool cable) {
  if (!dns || (dns == CUSTOMDNS && !custom.p[0])) return;
  const Dns &d = DNS[dns];
  // the general copies of dns_flag / primary / secondary, and the Wi-Fi copies unless this is the cable
  setKey(p, 0x14140400, d.manual, ""); setKey(p, 0x14140500, 0, d.a); setKey(p, 0x14140600, 0, d.b);
  if (cable) return;
  setKey(p, 0x141E6008, d.manual, ""); setKey(p, 0x141E6009, 0, d.a); setKey(p, 0x141E600A, 0, d.b);
}

static Profile pending;          // new network, listed only once it connects
static bool havePending = false;
static char failedSsid[33] = "";  // new network that did not connect; keeps the older undo backup
static bool retryPrompt = false;
// automatic fallback when a connection fails
static int revert = 0;            // 1 = wanted, 2 = going back now
static bool wasOnline = false, undoing = false, failedNew = false;
static char lostName[33] = "";
static char joinSsid[33] = "";
static char pass[64] = "";      // kept until the new network connects

static int keyIndex(int32_t id) {
  for (int k = 0; k < NKEYS; k++) if (KEYS[k].id == id) return k;
  return 0;
}

static char liveDns1[64] = "", liveDns2[64] = "";
static bool liveDnsStale = true;
static void readLiveDns() {  // needs elevated access
  static Profile cur;
  if (readCurrent(cur)) return;
  bool manual = cur.v[keyIndex(0x14140400)].i == 1;
  snprintf(liveDns1, sizeof(liveDns1), "%s", manual ? cur.v[keyIndex(0x14140500)].s : "Automatic");
  snprintf(liveDns2, sizeof(liveDns2), "%s", manual ? cur.v[keyIndex(0x14140600)].s : "Automatic");
  liveDnsStale = false;
}

static void startRestart(const char *ssid) {
  liveDnsStale = true;
  snprintf(target, sizeof(target), "%s", ssid);
  havePending = false;
  netStep = 1; netTime = 0; tone = 3;
  undoing = false;
  snprintf(msg, sizeof(msg), "Connecting to %s...", nickOf(target));
}

static void apply(const Profile &p) {
  failedSsid[0] = 0;
  memset(pass, 0, sizeof(pass));
  int err, fails = writeProfile(p, err);
  if (fails) snprintf(msg, sizeof(msg), "%d settings failed (0x%08X). Switch to a saved network.", fails, err);
  else startRestart(ssidOf(p));
}

static void doSwitch(int sel) {
  static Profile cur;
  if (readCurrent(cur) || !saveUndo(cur)) {
    snprintf(msg, sizeof(msg), "Could not back up your settings. Nothing changed.");
    return;
  }
  static Profile next;
  next = store.p[sel];
  useDns(next, isWired(next));
  apply(next);
}


// Build a profile for a new WPA/WPA2 network. Security type, IP, proxy and the other
// values come from a working password-protected setup, so none of them are guessed.
static bool connectNew(const char *ssid, const char *pass) {
  static Profile cur, next;
  size_t n = strlen(pass);
  if (n < 8 || n > 63) { tone = 2; snprintf(msg, sizeof(msg), "A Wi-Fi password is 8 to 63 characters."); return false; }
  // on a retry the PS4 is still set to the failed network: don't let it replace the backup
  if (readCurrent(cur) || (strcmp(cur.v[0].s, failedSsid) && !saveUndo(cur))) {
    tone = 2; snprintf(msg, sizeof(msg), "Could not back up your settings. Nothing changed."); return false;
  }
  const int key = keyIndex(0x141E0400);
  const Profile *base = cur.v[0].s[0] && cur.v[key].s[0] ? &cur : NULL;
  for (uint32_t i = 0; !base && i < store.count; i++)
    if (store.p[i].v[key].s[0]) base = &store.p[i];
  if (!base) { tone = 2; snprintf(msg, sizeof(msg), "Set up one password-protected network in PS4 Settings first."); return false; }
  next = *base;
  setKey(next, 0x141E0100, 0, ssid);
  setKey(next, 0x141E0400, 0, pass);
  setKey(next, 0x141E0300, 0, "");
  useDns(next, false);
  int err, fails = writeProfile(next, err);
  if (fails) { tone = 2; snprintf(msg, sizeof(msg), "%d settings failed (0x%08X). Switch to a saved network.", fails, err); return false; }
  startRestart(ssid);
  pending = next;
  havePending = true;
  return true;
}

// add or update the new network in the list; needs elevated access for the file
static bool commitPending() {
  havePending = false;
  uint32_t i = 0;
  while (i < store.count && strcmp(ssidOf(store.p[i]), ssidOf(pending))) i++;
  if (i >= MAXP) return false;
  store.p[i] = pending;
  if (i == store.count) store.count++;
  return saveFile(STORE, &store, sizeof(store));
}

// change only the DNS of the network that is set up right now
static void doDns() {
  static Profile cur;
  if (!dns) { snprintf(msg, sizeof(msg), "Pick a DNS with LEFT / RIGHT first."); return; }
  if (dns == CUSTOMDNS && !custom.p[0]) { snprintf(msg, sizeof(msg), "Set your custom DNS under Options first."); return; }
  if (readCurrent(cur) || !saveUndo(cur)) {
    snprintf(msg, sizeof(msg), "Could not back up your settings. Nothing changed.");
    return;
  }
  bool cable = wiredNow(cur);
  useDns(cur, cable);
  int err, fails = writeProfile(cur, err);
  if (fails) snprintf(msg, sizeof(msg), "%d settings failed (0x%08X). Switch to a saved network.", fails, err);
  else startRestart(cable ? WIRED_ID : ssidOf(cur));
}

static void pollNet() {
  OrbisNetCtlInfo info;
  memset(&info, 0, sizeof(info));
  liveSsid[0] = liveIp[0] = 0;
  liveSignal = 0;
  liveBand = 0;
  memset(&info, 0, sizeof(info));
  if (sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_CHANNEL, &info) == 0) liveBand = info.channel > 14 ? 2 : info.channel ? 1 : 0;
  memset(&info, 0, sizeof(info));
  if (sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_RSSI_PERCENTAGE, &info) == 0) liveSignal = info.rssi_percentage;
  memset(&info, 0, sizeof(info));
  if (sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_IP_ADDRESS, &info) == 0) snprintf(liveIp, sizeof(liveIp), "%.15s", info.ip_address);
  memset(&info, 0, sizeof(info));
  if (sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_SSID, &info) == 0) snprintf(liveSsid, sizeof(liveSsid), "%.32s", info.ssid);
  memset(&info, 0, sizeof(info));
  liveDevice = sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_DEVICE, &info) == 0 ? (int)info.device : -1;
  liveWired = liveIp[0] && !liveSsid[0] && !liveBand;  // online, with no Wi-Fi name and no Wi-Fi channel
}

// The system calls block, so they run on their own thread and the screen keeps going.
// The main thread raises access before starting it and drops it after it finishes.
static int workerDone = 0;
static void *restartWorker(void *) {
  netRc1 = sceNetCtlDisconnectIpcInt(0, 0, 0);
  sceKernelUsleep(2500000);
  netRc2 = sceNetCtlConnectIpcInt(0, 0, 0);
  __atomic_store_n(&workerDone, 1, __ATOMIC_RELEASE);
  return NULL;
}

// ---- Wi-Fi scan -----------------------------------------------------------
// Layout observed on a console (92 bytes per access point)
struct ScanAp {
  uint8_t unknown0[16]; uint8_t bssid[6]; uint8_t pad0[2];
  char ssid[33]; uint8_t pad1[7];
  uint32_t ssidLen, unknown1, unknown2;
  int32_t dbm, percent, channel; uint32_t unknown3;
};
static_assert(sizeof(ScanAp) == 92, "ScanAp layout");

struct Seen { char ssid[33]; int percent; int band; };  // band: 1 = 2.4, 2 = 5 GHz
static Seen seen[64], fresh[64];
static int seenCount = 0, freshCount = 0, freshOk = 0;
static bool scanned = false, scanning = false;
static int scanDone = 0, scanAge = 0;

static void *scanWorker(void *) {
  static uint8_t macs[4096];
  static union { ScanAp ap; uint8_t raw[8192]; } out;
  freshCount = 0; freshOk = 0;
  int rc = sceNetCtlScanIpcInt(0, 0, 0, 0, 0, 0);
  if (rc == 0) {
    int num = 64;
    for (int i = 0; i < 80; i++) {  // results stay locked while scanning
      sceKernelUsleep(500000);
      num = 64;
      memset(macs, 0, sizeof(macs));
      rc = sceNetCtlGetScanInfoBssidIpcInt(macs, &num, 0, 0, 0, 0);
      if ((uint32_t)rc != 0x80412199) break;
    }
    if (rc >= 0 && rc <= 64) {  // return value = number of access points
      freshOk = 1;
      for (int n = 0; n < rc; n++) {
        uint8_t mac[8] = {0};
        memcpy(mac, macs + n * 6, 6);
        memset(&out, 0, sizeof(out));
        if (sceNetCtlGetScanInfoByBssidIpcInt(mac, out.raw, 0, 0, 0, 0)) continue;
        int len = out.ap.ssidLen > 32 ? 32 : out.ap.ssidLen;
        if (!len || memcmp(out.ap.bssid, mac, 6)) continue;
        memcpy(fresh[freshCount].ssid, out.ap.ssid, len);
        fresh[freshCount].ssid[len] = 0;
        fresh[freshCount].percent = out.ap.percent < 1 ? 1 : out.ap.percent > 100 ? 100 : out.ap.percent;
        fresh[freshCount].band = out.ap.channel > 14 ? 2 : 1;
        freshCount++;
      }
    }
  }
  __atomic_store_n(&scanDone, 1, __ATOMIC_RELEASE);
  return NULL;
}

static int bandsOf(const char *ssid) {
  int b = 0;
  for (int i = 0; i < seenCount; i++)
    if (!strcmp(seen[i].ssid, ssid)) b |= seen[i].band;
  return b;
}

static void startScan() {
  if (scanning || !elevate()) return;
  OrbisPthread t;
  scanDone = 0;
  if (scePthreadCreate(&t, NULL, scanWorker, NULL, "wifiScan") == 0) {
    scePthreadDetach(t);
    scanning = true;
  } else restore();
}

// once per frame: collect results
static bool stepScan() {
  if (scanning && __atomic_load_n(&scanDone, __ATOMIC_ACQUIRE)) {
    scanning = false; scanAge = 0;
    if (freshOk) {
      memcpy(seen, fresh, sizeof(seen));
      seenCount = freshCount;
      scanned = true;
    }
    restore();
    return true;
  }
  return false;
}

// strongest access point with this name, 0 if none was seen
static int strength(const char *ssid) {
  int best = 0;
  for (int i = 0; i < seenCount; i++)
    if (!strcmp(seen[i].ssid, ssid) && seen[i].percent > best) best = seen[i].percent;
  return best;
}

// scan results merged by name, strongest first
static Nearby nearby[64];
static int nearbyCount = 0;
static void buildNearby() {
  nearbyCount = 0;
  for (int i = 0; i < seenCount; i++) {
    int j = 0;
    while (j < nearbyCount && strcmp(nearby[j].ssid, seen[i].ssid)) j++;
    if (j < nearbyCount) continue;
    Nearby n; memset(&n, 0, sizeof(n));
    snprintf(n.ssid, sizeof(n.ssid), "%s", seen[i].ssid);
    n.percent = strength(n.ssid);
    n.bands = bandsOf(n.ssid);
    for (uint32_t k = 0; k < store.count; k++) if (!strcmp(ssidOf(store.p[k]), n.ssid)) n.saved = 1;
    int at = nearbyCount++;
    while (at > 0 && nearby[at - 1].percent < n.percent) { nearby[at] = nearby[at - 1]; at--; }
    nearby[at] = n;
  }
}

// runs once per frame (60 per second) while a restart is in progress
static void stepRestart() {
  netTime++;
  if (netStep == 1 && netTime >= 30 && !scanning) {  // let a running scan finish first
    wasOnline = revert != 2 && !undoing && liveIp[0] != 0;
    OrbisPthread t;
    workerDone = 0;
    if (elevate() && scePthreadCreate(&t, NULL, restartWorker, NULL, "netRestart") == 0) {
      scePthreadDetach(t);
      netStep = 2;
    } else {
      restore();
      netStep = 0; tone = 2;
      snprintf(msg, sizeof(msg), "Could not restart for %s. Toggle Connect to the Internet.", nickOf(target));
    }
  } else if (netStep == 2 && __atomic_load_n(&workerDone, __ATOMIC_ACQUIRE)) {
    restore();
    netStep = 3; netTime = 0;
    if (netRc1 || netRc2) {
      netStep = 0; tone = 2;
      snprintf(msg, sizeof(msg), "Auto restart for %s failed (%08X / %08X). Toggle Connect to the Internet.", nickOf(target), netRc1, netRc2);
    }
  } else if (netStep == 3 && netTime % 60 == 0) {
    pollNet();
    if (connectedTo(target)) {
      netStep = 0; tone = 1;
      snprintf(msg, sizeof(msg), "Connected to %s", nickOf(target));
      failedSsid[0] = 0;
      memset(pass, 0, sizeof(pass));
      if (havePending && elevate()) {
        if (!commitPending()) { tone = 2; snprintf(msg, sizeof(msg), "Connected, but could not save %s.", target); }
        restore();
      }
    } else if (netTime > 1200) {
      netStep = 0; tone = 2;
      snprintf(msg, sizeof(msg), havePending ? "Could not connect to %s. Check the password."
                                 : !strcmp(target, WIRED_ID) ? "Could not connect to %s. Check that the cable is plugged in."
                                                             : "Could not connect to %s. Toggle Connect to the Internet in Settings.", nickOf(target));
      if (havePending) snprintf(failedSsid, sizeof(failedSsid), "%s", target);
      if (wasOnline) {
        revert = 1;
        failedNew = havePending;
        snprintf(lostName, sizeof(lostName), "%s", target);
      } else if (havePending) retryPrompt = true;
    }
  }
}

// after a failure: put the previous settings back, reconnect, then report
static void stepRevert(int &scr) {
  if (revert == 1) {
    static Profile old;
    bool ok = false;
    if (elevate()) {
      int err;
      ok = loadFile(UNDO, &old, sizeof(old)) && !writeProfile(old, err);
      restore();
    }
    if (ok) {
      const char *back = undoTarget[0] ? undoTarget : ssidOf(old);
      startRestart(back);
      snprintf(msg, sizeof(msg), "Could not connect to %s. Reconnecting to %s...", nickOf(lostName),
               back[0] ? nickOf(back) : "your previous connection");
      revert = 2;
    } else {
      revert = 0;
      if (failedNew) retryPrompt = true;
    }
  } else if (revert == 2 && !netStep) {
    revert = 0;
    bool back = tone == 1;
    tone = 2;
    if (back)
      snprintf(msg, sizeof(msg), "Could not connect to %s. You're back on %s.", nickOf(lostName),
               target[0] ? nickOf(target) : "your previous connection");
    else
      snprintf(msg, sizeof(msg), "Could not connect to %s. Old settings restored; toggle Connect to the Internet.", nickOf(lostName));
    failedSsid[0] = 0;  // the PS4 holds the old settings again
    if (failedNew) {    // reopen the keyboard with what was typed
      snprintf(joinSsid, sizeof(joinSsid), "%s", lostName);
      scr = 2;
    } else scr = 0;
  }
}

// If the PS4 is set up on this network, make the PS4 forget it too. The undo backup
// is removed when it holds the same network. Needs elevated access.
static bool forgetOnPs4(const char *ssid) {
  if (!strcmp(ssid, WIRED_ID)) return true;  // nothing on the PS4 to forget: it just leaves this list
  static Profile cur, gone, old;
  if (readCurrent(cur)) return false;
  if (!strcmp(ssidOf(cur), ssid)) {
    memset(&gone, 0, sizeof(gone));
    setKey(gone, 0x141E0100, 0, "");  // name
    setKey(gone, 0x141E0200, 0, "");  // security type
    setKey(gone, 0x141E0300, 0, "");  // WEP key
    setKey(gone, 0x141E0400, 0, "");  // password
    int err;
    if (writeProfile(gone, err)) return false;
    liveDnsStale = true;
    if (!strcmp(liveSsid, ssid)) sceNetCtlDisconnectIpcInt(0, 0, 0);
  }
  if (loadFile(UNDO, &old, sizeof(old)) && !strncmp(old.v[0].s, ssid, 32)) remove(UNDO);
  if (!strcmp(failedSsid, ssid)) failedSsid[0] = 0;
  return true;
}

// "Check for updates", or "Download" once a newer release is known
static void updateAction() {
  if (updJob != UPD_IDLE) { snprintf(msg, sizeof(msg), "Still talking to GitHub..."); return; }
  if (!liveIp[0]) { tone = 2; snprintf(msg, sizeof(msg), "Connect to a network first."); return; }
  bool get = updAvailable;
  if (!updStart(get ? UPD_DOWNLOADING : UPD_CHECKING)) { tone = 2; snprintf(msg, sizeof(msg), "Could not start."); return; }
  tone = 3;
  snprintf(msg, sizeof(msg), get ? "Downloading %s..." : "Checking GitHub...", updTag);
}

static bool updManual = false;  // the person asked, so say what happened
static bool stepUpdate() {
  int r = updateStep(liveIp[0] && !netStep);
  if (r == UPD_NONE) return false;
  if (r == UPD_GOT || r == UPD_NOGET) {
    char path[96];
    bool ok = false;
    if (r == UPD_GOT && elevate()) { ok = updSave(path, sizeof(path)); restore(); }
    updDrop();
    tone = ok ? 1 : 2;
    if (ok) snprintf(msg, sizeof(msg), "Saved to %s. Close BetterWifi and install it with GoldHEN's Package Installer.", path);
    else snprintf(msg, sizeof(msg), "Download failed (0x%08X, status %d).", updError, updStatus);
  } else if (updManual) {
    tone = r == UPD_NOCHECK ? 2 : 1;
    if (r == UPD_NEWER) snprintf(msg, sizeof(msg), "%s is out. Click the right stick to %s.", updTag, updNotes[0] ? "see what's new" : "download it");
    else if (r == UPD_LATEST) snprintf(msg, sizeof(msg), "You have the latest version (%s).", APP_VERSION);
    else snprintf(msg, sizeof(msg), "Could not check GitHub (0x%08X, status %d).", updError, updStatus);
  }
  updManual = false;
  return true;
}

static bool menuOpen = false, menuConfirm = false;
static bool dnsMode = false;  // Left/Right was just used, so Cross sets the DNS instead of switching
static int menuSel = 0;
static char dnsText[2][16];
static int dnsField = 0, dnsKey = 0;

static float selPos = 0, listPos = 0;  // where the highlights are while they slide
static void render(int sel) {
  UiState u; memset(&u, 0, sizeof(u));
  u.count = store.count; u.sel = sel; u.connected = -1;
  for (uint32_t i = 0; i < store.count; i++) {
    u.names[i] = nickOf(ssidOf(store.p[i]));
    u.wired[i] = isWired(store.p[i]);
    u.fav[i] = isFav(ssidOf(store.p[i]));
    if (connectedTo(ssidOf(store.p[i]))) u.connected = i;
  }
  u.ssid = liveSsid; u.ip = liveIp;
  u.online = liveIp[0] != 0; u.onCable = liveWired;
  u.scanned = scanned;
  for (uint32_t i = 0; i < store.count; i++) {
    if (u.wired[i]) continue;
    bool live = (int)i == u.connected;
    u.signal[i] = live ? liveSignal : strength(ssidOf(store.p[i]));
    u.bands[i] = live && liveBand ? liveBand : bandsOf(ssidOf(store.p[i]));
  }
  u.rowLabel[0] = "PASSWORD"; u.rowLabel[1] = "PRIMARY DNS (SAVED)"; u.rowLabel[2] = "SECONDARY DNS (SAVED)";
  u.rowValue[0] = u.rowValue[1] = u.rowValue[2] = "";
  bool cableSel = false;
  if (store.count) {
    int pass = 0, flag = 0, d1 = 0, d2 = 0;
    for (int k = 0; k < NKEYS; k++) {
      if (KEYS[k].id == 0x141E0400) pass = k;
      if (KEYS[k].id == 0x14140400) flag = k;
      if (KEYS[k].id == 0x14140500) d1 = k;
      if (KEYS[k].id == 0x14140600) d2 = k;
    }
    const Profile &p = store.p[sel];
    cableSel = isWired(p);
    if (!cableSel && strcmp(nickOf(ssidOf(p)), ssidOf(p))) u.realName = ssidOf(p);
    if (cableSel) { u.rowLabel[0] = "CONNECTION"; u.rowValue[0] = "Cable (LAN)"; }
    else u.rowValue[0] = p.v[pass].s[0] ? "Saved (hidden)" : "None saved";
    bool manual = p.v[flag].i == 1;
    u.rowValue[1] = manual ? p.v[d1].s : "Automatic";
    u.rowValue[2] = manual ? p.v[d2].s : "Automatic";
    if (sel == u.connected && liveDns1[0]) {
      u.rowValue[1] = liveDns1; u.rowValue[2] = liveDns2;
      u.rowLabel[1] = "PRIMARY DNS (IN USE)"; u.rowLabel[2] = "SECONDARY DNS (IN USE)";
    }
  }
  u.update = updNote;
  u.updateReady = updAvailable ? (updNotes[0] ? 2 : 1) : 0;
  u.dnsChoice = DNS[dns].name; u.dnsMode = dnsMode; u.msg = msg; u.tone = tone;
  u.selPos = selPos;
  u.menu = menuOpen; u.menuSel = menuSel; u.menuConfirm = menuConfirm; u.anim = animOn;
  u.forgetText = menuConfirm ? (cableSel ? "Press again to remove" : "Press again to forget") : (cableSel ? "Remove Wired" : "Forget Wi-Fi");
  drawUi(u);
}

#define FADE_FRAMES 30
// Called once per frame. Returns 1 while the bar is fading, 2 when it has just gone.
// Messages stay while something is in progress; problems and long ones stay longer.
static int stepMessage(bool busy) {
  static char shown[sizeof(msg)];
  static int age = 0;
  if (strcmp(shown, msg) || busy) {
    snprintf(shown, sizeof(shown), "%s", msg);
    age = 0;
    barAlpha = 255;
    return 0;
  }
  if (!msg[0]) return 0;
  const int hold = (tone == 2 || strlen(msg) > 60) ? 60 * 8 : 60 * 4;
  if (++age <= hold) return 0;
  if (age < hold + FADE_FRAMES) {
    barAlpha = 255 * (hold + FADE_FRAMES - age) / FADE_FRAMES;
    return 1;
  }
  msg[0] = shown[0] = 0;
  barAlpha = 255;
  return 2;
}

static int screen = 0, listSel = 0, kbRow = 1, kbCol = 0, kbPage = 0, notesTop = 0;
static bool kbShift = false, kbShow = true;
static char editName[NICKLEN + 1] = "", editSsid[33] = "";

static void renderScreen(int sel) {
  if (screen == 1) drawNearby(nearby, nearbyCount, listSel, scanning ? 1 : 0, listPos);
  else if (screen == 2) drawKeyboard(joinSsid, pass, kbRow, kbCol, kbPage, kbShift, kbShow, tone == 2 ? msg : "");
  else if (screen == 5) drawDnsEntry(dnsText[0], dnsText[1], dnsField, dnsKey, tone == 2 ? msg : "");
  else if (screen == 3) drawConnecting(revert == 2 ? "Reconnecting to" : "Connecting to", nickOf(revert == 2 ? target : joinSsid));
  else if (screen == 4) drawKeyboard(shownName(editSsid), editName, kbRow, kbCol, kbPage, kbShift, true, "", true);
  else if (screen == 6) drawWhatsNew(updTag, updNotes, notesTop);
  else render(sel);
}

// input for the two "add network" screens
static void startConnect() {
  if (netStep) { tone = 2; snprintf(msg, sizeof(msg), "Still switching networks. Try again in a moment."); }
  else if (elevate()) {
    bool ok = connectNew(joinSsid, pass);
    restore();
    if (ok) screen = 3;
  }
}
// The Options panel on the home screen. It takes the pad while open and hands the
// chosen action back as the button bit that the home screen code already handles.
static uint32_t menuInput(uint32_t hit) {
  const uint32_t PASS = ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_SQUARE | ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_R3 | ORBIS_PAD_BUTTON_UP |
                        ORBIS_PAD_BUTTON_DOWN | ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT;
  if (!menuOpen) {
    if (hit & ORBIS_PAD_BUTTON_OPTIONS) { menuOpen = true; menuSel = store.count ? 0 : 1; menuConfirm = false; return 0; }
    // Triangle means favorite here; downstream that action is the R2 bit
    return (hit & PASS) | (hit & ORBIS_PAD_BUTTON_TRIANGLE ? ORBIS_PAD_BUTTON_R2 : 0);
  }
  if (hit & (ORBIS_PAD_BUTTON_CIRCLE | ORBIS_PAD_BUTTON_OPTIONS)) { menuOpen = menuConfirm = false; return 0; }
  if (hit & ORBIS_PAD_BUTTON_UP) { menuSel = (menuSel + 3) % 4; menuConfirm = false; }
  if (hit & ORBIS_PAD_BUTTON_DOWN) { menuSel = (menuSel + 1) % 4; menuConfirm = false; }
  if (!(hit & ORBIS_PAD_BUTTON_CROSS)) return 0;
  if (menuSel == 2) {  // moving background on or off; the panel stays open
    animOn = !animOn;
    Settings s = {MAGIC, animOn ? 1 : 0};
    if (elevate()) { saveFile(SETTINGS, &s, sizeof(s)); restore(); }
    return 0;
  }
  // rename, custom DNS, (background), forget
  static const uint32_t ACT[4] = {ORBIS_PAD_BUTTON_L1, ORBIS_PAD_BUTTON_L2, 0, ORBIS_PAD_BUTTON_TRIANGLE};
  if (!store.count && (menuSel == 0 || menuSel == 3)) return 0;  // needs a saved network
  if (netStep) { tone = 2; snprintf(msg, sizeof(msg), "Still switching networks. Try again in a moment."); return 0; }
  if (menuSel == 3 && !menuConfirm) menuConfirm = true;  // stays open for the second press
  else menuOpen = menuConfirm = false;
  return ACT[menuSel];
}

static void openDnsEntry() {
  snprintf(dnsText[0], 16, "%s", custom.p);
  snprintf(dnsText[1], 16, "%s", custom.s);
  dnsField = 0; dnsKey = 0; tone = 0; screen = 5;
}
static void dnsInput(uint32_t hit) {
  if (hit & ORBIS_PAD_BUTTON_LEFT) dnsKey = dnsKey / 3 * 3 + (dnsKey + 2) % 3;
  if (hit & ORBIS_PAD_BUTTON_RIGHT) dnsKey = dnsKey / 3 * 3 + (dnsKey + 1) % 3;
  if (hit & ORBIS_PAD_BUTTON_UP) dnsKey = (dnsKey + 9) % 12;
  if (hit & ORBIS_PAD_BUTTON_DOWN) dnsKey = (dnsKey + 3) % 12;
  if (hit & ORBIS_PAD_BUTTON_TRIANGLE) dnsField ^= 1;
  char *t = dnsText[dnsField];
  size_t n = strlen(t);
  char key = (hit & ORBIS_PAD_BUTTON_CROSS) ? DNSKEYS[dnsKey] : (hit & ORBIS_PAD_BUTTON_SQUARE) ? '<' : 0;
  if (key == '<') { if (n) t[n - 1] = 0; }
  else if (key && n < 15) { t[n] = key; t[n + 1] = 0; }
  if (key) tone = 0;
  if (hit & ORBIS_PAD_BUTTON_CIRCLE) { screen = 0; tone = 0; snprintf(msg, sizeof(msg), "Custom DNS not changed."); return; }
  if (!(hit & ORBIS_PAD_BUTTON_OPTIONS)) return;
  const char *second = dnsText[1][0] ? dnsText[1] : dnsText[0];  // secondary is optional
  if (!validIp(dnsText[0]) || !validIp(second)) {
    tone = 2; dnsField = validIp(dnsText[0]) ? 1 : 0;
    snprintf(msg, sizeof(msg), "That isn't a valid address. It should look like 192.168.1.1");
    return;
  }
  if (!elevate()) return;
  custom.magic = MAGIC;
  snprintf(custom.p, sizeof(custom.p), "%s", dnsText[0]);
  snprintf(custom.s, sizeof(custom.s), "%s", second);
  nameCustom();
  dns = CUSTOMDNS;
  bool ok = saveFile(CUSTOMFILE, &custom, sizeof(custom)) && saveFile(DNSFILE, &dns, sizeof(dns));
  screen = 0; tone = ok ? 0 : 2;
  if (ok) doDns();
  else snprintf(msg, sizeof(msg), "FAILED to save the custom DNS.");
  restore();
}

// what Cross does on the home screen; needs elevated access
static void pressCross(int sel) {
  if (!dnsMode) { if (store.count) doSwitch(sel); return; }
  dnsMode = false;
  if (dns == CUSTOMDNS && !custom.p[0]) openDnsEntry();  // nothing to set yet: type it first
  else doDns();
}

// "What's new": scroll the notes, Cross downloads the update, Circle goes back
static void notesInput(uint32_t hit) {
  NoteLine lines[NOTE_MAX];
  int n = wrapNotes(updNotes, lines, NOTE_MAX), maxTop = notesMaxTop(lines, n);
  if (notesTop > maxTop) notesTop = maxTop;
  if ((hit & ORBIS_PAD_BUTTON_UP) && notesTop > 0) notesTop--;
  if ((hit & ORBIS_PAD_BUTTON_DOWN) && notesTop < maxTop) notesTop++;
  if (hit & (ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_LEFT)) notesTop = notesTop > 8 ? notesTop - 8 : 0;
  if (hit & (ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_RIGHT)) notesTop = notesTop + 8 < maxTop ? notesTop + 8 : maxTop;
  if (hit & ORBIS_PAD_BUTTON_CIRCLE) { screen = 0; tone = 0; msg[0] = 0; }
  if (hit & ORBIS_PAD_BUTTON_CROSS) { screen = 0; updManual = false; updateAction(); }
}

static void addInput(uint32_t hit) {
  if (screen == 3) return;  // connecting: wait for the result
  if (screen == 6) { notesInput(hit); return; }
  if (screen == 5) { dnsInput(hit); return; }
  if (screen == 1) {
    if ((hit & ORBIS_PAD_BUTTON_UP) && listSel > 0) listSel--;
    if ((hit & ORBIS_PAD_BUTTON_DOWN) && listSel + 1 < nearbyCount) listSel++;
    if (hit & ORBIS_PAD_BUTTON_CIRCLE) screen = 0;
    if ((hit & ORBIS_PAD_BUTTON_CROSS) && listSel < nearbyCount) {
      snprintf(joinSsid, sizeof(joinSsid), "%s", nearby[listSel].ssid);
      memset(pass, 0, sizeof(pass));
      kbRow = 1; kbCol = 0; kbPage = 0; kbShift = false; tone = 0; screen = 2;
    }
    return;
  }
  if (hit & ORBIS_PAD_BUTTON_UP) kbRow = (kbRow + 3) % 4;
  if (hit & ORBIS_PAD_BUTTON_DOWN) kbRow = (kbRow + 1) % 4;
  int len = strlen(KB[kbPage][kbRow]);
  if (kbCol >= len) kbCol = len - 1;
  if (hit & ORBIS_PAD_BUTTON_LEFT) kbCol = (kbCol + len - 1) % len;
  if (hit & ORBIS_PAD_BUTTON_RIGHT) kbCol = (kbCol + 1) % len;
  char *buf = screen == 4 ? editName : pass;
  const size_t max = screen == 4 ? NICKLEN : 63;
  size_t n = strlen(buf);
  if ((hit & ORBIS_PAD_BUTTON_CROSS) && n < max) { buf[n++] = kbChar(kbPage, kbRow, kbCol, kbShift); buf[n] = 0; }
  if ((hit & ORBIS_PAD_BUTTON_TRIANGLE) && n < max) { buf[n++] = ' '; buf[n] = 0; }
  if ((hit & ORBIS_PAD_BUTTON_SQUARE) && n) buf[--n] = 0;
  if (hit & ORBIS_PAD_BUTTON_L3) kbShift = !kbShift;
  if (hit & ORBIS_PAD_BUTTON_R3) {
    kbPage ^= 1;
    int l2 = strlen(KB[kbPage][kbRow]);
    if (kbCol >= l2) kbCol = l2 - 1;
  }
  if (screen == 4) {
    if (hit & ORBIS_PAD_BUTTON_CIRCLE) { screen = 0; tone = 0; snprintf(msg, sizeof(msg), "Name not changed."); }
    else if ((hit & ORBIS_PAD_BUTTON_OPTIONS) && elevate()) {
      while (n && buf[n - 1] == ' ') buf[--n] = 0;
      setNick(editSsid, editName);
      bool ok = saveFile(NICKFILE, &nicks, sizeof(nicks));
      restore();
      screen = 0; tone = ok ? 1 : 2;
      snprintf(msg, sizeof(msg), ok ? "Now showing as %s" : "FAILED to save the name for %s", nickOf(editSsid));
    }
    return;
  }
  if (hit & ORBIS_PAD_BUTTON_L2) kbShow = !kbShow;
  if (hit & ORBIS_PAD_BUTTON_CIRCLE) {
    memset(pass, 0, sizeof(pass));
    if (failedSsid[0]) {  // leaving a retry: go home, where a saved network can be picked
      screen = 0; tone = 2;
      snprintf(msg, sizeof(msg), "%s did not connect. Pick a saved network to switch back.", failedSsid);
    } else { tone = 0; screen = 1; }
  }
  if (hit & ORBIS_PAD_BUTTON_OPTIONS) startConnect();
}

// Earlier versions kept six loose files in /data. Moves them into the app's folder (a file already there is
// left alone) and removes the leftovers of an early test version. Needs elevated access.
static void tidyData() {
  mkdir(DATADIR, 0777);
  static const char *moves[][2] = {
    {"/data/wifiprofiles.bin", STORE},          {"/data/wifiprofiles_undo.bin", UNDO},
    {"/data/wifiprofiles_fav.bin", FAVFILE},    {"/data/wifiprofiles_names.bin", NICKFILE},
    {"/data/wifiprofiles_dnscustom.bin", CUSTOMFILE}, {"/data/wifiprofiles_dns.bin", DNSFILE},
  };
  for (unsigned i = 0; i < sizeof(moves) / sizeof(moves[0]); i++) {
    struct stat st;
    if (stat(moves[i][0], &st) == 0 && stat(moves[i][1], &st) != 0) rename(moves[i][0], moves[i][1]);
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%s.tmp", moves[i][0]);  // an interrupted save from an older version
    remove(tmp);
  }
  remove("/data/wifiscan.txt");
}

int main() {
  setvbuf(stdout, NULL, _IONBF, 0);
  Scene2D *scene = new Scene2D(1920, 1080, 4);
  if (!scene->Init(0xC000000, 2)) for (;;);
  // load fonts before leaving the sandbox: /app0 is not visible afterwards
  if (!scene->InitFont(&uiFace, "/app0/assets/fonts/FiraSans-Light.ttf", 36)) for (;;);
  if (!scene->InitFont(&uiFaceB, "/app0/assets/fonts/FiraSans-Regular.ttf", 36)) uiFaceB = NULL;  // the light one is used for everything then

  OrbisUserServiceInitializeParams up; memset(&up, 0, sizeof(up));
  up.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
  sceUserServiceInitialize(&up);
  int user = 0; sceUserServiceGetInitialUser(&user);
  scePadInit();
  int pad = scePadOpen(user, 0, 0, NULL);

  updateInit();

  // Elevated access is held only while reading/writing, then handed back.
  bool ready = elevate();
  if (!ready) snprintf(msg, sizeof(msg), "GoldHEN not detected. Load GoldHEN and reopen.");
  else {
    tidyData();
    { Settings s; if (loadFile(SETTINGS, &s, sizeof(s)) && s.magic == MAGIC) animOn = s.anim != 0; }
    if (!loadFile(STORE, &store, sizeof(store)) || store.magic != MAGIC || store.count > MAXP) {
      memset(&store, 0, sizeof(store));
      store.magic = MAGIC;
    }
    if (!loadFile(NICKFILE, &nicks, sizeof(nicks)) || nicks.magic != MAGIC) {
      memset(&nicks, 0, sizeof(nicks));
      nicks.magic = MAGIC;
    }
    for (int i = 0; i < MAXP; i++) nicks.e[i].ssid[32] = nicks.e[i].name[NICKLEN] = 0;
    if (!loadFile(FAVFILE, &favs, sizeof(favs)) || favs.magic != MAGIC) {
      memset(&favs, 0, sizeof(favs));
      favs.magic = MAGIC;
    }
    for (int i = 0; i < MAXP; i++) favs.ssid[i][32] = 0;
    sortFavs(0);
    if (!loadFile(CUSTOMFILE, &custom, sizeof(custom)) || custom.magic != MAGIC) memset(&custom, 0, sizeof(custom));
    custom.p[15] = custom.s[15] = 0;
    nameCustom();
    if (!loadFile(DNSFILE, &dns, sizeof(dns)) || dns < 0 || dns >= NDNS) dns = 0;
    suggestSave();
    restore();
  }

  sceNetCtlInit();
  int sel = 0, frame = 0;
  bool dirty = true, dnsUnsaved = false;
  uint32_t prev = 0;
  bool confirmDelete = false;
  bool compose = true, bgStarted = false;
  int stale = 2, shownScreen = -1, fadeStep = 0;
#define FADE_STEPS 8
  int bgEvery = 2, timed = 0;
  uint64_t avgUs = 0;
  for (;;) {
    OrbisPadData d; memset(&d, 0, sizeof(d));
    scePadReadState(pad, &d);
    uint32_t hit = d.buttons & ~prev;
    prev = d.buttons;
    // holding the d-pad repeats it
    const uint32_t DPAD = ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN | ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT;
    static uint32_t heldDir = 0;
    static int heldFor = 0;
    if ((d.buttons & DPAD) && (d.buttons & DPAD) == heldDir) {
      if (++heldFor > 25 && heldFor % 6 == 0) hit |= heldDir;
    } else { heldDir = d.buttons & DPAD; heldFor = 0; }
    if (screen) menuOpen = menuConfirm = false;
    else if (ready && hit) { dirty = true; hit = menuInput(hit); if (!menuConfirm) confirmDelete = false; }
    // anything but Left, Right and Cross puts Cross back to "Switch"
    if (screen || menuOpen || (hit & ~(ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS))) dnsMode = false;
    if (screen) {
      if (hit) { dirty = true; addInput(hit); }
      hit = 0;
    } else if (ready && (hit & ORBIS_PAD_BUTTON_R1)) {
      if (netStep) { tone = 2; snprintf(msg, sizeof(msg), "Still switching networks. Try again in a moment."); }
      else if (store.count >= MAXP) { tone = 2; snprintf(msg, sizeof(msg), "List full. Delete one first."); }
      else { screen = 1; listSel = 0; buildNearby(); startScan(); }
      dirty = true; hit = 0;
    }
    if (!screen && ready && (hit & ORBIS_PAD_BUTTON_L1) && store.count) {
      if (netStep) { tone = 2; snprintf(msg, sizeof(msg), "Still switching networks. Try again in a moment."); }
      else {
        snprintf(editSsid, sizeof(editSsid), "%s", ssidOf(store.p[sel]));
        snprintf(editName, sizeof(editName), "%s", nickOf(editSsid));
        if (strlen(nickOf(editSsid)) > NICKLEN) editName[0] = 0;
        kbRow = 1; kbCol = 0; kbPage = 0; kbShift = false; screen = 4;
      }
      dirty = true; hit = 0;
    }
    if (!screen && ready && (hit & ORBIS_PAD_BUTTON_L2)) { openDnsEntry(); dirty = true; hit = 0; }
    if (!screen && ready && (hit & ORBIS_PAD_BUTTON_R2) && store.count) {
      if (netStep) { tone = 2; snprintf(msg, sizeof(msg), "Still switching networks. Try again in a moment."); }
      else if (isWired(store.p[sel])) { tone = 2; snprintf(msg, sizeof(msg), "Favorites are for Wi-Fi networks."); }
      else if (elevate()) {
        char name[33];
        snprintf(name, sizeof(name), "%s", ssidOf(store.p[sel]));
        bool on = !isFav(name);
        setFav(name, on);
        sel = sortFavs(sel);
        bool ok = saveFile(FAVFILE, &favs, sizeof(favs)) && saveFile(STORE, &store, sizeof(store));
        restore();
        tone = ok ? 1 : 2;
        snprintf(msg, sizeof(msg), !ok ? "FAILED to save favorite %s" : on ? "%s is now a favorite" : "%s removed from favorites", nickOf(name));
      }
      dirty = true; hit = 0;
    }
    if (!screen && !menuOpen && ready && (hit & ORBIS_PAD_BUTTON_R3)) {
      if (netStep) { tone = 2; snprintf(msg, sizeof(msg), "Still switching networks. Try again in a moment."); }
      else if (updAvailable && updNotes[0]) { notesTop = 0; screen = 6; }
      else { updManual = !updAvailable; updateAction(); }
      dirty = true; hit = 0;
    }
    // while restarting, only moving around and picking a DNS are allowed
    if (netStep) hit &= ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN | ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT;
    if (hit) { dirty = true; if (!netStep) tone = 0; }
    if (hit && !(hit & ORBIS_PAD_BUTTON_TRIANGLE)) confirmDelete = false;
    if (ready) {
      if ((hit & ORBIS_PAD_BUTTON_UP) && sel > 0) sel--;
      if ((hit & ORBIS_PAD_BUTTON_DOWN) && sel + 1 < (int)store.count) sel++;
      if (hit & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) {
        dns = (dns + (hit & ORBIS_PAD_BUTTON_RIGHT ? 1 : NDNS - 1)) % NDNS;
        dnsUnsaved = true;
        dnsMode = dns != 0;  // "As saved in profile" has nothing to set
      }
    }
    // write the DNS choice once nothing else is using elevated access
    if (dnsUnsaved && netStep < 2 && elevate()) {
      saveFile(DNSFILE, &dns, sizeof(dns));
      restore();
      dnsUnsaved = false;
    }
    const uint32_t ACTIONS = ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_SQUARE | ORBIS_PAD_BUTTON_TRIANGLE;
    if (ready && (hit & ACTIONS) && elevate()) {
      if (hit & ORBIS_PAD_BUTTON_SQUARE) doSave(sel);
      if (hit & ORBIS_PAD_BUTTON_CROSS) pressCross(sel);
      if ((hit & ORBIS_PAD_BUTTON_TRIANGLE) && store.count) {
        if (!confirmDelete) {
          confirmDelete = true;
          snprintf(msg, sizeof(msg), isWired(store.p[sel]) ? "Select Remove Wired again to remove %s" : "Select Forget Wi-Fi again to remove %s",
                   nickOf(ssidOf(store.p[sel])));
        } else {
          char name[33], shown[33];
          snprintf(name, sizeof(name), "%s", ssidOf(store.p[sel]));
          snprintf(shown, sizeof(shown), "%s", nickOf(name));
          if (!forgetOnPs4(name)) {
            confirmDelete = false; tone = 2;
            snprintf(msg, sizeof(msg), "The PS4 would not forget %s. Nothing was removed.", shown);
          } else {
          setNick(name, "");
          saveFile(NICKFILE, &nicks, sizeof(nicks));
          setFav(ssidOf(store.p[sel]), false);
          saveFile(FAVFILE, &favs, sizeof(favs));
          for (uint32_t i = sel; i + 1 < store.count; i++) store.p[i] = store.p[i + 1];
          store.count--;
          if (sel && sel >= (int)store.count) sel--;
          confirmDelete = false;
          bool ok = saveFile(STORE, &store, sizeof(store));
          tone = ok ? 1 : 2;
          snprintf(msg, sizeof(msg), ok ? "Forgot %s" : "FAILED to write file while forgetting %s", shown);
          pollNet();
          }
        }
      }
      restore();
    }

    if (netStep) { int before = netStep; stepRestart(); if (netStep != before) { dirty = true; if (!netStep) scanAge = 3600; } }
    // scan shortly after opening, then about once a minute
    if (ready && !netStep && !scanning && (frame == 60 || ++scanAge >= 3600)) startScan();
    { int before = revert, was = screen; stepRevert(screen); if (before != revert || was != screen) dirty = true; }
    if (retryPrompt) {  // wrong password: reopen the keyboard with what was typed
      retryPrompt = false;
      snprintf(joinSsid, sizeof(joinSsid), "%s", failedSsid);
      snprintf(msg, sizeof(msg), "Could not connect to %s. Check the password and press Options.", failedSsid);
      screen = 2; dirty = true;
    }
    // connecting screen ends only once there is a result (a failure reopens the keyboard above)
    if (screen == 3 && !netStep && !revert) { screen = 0; dirty = true; }
    if (stepScan()) {
      dirty = true;
      if (screen == 1) { buildNearby(); if (listSel >= nearbyCount) listSel = nearbyCount ? nearbyCount - 1 : 0; }
    }
    if (!netStep && frame % 120 == 0) { pollNet(); dirty = true; }
    if (ready && liveDnsStale && netStep < 2 && elevate()) { readLiveDns(); restore(); dirty = true; }
    if (!netStep && stepUpdate()) dirty = true;
    // messages fade away on the home screen ("GoldHEN not detected" stays)
    int fade = ready && !screen ? stepMessage(netStep || revert || updJob != UPD_IDLE) : 0;
    if (fade == 2) dirty = true;
    // the highlight slides to the selected row; a new screen fades in
    {
      float want = screen == 1 ? (float)listSel : (float)sel, &pos = screen == 1 ? listPos : selPos;
      if (screen == 0 || screen == 1) {
        if (fabsf(want - pos) > 0.003f) { pos += (want - pos) * 0.34f; if (fabsf(want - pos) < 0.02f) pos = want; dirty = true; }
      } else { selPos = (float)sel; listPos = (float)listSel; }
      if (screen != shownScreen) { shownScreen = screen; fadeStep = 0; }
      if (fadeStep < FADE_STEPS) {
        fadeStep++;
        layerFade = fadeStep >= FADE_STEPS ? 256 : 60 + (256 - 60) * fadeStep / FADE_STEPS;
        dirty = true;
      }
    }
    if (dirty) { renderScreen(sel); dirty = false; compose = true; }
    else if (fade == 1) { fadeBar(); compose = true; }
    // The background is worked out again every `bgEvery` frames while it moves. If putting the picture
    // together turns out to be slow on this console, it moves less often, and in the end stands still.
    bool composed = false, overlay = false;
    if (compose || (animOn && frame % bgEvery == 0)) {
      composed = true;
      uint64_t t0 = sceKernelGetProcessTime();
      if (animOn && (!bgStarted || frame % bgEvery == 0)) { tickBackground((float)(t0 / 1000000.0)); bgStarted = true; }
      else if (!bgStarted) { tickBackground(0); bgStarted = true; }
      composeFrame();
      compose = false;
      if (animOn) {
        uint64_t took = sceKernelGetProcessTime() - t0;
        avgUs = avgUs ? (avgUs * 7 + took) / 8 : took;
        if (++timed >= 24) {
          timed = 0;
          if (avgUs > 30000 && bgEvery < 8) { bgEvery += 2; }
          else if (avgUs > 30000) { animOn = false; { Settings s = {MAGIC, 0}; if (elevate()) { saveFile(SETTINGS, &s, sizeof(s)); restore(); } } snprintf(msg, sizeof(msg), "The moving background was too slow here, so it is off. You can turn it on in Options."); tone = 2; dirty = true; }
        }
      }
    }
    {
      Direct onPicture;  // the loading dots go straight onto the picture
      if (screen == 3) { drawSpinner(frame, 914, 602); overlay = true; }
      else if (screen == 1) { if (scanning) { drawScanDots(frame, nearbyCount); overlay = true; } }
      else if ((netStep || updJob == UPD_DOWNLOADING) && screen == 0 && msg[0]) { drawSpinner(frame, 1712, 896); overlay = true; }
    }
    // The picture goes into each of the two screen buffers once after it changes. While nothing moves,
    // nothing is copied.
    if (composed || overlay) stale = 2;
    if (stale > 0) { memcpy(scene->Back(), canvas, sizeof(canvas)); stale--; }

    scene->SubmitFlip(frame);
    scene->FrameWait(frame);
    scene->FrameBufferSwap();
    frame++;
  }
}
