/* PMR VR Fix 1.6 by MJFox - unofficial VR fixes for Project Motor Racing (SPDX-License-Identifier: MIT)
 *
 * Installed as x64\openxr_loader.dll. All OpenXR calls are forwarded to the game's own loader, which
 * the installer keeps as openxr_loader_orig.dll. Game code is only changed in memory, never on disk.
 *
 *  SrgbFix    The game prefers linear UNORM swapchains. Some runtimes show those as if they were sRGB:
 *             too dark, too contrasty. Hide the UNORM formats so the game picks an sRGB one.
 *  DlssPerEye Both eyes share one DLSS history (one Streamline viewport). Give every eye its own.
 *  MvecFix    The motion vector texture for DLSS keeps the size of the 2D view after switching to VR.
 *             Make it follow the render resolution.
 *  MouseFix   In VR the 16:9 menu is centred in the monitor window, but the mouse is mapped over the
 *             whole window. Take the bars into account.
 *  MenuFix    In VR the menu is 16:9, but its elements are arranged for the shape of the monitor window, so
 *             they are squeezed on wide monitors. Give the menu the right aspect ratio.
 *  HeightFix  The game's own recentring (at race start and with the "reset head tracking" key) handles
 *             direction, forward/back and sideways, but not the height. Switch the height on as well.
 *  FreezeFix  While you drive, the game now and then rewrites its whole shader archive (about 1 GB) and
 *             locks it for that time, so the picture can freeze for seconds. Postpone that in VR until a
 *             menu is open. The game always saves the archive when it is closed.
 *  PoolFix    The game throws away and rebuilds its whole pool of render targets as soon as one single memory block
 *             had to be added, which takes about 100 ms and can repeat every other frame. Allow a few new blocks.
 *  PumpFix    Fast wheels and pedals send thousands of input messages per second. The game fetches all of them
 *             in one frame, which can cost it 10-30 ms. Limit the time per frame; nothing is dropped.
 *  CenterFix  The game centres the view wrongly if the head is turned more than 90 degrees away from the zero
 *             direction of the headset. Calculate the direction correctly.
 *  RecenterFix Recentring with the button of the headset puts the driver beside the seat, because the game ignores it. Centre the view again then.
 *  SeatUp, SeatForward, SeatRight  Move the driver in the car, in cm.
 *  AutoCenter Centre the view once after the start, as soon as the headset is worn.
 *  Foveated   Optional: full detail only where you look (eye tracker) or in the middle of the view.
 *  Dlss       Optional: DLSS mode in VR, which the game locks in its menu.
 *  LimitFix   The frame rate limit of the game also counts in VR, for example in the menu. The headset already sets the pace.
 *  ShadowFix  The game throws away and rebuilds the shadow object of the second eye in every frame. Keep it.
 *  LightFix   In VR the game sorts the lamps of a scene into one grid for a view between the eyes and uses it for both. Give each eye its own.
 *  Mirrors    Turn the mirrors of the car in the settings panel, separately for every car. RearMirrors: all of them on or off.
 *  VirtualMirror  Optional: a wide mirror that floats in the car, see vm_code.h.
 *  CarsInView, CarsInMirrors  Optional: draw only the nearest opponents, see car_code.h.
 *  FpsDisplay  Optional: small display with frames per second and load, see hud_code.h.
 *  Monitor    The picture in the window of the game: right shape, fill the window, see mon_code.h.
 *  QuadViews  Optional: quad views by Sele81 (https://github.com/Sele81/pmr-quad-views), see the folder qv.
 *             With SteamVR both layers are put together into one picture per eye, see flat_code.h.
 *  Sharpness  Optional: sharpen the picture behind DLSS. TextureDetail: finer mip levels with DLSS.
 *  Brightness, Contrast, Saturation  Optional: applied to the finished picture of each eye.
 *
 * Ctrl+Enter (see PanelKey) while driving opens a settings panel in the headset.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#define COBJMACROS
#define INITGUID
#include <d3d12.h>
#include <dxgi1_4.h>
#include <d3dcommon.h>
/* D3D12 shading rates: 0 = every pixel, 5 = one result per 2x2 pixels, 10 = one per 4x4 pixels.
 * m: one byte per tile. t: tan of the view angles left, right, up, down. g: viewing direction (length 1, forward = 0,0,-1).
 * in/out: radius in degrees of full detail and of 2x2. add: keep the finer value that is already there. */
static void zones_fill(uint8_t *m, int pitch, int tw, int th, int w, int h, int tile, const float *t, const float *g, float in, float out, uint8_t far_, int add) {
    float ci = cosf(in / 57.29578f), co = cosf(out / 57.29578f); int x, y; ci *= ci; co *= co;
    for (y = 0; y < th; y++, m += pitch) {
        float vy = t[2] + (t[3] - t[2]) * ((y + 0.5f) * tile / h);
        for (x = 0; x < tw; x++) {
            float vx = t[0] + (t[1] - t[0]) * ((x + 0.5f) * tile / w), d = vx * g[0] + vy * g[1] - g[2], c = d * d, l = vx * vx + vy * vy + 1;
            uint8_t v = d <= 0 ? far_ : c >= ci * l ? 0 : c >= co * l ? 5 : far_;
            if (!add || v < m[x]) m[x] = v;
        }
    }
}
typedef struct { float msOn, msOff; uint32_t tOn, tOff; } GpuTimes; /* GPU time with/without foveation and when it was measured */

typedef int32_t XrResult;
typedef uint64_t XrHandle;
#define EXPORT __declspec(dllexport)

static HMODULE g_self, g_orig;
static wchar_t g_dir[MAX_PATH];
static int g_srgb = 1, g_dlss = 1, g_mvec = 1, g_mouse = 1, g_height = 1, g_freeze = 1, g_preset = 0;
static volatile LONG64 g_vrSeen; /* QPC time of the last xrEndFrame */
static CRITICAL_SECTION g_cs;
static FILE *g_log;

static char g_lb[65536]; static int g_ln; static int g_async;
static void log_flush(void) { /* the file is written by the log thread, never by a game thread while VR runs */
    static char t[65536]; EnterCriticalSection(&g_cs); int n = g_ln; memcpy(t, g_lb, n); g_ln = 0; LeaveCriticalSection(&g_cs);
    if (g_log && n) { fwrite(t, 1, n, g_log); fflush(g_log); }
}
static void logf_(const char *fmt, ...) {
    char b[1200]; SYSTEMTIME t; GetLocalTime(&t);
    int n = snprintf(b, 32, "%02d:%02d:%02d ", t.wHour, t.wMinute, t.wSecond);
    va_list a; va_start(a, fmt); int m = vsnprintf(b + n, sizeof b - n - 2, fmt, a); va_end(a);
    n += m < 0 ? 0 : m > (int)sizeof b - n - 3 ? (int)sizeof b - n - 3 : m; b[n++] = '\n';
    EnterCriticalSection(&g_cs); if (g_ln + n <= (int)sizeof g_lb) { memcpy(g_lb + g_ln, b, n); g_ln += n; } LeaveCriticalSection(&g_cs);
    if (!g_async) log_flush();
}

static char g_bad[160]; /* parts that do not fit this version of the game, shown in the settings panel */
static void bad(const char *n) { if (!strstr(g_bad, n) && strlen(g_bad) + strlen(n) + 3 < sizeof g_bad) { if (g_bad[0]) strcat(g_bad, ", "); strcat(g_bad, n); } }

static void *orig(const char *name) {
    if (!g_orig) {
        wchar_t p[MAX_PATH + 40];
        swprintf(p, MAX_PATH + 40, L"%lsopenxr_loader_orig.dll", g_dir);
        g_orig = LoadLibraryW(p);
        if (!g_orig) { logf_("ERROR: openxr_loader_orig.dll not loadable (%lu)", GetLastError()); return NULL; }
    }
    return (void *)GetProcAddress(g_orig, name);
}

/* ---------- OpenXR ---------- */
typedef XrResult (*PFN_fmt)(XrHandle, uint32_t, uint32_t *, int64_t *);
typedef XrResult (*PFN_end)(XrHandle, const void *);
typedef XrResult (*PFN_wait)(XrHandle, const void *, void *);
static LONG64 now(void); static int vr_active(void);
/* ---- Quad views ----
 * Written by Sele81 for "PMR Quad Views" (MIT License, see LICENSE_quadviews.txt), which is based on version 1.2 of this mod; taken over into it (files qv/v2*.h).
 * The game draws four pictures instead of two: the surroundings of both eyes in few pixels, and a small sharp one per eye that follows your eyes. */
static struct { int on, fw, fh, edge, dz, dlss, in, out, eye, snd, meas, conv, up, one; } v2s = { 0, 25, 23, 20, 15, 5, 11, 6, 1, 0, 0, 1, 0, 2 }; /* section [QuadViews] of the ini file */
static const int v2q0[11] = { 0, 25, 23, 20, 15, 1, 5, 11, 6, 0, 2 }; static void flat_work(void); static int v2steam /* the headset software is SteamVR */, v2_active, v2_bad, v2_can; /* running now; not possible in this version of the game; can be switched while the game is running */ static volatile LONG v2later; static void v2_tick(void *st);
static volatile LONG v2sNew; static int v2maskExt; static volatile LONG v2outer = 11; /* model of the surroundings: 11 = K, 6 = F */
static const void *v2_layers(const void *info); static void v2_plan(int pl, LONG64 t); static void v2_mark(int k); static void v2_push(int k, float ms); static void v2_free(int all); static int v2_init(void);
static void v2_pass(void *rc, uint8_t *d, const uint64_t *box); static void v2_rate(void *rc, int r); static void v2_clean(uint32_t e, void *cmd); static void v2_clean_tag(uint32_t e, const uint8_t *res, uint32_t w, uint32_t h); static void v2_depth(uint32_t e, void *cmd); static void v2_depth_tag(const uint8_t *res, uint32_t w, uint32_t h); static void v2_proj(const float *m);
static void v2_live(void); static void v2_dead(void); static int v2_size(int h); static void v2_logwork(void); static int v2_four(void); static void v2_created(const void *info, XrHandle sc); static void v2_releasing(XrHandle sc); static void mon_releasing(XrHandle sc); static void mon_end(void); static void mon_work(void); static void mon_depth(uint32_t e, void *cmd, ID3D12Resource *in, uint32_t s); static int v2_view_of(const void *scene); static int v2_tan(int id, float *t); static void v2_learn(int k, const float *m); static uint32_t v2_id(uint32_t k); static LONG v2mirN, v2mirS; static volatile LONG v2aimE; /* eye in which the distance for the sharp part is read */ static __thread int t_v2; /* the picture this thread is working on: 0 not known, else id + 1 */
#define V2_KNOWN t_v2

EXPORT XrResult xrEnumerateSwapchainFormats(XrHandle s, uint32_t cap, uint32_t *count, int64_t *out) {
    static PFN_fmt f; if (!f) f = (PFN_fmt)orig("xrEnumerateSwapchainFormats");
    if (!f) return -2; /* XR_ERROR_RUNTIME_FAILURE */
    if (!g_srgb || !count) return f(s, cap, count, out);
    int64_t all[256]; uint32_t n = 0;
    XrResult r = f(s, 0, &n, NULL);
    if (r < 0 || n == 0 || n > 256) return f(s, cap, count, out);
    r = f(s, n, &n, all);
    if (r < 0) return r;
    int have = 0; uint32_t i, k = 0;
    for (i = 0; i < n; i++) if (all[i] == 29 || all[i] == 91) have = 1;
    if (have) { for (i = 0; i < n; i++) if (all[i] != 28 && all[i] != 87) all[k++] = all[i]; }
    else k = n;
    static LONG once;
    if (!InterlockedExchange(&once, 1)) {
        char b[600]; int o = 0;
        for (i = 0; i < k && o < 560; i++) o += snprintf(b + o, sizeof b - o, " %lld", (long long)all[i]);
        logf_("swapchain formats: runtime %u, offered to game %u (sRGB available: %d):%s", n, k, have, b);
    }
    *count = k;
    if (cap == 0) return 0;
    if (cap < k || !out) return -11; /* XR_ERROR_SIZE_INSUFFICIENT */
    memcpy(out, all, k * sizeof *out);
    return 0;
}

static volatile LONG g_eye;          /* DLSS evaluations since the last xrEndFrame */
static LONG64 g_freq;
static volatile LONG g_drive; /* stereo picture right now */
static volatile LONG g_usedIds;
static int cmpf(const void *a, const void *b) { float x = *(float *)a, y = *(float *)b; return (x > y) - (x < y); }
static LONG64 now(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }

/* ---------- centre the view once after the start ----------
 * The game only recentres at race start or on request, so its menu can be anywhere. Trigger the game's own function once
 * the headset is worn: head upright, calm for 1.5 s, but not perfectly still like a headset lying on a table.
 * Game object (found when it creates its VIEW space): +80h session, +90h raw LOCAL space, +98h VIEW space, vtable slot 7 = recentre. */
static int g_center, g_yaw, g_tilt; static LONG64 g_driveT; /* since when the stereo picture is on */ static uint8_t *g_hmd; static int g_cArmed = 1, g_cDriven, g_cStill, g_cGo;
/* Recentring with the button of the headset moves the raw space. The runtime announces it with an event, but the game ignores that and keeps its own correction for the old
 * zero point, so the driver ends up beside the seat. Centre again as soon as the head is calm. */
static int g_reFix = 1; static uint8_t *g_hmdO; static volatile LONG g_cRe; static int64_t g_cReT;
static float g_cMin[6], g_cMax[6]; static int g_cN; static LONG64 g_cT0, g_cFirst;
/* The game takes the viewing direction from an arcsine, which only covers -90..90 degrees: with the headset's zero direction
 * further away than that, the view is mirrored to a wrong place. Same function with the correct angle.
 * +0Bh pose valid, +0Dh use x/z, +0Eh use height, +D0h head rotation (x,y,z,w), +E0h head position in the raw space. */
typedef uint8_t (*PFN_setpose)(void *, const float *);
static PFN_setpose g_setpose; static void (*o_recenter)(void *);
/* Seat: moves the driver in the car, in cm (up, forward, right). The zero point is moved the other way, seen in the direction the view was centred to. */
static int g_seat[3]; static struct { void *hmd; float n[7], a; } g_ctr; static volatile LONG g_seatGo;
static void seat_pose(void) {
    float n[7], t = 2 * g_ctr.a, r = g_seat[2] / 100.f, b = -g_seat[1] / 100.f; memcpy(n, g_ctr.n, sizeof n);
    n[4] -= r * cosf(t) + b * sinf(t); n[5] -= g_seat[0] / 100.f; n[6] -= b * cosf(t) - r * sinf(t); g_setpose(g_ctr.hmd, n);
}
static void h_recenter(void *hmd) {
    const uint8_t *o = hmd; const float *q = (const float *)(o + 0xD0), *p = (const float *)(o + 0xE0);
    if (!o[0xB] || !*(const XrHandle *)(o + 0x80) || !*(const XrHandle *)(o + 0x90)) return;
    float sx = 2 * (q[0] * q[2] + q[3] * q[1]), cz = 1 - 2 * (q[0] * q[0] + q[1] * q[1]);
    if (sx * sx + cz * cz < 0.01f) { o_recenter(hmd); return; } /* looking straight up or down */
    float a = atan2f(sx, cz) / 2, s = sinf(a), c = cosf(a), n[7] = { 0, s, 0, c, o[0xD] ? p[0] : 0, o[0xE] ? p[1] : 0, o[0xD] ? p[2] : 0 };
    if (g_tilt) {
        /* Optional: take over the tilt of the head as well (1 = up/down, 2 = also sideways), up to 20 degrees. The game centres
         * by itself in the first seconds of a race; keep the previous tilt then, the driver may be looking at the wheel. */
        static float tx, tz; /* half angles */
        if (!(g_drive && now() - g_driveT < 12 * g_freq)) {
            float up = 2 * (q[3] * q[0] - q[1] * q[2]); /* height of the viewing direction = sin(pitch) */
            float pi = asinf(up > 1 ? 1 : up < -1 ? -1 : up) / 2, ro = atan2f(2 * (q[0] * q[1] + q[3] * q[2]), 1 - 2 * (q[0] * q[0] + q[2] * q[2])) / 2;
            tx = fabsf(pi) < 0.1746f ? pi : 0; tz = g_tilt > 1 && fabsf(ro) < 0.1746f ? ro : 0;
        }
        float x = sinf(tx), w = cosf(tx), z = sinf(tz), v = cosf(tz); /* yaw * pitch * roll */
        float px = c * x, py = s * w, pz = -s * x, pw = c * w;
        n[0] = px * v + py * z; n[1] = py * v - px * z; n[2] = pz * v + pw * z; n[3] = pw * v - pz * z;
        logf_("tilt: up/down %.1f, sideways %.1f deg", tx * 114.59156f, tz * 114.59156f);
    }
    g_ctr.hmd = hmd; g_ctr.a = a; memcpy(g_ctr.n, n, sizeof n); seat_pose();
}
static int patch_yaw(uint8_t **slot, uint8_t *f, uint8_t *lo, uint8_t *hi) {
    static const uint8_t c[] = { 0x48,0x89,0x5C,0x24,0x18, 0x57, 0x48,0x83,0xEC,0x60 };
    DWORD old; int32_t d;
    if (f[0x131] != 0x48 || f[0x132] != 0x8B || f[0x133] != 0xCB || f[0x134] != 0xE8) return 0; /* mov rcx,rbx / call setpose */
    memcpy(&d, f + 0x135, 4); uint8_t *t = f + 0x139 + d;
    if (t < lo || t + sizeof c > hi || memcmp(t, c, sizeof c)) return 0;
    g_setpose = (PFN_setpose)t; o_recenter = (void (*)(void *))f;
    if (!VirtualProtect(slot, 8, PAGE_READWRITE, &old)) return 0;
    *slot = (uint8_t *)h_recenter; VirtualProtect(slot, 8, old, &old); return 1;
}
static void find_hmd(XrHandle s, XrHandle *space) {
    static const uint8_t a[] = { 0x48,0x89,0x5C,0x24,0x08, 0x55, 0x48,0x8B,0xEC, 0x48,0x81,0xEC,0x80,0x00,0x00,0x00, 0x80,0x79,0x0B,0x00, 0x48,0x8B,0xD9 };
    uint8_t *b = (uint8_t *)GetModuleHandleW(NULL), *o = (uint8_t *)space - 0x98; IMAGE_NT_HEADERS64 *nt = (void *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    uint8_t *e = b + nt->OptionalHeader.SizeOfImage, *v = NULL, *f = NULL; int ok = 0;
    if (!g_center && !g_yaw && !g_reFix) return;
    if (!((uintptr_t)o & 7) && *(XrHandle *)(o + 0x80) == s) {
        v = *(uint8_t **)o;
        if (v > b && v + 0x40 < e) { f = *(uint8_t **)(v + 0x38); ok = f == (uint8_t *)h_recenter || (f > b && f + 0x140 < e && !memcmp(f, a, sizeof a)); }
    }
    g_hmdO = ok ? o : NULL; g_hmd = ok && g_center ? o : NULL; g_cN = 0; g_ctr.hmd = NULL;
    int y = ok && g_yaw && (f == (uint8_t *)h_recenter || patch_yaw((uint8_t **)(v + 0x38), f, b, e));
    if (g_yaw && !y) bad("CenterFix");
    if (g_center && !ok) bad("AutoCenter");
    logf_("CenterFix: %s", !g_yaw ? "off" : y ? "active" : "NOT applied (code not found, different game version?)");
    logf_("AutoCenter: %s", !g_center ? "off" : ok ? "ready" : "NOT possible (object not found, different game version?)");
}
typedef XrResult (*PFN_poll)(XrHandle, void *);
EXPORT XrResult xrPollEvent(XrHandle in, void *ev) {
    static PFN_poll f; if (!f) f = (PFN_poll)orig("xrPollEvent");
    if (!f) return -2;
    XrResult r = f(in, ev);
    if (r == 0 && ev && *(const int32_t *)ev == 40) { /* XrEventDataReferenceSpaceChangePending: 18h type of the space, 20h time of the change */
        int ty = *(const int32_t *)((const uint8_t *)ev + 0x18); static LONG n; if (n++ < 40) logf_("the headset was recentred (space %d)%s", ty, ty == 2 && g_reFix && g_hmdO ? ", centring the view again" : "");
        if (ty == 2 && g_reFix && g_hmdO) { g_cReT = *(const int64_t *)((const uint8_t *)ev + 0x20); g_cRe = 1; }
    }
    return r;
}
static void re_center(const uint8_t *o, int64_t time, const uint8_t *l) { /* wait until the head is upright and calm for 0.3 s: the headset may just be put on */
    static float a[3], b[3]; static LONG64 t0; const float *q = (const float *)(l + 0x18), *p = (const float *)(l + 0x28); LONG64 t = now(); int i; (void)o;
    if (g_cRe == 1) { if (time < g_cReT) return; g_cRe = 2; t0 = 0; }
    if ((*(const uint64_t *)(l + 0x10) & 3) != 3 || 1 - 2 * (q[0] * q[0] + q[2] * q[2]) < 0.85f) { t0 = 0; return; }
    if (!t0) { t0 = t; memcpy(a, p, 12); memcpy(b, p, 12); }
    for (i = 0; i < 3; i++) { if (p[i] < a[i]) a[i] = p[i]; if (p[i] > b[i]) b[i] = p[i]; if (b[i] - a[i] > 0.06f) { t0 = 0; return; } }
    if (t - t0 > g_freq * 3 / 10) { g_cRe = 0; g_cGo = 2; }
}
static void hz_pose(float *p); static void hz_frame(const void *info); static void hz_next(void); static void hz_report(void);
typedef XrResult (*PFN_loc)(XrHandle, XrHandle, int64_t, void *);
EXPORT XrResult xrLocateSpace(XrHandle space, XrHandle base, int64_t time, void *loc) {
    static PFN_loc f; if (!f) f = (PFN_loc)orig("xrLocateSpace");
    if (!f) return -2;
    XrResult r = f(space, base, time, loc);
    if (g_hmdO && r >= 0 && loc && (*(const uint64_t *)((const uint8_t *)loc + 0x10) & 3) == 3 && space == *(XrHandle *)(g_hmdO + 0x98) && base == *(XrHandle *)(g_hmdO + 0x88)) hz_pose((float *)((uint8_t *)loc + 0x18));
    if (g_cRe && g_hmdO && r >= 0 && loc && space == *(XrHandle *)(g_hmdO + 0x98) && base == *(XrHandle *)(g_hmdO + 0x90)) re_center(g_hmdO, time, loc);
    if (!g_hmd || r < 0 || !loc || g_cDriven || space != *(XrHandle *)(g_hmd + 0x98) || base != *(XrHandle *)(g_hmd + 0x90)) return r;
    if (g_drive) { g_cDriven = 1; return r; } /* never during a race; the game centres at race start itself */
    LONG64 t = now(); if (!g_cFirst) g_cFirst = t;
    if (t - g_cFirst < 2 * g_freq) return r;
    const uint8_t *l = loc; const float *q = (const float *)(l + 0x18), *p = (const float *)(l + 0x28); int i, moved = 0, bad = (*(const uint64_t *)(l + 0x10) & 3) != 3;
    float c[6] = { p[0], p[1], p[2], -2 * (q[0] * q[2] + q[3] * q[1]), -2 * (q[1] * q[2] - q[3] * q[0]), -1 + 2 * (q[0] * q[0] + q[1] * q[1]) };
    if (1 - 2 * (q[0] * q[0] + q[2] * q[2]) < 0.85f) bad = 1; /* tilted by more than about 30 degrees */
    if (bad) { g_cN = 0; return r; }
    if (!g_cN) { memcpy(g_cMin, c, sizeof c); memcpy(g_cMax, c, sizeof c); g_cT0 = t; }
    g_cN++;
    for (i = 0; i < 6; i++) {
        if (c[i] < g_cMin[i]) g_cMin[i] = c[i]; if (c[i] > g_cMax[i]) g_cMax[i] = c[i];
        float d = g_cMax[i] - g_cMin[i]; if (d > (i < 3 ? 0.08f : 0.2f)) { g_cN = 0; g_cStill = 0; return r; } /* still moving a lot */
        if (d > (i < 3 ? 0.0015f : 0.005f)) moved = 1;
    }
    if (t - g_cT0 < g_freq * 3 / 2 || g_cN < 15) return r;
    g_cN = 0;
    if (!moved) { if (++g_cStill >= 4) g_cArmed = 1; } /* put down before the first race: centre again when it is put back on */
    else { g_cStill = 0; if (g_cArmed) { g_cArmed = 0; g_cGo = 1; } }
    return r;
}
static void center_now(void) { /* main loop, between two frames, where the game's scripts call it as well */
    int w = g_cGo; g_cGo = 0; if (!g_hmdO || (w == 1 && (!g_hmd || g_cDriven))) return;
    logf_(w == 1 ? "AutoCenter: headset is worn, centring the view" : w == 2 ? "RecenterFix: centring the view again" : "panel: centring the view");
    (*(void (***)(void *))g_hmdO)[7](g_hmdO);
}

/* ---------- frame timing (only for the log) ---------- */
#define CARALL 21 /* the most that can be set is one less; this means all */
static int g_carMax[2] = { CARALL, CARALL }, g_carOk, g_carNear[2], g_carShown[2]; static void car_frame(void); /* 0 in the view, 1 in the mirrors: set by the user, near, drawn. See car_code.h */
static void gaze_update(int64_t time); static void fov_report(void); static void ini_watch(void); static void pn_work(void); static void fov_frame(const void *info, LONG ev); static const void *ring_layers(XrHandle sess, const void *info, LONG ev); static void dlss_apply(void); static volatile LONG g_preNew; /* DLSS model changed: bit per eye */ static int g_menuUp; /* menu frames are being sent */ static int g_hasPl; /* the game sent a stereo picture in the last frame */ static volatile int g_missAll, g_pnMiss; static volatile float g_pnFps; static int g_fov, g_fovOk, g_rState, g_pnState; static GpuTimes g_gt;
typedef struct { int32_t type; void *next; int64_t pdt, period; uint32_t render; } FState; /* XrFrameState */
static float *g_evOut, g_efEv; static LONG g_efFn; static void gd_frame(const void *info); static float g_per; /* ms per refresh of the headset */ static void whole_end(void); static void lg_frame(int drive);
static float g_ft[2][4096]; static int g_fi, g_nft, g_miss, g_ev, g_mLoop, g_mDraw; static LONG64 g_tWait, g_gp, g_gpOld, g_dp; static LONG64 g_last, g_winT, g_pdt, g_menuSince;
static volatile LONG g_fn;              /* frame number */
static uint32_t g_endTid;               /* thread of the game's main loop */
static double g_cpuS; static int g_cpuN; static struct { float *ft; int n, miss, ev, loop, draw; double sec; } g_rep; static volatile LONG g_repOn; static HANDLE g_evLog;
static float ms_(LONG64 d) { return (float)(d * 1000.0 / g_freq); }
static void pump_report(void);
static DWORD WINAPI log_thread(void *a) {
    (void)a; SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        WaitForSingleObject(g_evLog, 250); if (g_fov) pn_work(); ini_watch(); if (v2_active) v2_logwork();
        if (g_repOn) {
            float *f = g_rep.ft; int n = g_rep.n; qsort(f, n, sizeof(float), cmpf);
            logf_("fps %.1f | missed refreshes %d (main loop %d, drawing on the CPU %d, GPU or other %d) | frame ms median %.1f p95 %.1f p99 %.1f max %.1f | DLSS evals/frame %.2f",
                  n / g_rep.sec, g_rep.miss, g_rep.loop, g_rep.draw, g_rep.miss - g_rep.loop - g_rep.draw, f[n / 2], f[(int)(n * 0.95)], f[(int)(n * 0.99)], f[n - 1], (double)g_rep.ev / n);
            { int n = g_cpuN; double s = g_cpuS; g_cpuN = 0; g_cpuS = 0; if (n > 0) logf_("   processor: %.2f ms per frame for drawing", s / n); }
            pump_report(); hz_report(); if (g_fov) fov_report(); g_repOn = 0;
        }
        log_flush();
    }
}
EXPORT XrResult xrWaitFrame(XrHandle s, const void *i, void *st) {
    static PFN_wait f; if (!f) f = (PFN_wait)orig("xrWaitFrame");
    if (!f) return -2;
    v2_tick(st);
    LONG64 v2_in = now(); if (v2_active && g_last) v2_push(2, ms_(v2_in - g_last));
    g_gpOld = g_gp; g_gp = g_last ? now() - g_last : 0; /* main loop between two frames */
    XrResult r = f(s, i, st); FState *o = st; g_tWait = now(); if (v2_active) v2_push(3, ms_(g_tWait - v2_in));
    if (r >= 0 && o && o->period > 0) {
        LONG64 m = g_pdt ? (o->pdt - g_pdt + o->period / 2) / o->period - 1 : 0;
        if (m > 0 && m < 1000) {
            g_miss += (int)m; g_missAll += (int)m;
            if (g_gp > g_freq * 6 / 1000 || g_gpOld > g_freq * 6 / 1000) g_mLoop += (int)m; else if (g_dp > g_freq * 9 / 1000) g_mDraw += (int)m;
        }
        g_pdt = o->pdt; g_per = o->period / 1e6f;
    }
    if (r >= 0 && o && g_fov) gaze_update(o->pdt);
    return r;
}
/* ---- MenuWidth ----
 * Width of the menu surface in the headset, in % of what the game sets. The mouse pointer is a second surface that lies on it. The game fills in both anew
 * for every frame; should it ever keep one, the value written here is recognized and not scaled twice. */
static int g_menuW = 100;
static void menu_quads(const void *info) {
    uint32_t k, n = 0, c = *(const uint32_t *)((const uint8_t *)info + 0x1C); uint8_t *const *l = *(uint8_t *const *const *)((const uint8_t *)info + 0x20); float q = g_menuW / 100.f;
    static struct { uint8_t *l; float w, x, ow, ox; } m[4];
    for (k = 0; l && k < c && n < 4; k++) if (l[k] && *(const int *)l[k] == 36) {
        float *x = (float *)(l[k] + 0x58), *w = (float *)(l[k] + 0x64);
        if (!n) { static LONG once; if (!once++) logf_("menu in the headset: %.2f x %.2f m, %.2f m away, width %d %%", *w, *(const float *)(l[k] + 0x68), -*(const float *)(l[k] + 0x60), g_menuW); }
        if (m[n].l != l[k] || *w != m[n].ow || *x != m[n].ox) { m[n].l = l[k]; m[n].w = *w; m[n].x = *x; }
        *w = m[n].ow = m[n].w * q; *x = m[n].ox = m[n].x * q; n++;
    }
}
static XrResult hz_end(PFN_end f, XrHandle s, const void *use, const void *info);
EXPORT XrResult xrEndFrame(XrHandle s, const void *info) {
    static PFN_end f; if (!f) f = (PFN_end)orig("xrEndFrame");
    if (!f) return -2;
    LONG ev = InterlockedExchange(&g_eye, 0); g_dp = g_tWait ? now() - g_tWait : 0;
    XrResult r;
    { static LONG64 t0; static int c, m0; LONG64 t = now(); c++; if (!t0) { t0 = t; c = 0; m0 = g_missAll; } if (t - t0 >= g_freq) { g_pnFps = (float)(c * (double)g_freq / (t - t0)); g_pnMiss = g_missAll - m0; t0 = t; c = 0; m0 = g_missAll; } }
    int pl = 0; if (info) { /* the menu is only made of quad layers, a projection layer (type 35) with two views means the stereo picture is on, with or without DLSS */
        uint32_t k, c = *(const uint32_t *)((const uint8_t *)info + 0x1C); const uint8_t *const *l = *(const uint8_t *const *const *)((const uint8_t *)info + 0x20);
        for (k = 0; l && k < c; k++) if (l[k] && *(const int *)l[k] == 35 && *(const uint32_t *)(l[k] + 0x20) == 2) pl = 1;
    }
    if (info) menu_quads(info);
    g_hasPl = pl; g_menuUp = !pl && info && *(const uint32_t *)((const uint8_t *)info + 0x1C) > 0;
    gd_frame(info);
    if (g_evOut && *g_evOut != 0 && g_fn - g_efFn > 20) *g_evOut = g_efEv = 0; /* no picture of the eyes any more */
    if (g_fov) { lg_frame(pl && ev >= 2); whole_end(); }
    hz_frame(pl ? info : NULL);
    if (v2_active) { const void *pan = ring_layers(s, info, ev), *use; v2_push(1, ms_(g_dp)); if (v2s.meas) v2_mark(1); use = v2_layers(pan); r = hz_end(f, s, use, info);
        if (r < 0 && use != info) { static LONG n; if (n++ < 5) logf_("Quad views: the headset refused the picture (%d)", r); if (n == 30) v2_dead(); r = hz_end(f, s, info, info); } }
    else { const void *use = g_fov ? ring_layers(s, info, ev) : info; r = hz_end(f, s, use, info);
      if (r < 0 && use != info) { static LONG n; if (n++ < 5) logf_("rings: frame refused (%d), switched off", r); g_rState = g_pnState = -1; r = hz_end(f, s, info, info); } }
    hz_next();
    if (g_fov) fov_frame(info, ev);
    LONG64 t = now(); g_vrSeen = t; g_ev += ev; g_endTid = GetCurrentThreadId();
    if (ev >= 2 || pl) { if (!g_drive) g_driveT = t; g_drive = 1; g_menuSince = 0; }
    else if (g_drive) { if (!g_menuSince) g_menuSince = t; else if (t - g_menuSince > 5 * g_freq) g_drive = 0; }
    if (!g_evLog) { g_async = 1; g_evLog = CreateEventW(NULL, FALSE, FALSE, NULL); CloseHandle(CreateThread(NULL, 0, log_thread, NULL, 0, NULL)); g_winT = t; }
    else if (g_nft < 4096) g_ft[g_fi][g_nft++] = ms_(t - g_last);
    g_cpuS += ms_(g_dp); g_cpuN++;
    { static LONG n; if (g_last && t - g_last > g_freq / 2 && n++ < 60) logf_("long frame: %.0f ms%s", ms_(t - g_last), g_drive ? " (driving)" : ""); }
    g_last = t;
    if (t - g_winT >= 10 * g_freq && g_nft > 0 && !g_repOn) {
        g_rep.ft = g_ft[g_fi]; g_rep.n = g_nft; g_rep.miss = g_miss; g_rep.ev = g_ev; g_rep.loop = g_mLoop; g_rep.draw = g_mDraw; g_rep.sec = (double)(t - g_winT) / g_freq;
        g_fi ^= 1; g_nft = g_miss = g_ev = g_mLoop = g_mDraw = 0; g_winT = t; g_repOn = 1; SetEvent(g_evLog);
    }
    InterlockedIncrement(&g_fn); car_frame();
    if (g_cGo) center_now();
    if (InterlockedExchange(&g_seatGo, 0) && g_setpose) { if (g_ctr.hmd && g_ctr.hmd == g_hmdO) seat_pose(); else { g_cGo = 3; center_now(); } }
    if (v2_active) v2_plan(pl && r >= 0, t);
    dlss_apply();
    return r;
}

/* ---------- input messages ----------
 * Fast wheels and pedals (1000-2000 reports per second) flood the game's window with raw input messages. Now and then
 * fetching them gets slow, and since the main loop empties the queue in one go, a frame can take 10-30 ms longer.
 * Limit the time per frame; what is left stays in the queue, in order, and is fetched in the next frames. */
static volatile LONG g_pn; /* settings panel is open */
static int g_key = VK_RETURN; static wchar_t g_keyN[16] = L"Enter";
static void key_read(const wchar_t *ini) { /* PanelKey: Enter, F1-F12, Insert, Delete, Home, End, Space, a letter or a digit; always together with Ctrl */
    static const struct { const wchar_t *n; int k; } t[] = { { L"Enter", VK_RETURN }, { L"Insert", VK_INSERT }, { L"Delete", VK_DELETE }, { L"Home", VK_HOME }, { L"End", VK_END }, { L"Space", VK_SPACE } };
    wchar_t v[16]; int i, k = 0; GetPrivateProfileStringW(L"Fix", L"PanelKey", L"Enter", v, 16, ini);
    for (i = 0; i < 6; i++) if (!_wcsicmp(v, t[i].n)) { k = t[i].k; wcscpy(v, t[i].n); }
    if (!k && (v[0] | 32) == L'f' && v[1]) { i = _wtoi(v + 1); if (i >= 1 && i <= 12) { k = VK_F1 + i - 1; v[0] = L'F'; } }
    if (!k && v[0] && !v[1]) { wchar_t c = v[0] >= L'a' && v[0] <= L'z' ? v[0] - 32 : v[0]; if ((c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9')) { k = c; v[0] = c; } }
    if (k) { g_key = k; wcscpy(g_keyN, v); } else logf_("PanelKey: '%ls' is not known, using Enter", v);
}
static int g_pump; static BOOL (WINAPI *o_peek)(LPMSG, HWND, UINT, UINT, UINT);
static volatile LONG g_cut, g_pumpN, g_pumpMaxUs; /* per log line */
/* The game empties the queue several times per frame (once per SDL_PollEvent), so the limit is for all of them together. */
static LONG64 g_pStart, g_pUsed, g_pCutT; static int g_pCnt, g_pBehind, g_pCut; static LONG g_pFrame; /* main thread only */
static void pump_frame_end(void) {
    LONG us = (LONG)(g_pUsed * 1000000 / g_freq); if (us > g_pumpMaxUs) g_pumpMaxUs = us;
    InterlockedExchangeAdd(&g_pumpN, g_pCnt);
    if (g_pCut) { g_pBehind++; InterlockedIncrement(&g_cut); } else g_pBehind = 0;
    g_pUsed = 0; g_pCnt = 0; g_pCut = 0; g_pStart = 0;
}
static BOOL WINAPI h_peek(LPMSG m, HWND w, UINT a, UINT b, UINT f) {
    if (w || !g_drive || !vr_active() || GetCurrentThreadId() != g_endTid) return o_peek(m, w, a, b, f);
    if (g_pFrame != g_fn) { pump_frame_end(); g_pFrame = g_fn; }
    LONG64 t = now();
    if (g_pCut) { if (t - g_pCutT < g_freq / 20) return FALSE; pump_frame_end(); } /* no new frame for 50 ms: go on anyway */
    if (!g_pStart) g_pStart = t;
    /* 1.5 ms per frame; more if the queue does not get empty for half a second */
    if (g_pCnt && g_pUsed + t - g_pStart > g_freq * (g_pBehind > 90 ? 60 : g_pBehind > 45 ? 30 : 15) / 10000) {
        g_pCut = 1; g_pCutT = t; g_pUsed += t - g_pStart; g_pStart = 0; return FALSE;
    }
    BOOL r = o_peek(m, w, a, b, f);
    if (r && g_fov && m && (m->message == WM_KEYDOWN || m->message == WM_SYSKEYDOWN) && (m->wParam == (WPARAM)g_key || (g_pn && m->wParam >= VK_LEFT && m->wParam <= VK_DOWN)) && (GetAsyncKeyState(VK_CONTROL) & 0x8000)) m->message = WM_NULL; /* keys for the settings panel */
    if (r) g_pCnt++; else { g_pUsed += now() - g_pStart; g_pStart = 0; }
    return r;
}
static void pump_report(void) {
    LONG n = InterlockedExchange(&g_pumpN, 0), c = InterlockedExchange(&g_cut, 0), u = InterlockedExchange(&g_pumpMaxUs, 0);
    if (n) logf_("   input messages: %ld, longest %.1f ms per frame, %ld frames left some for the next", n, u / 1000.0, c);
}
static int patch_import(const char *dll, const char *fn, void *hook, void **old) {
    uint8_t *b = (uint8_t *)GetModuleHandleW(NULL); IMAGE_NT_HEADERS64 *nt = (void *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[1]; IMAGE_IMPORT_DESCRIPTOR *d = (void *)(b + dd->VirtualAddress);
    if (!dd->VirtualAddress) return 0;
    for (; d->Name; d++) {
        if (_stricmp((char *)(b + d->Name), dll) || !d->OriginalFirstThunk) continue;
        IMAGE_THUNK_DATA64 *o = (void *)(b + d->OriginalFirstThunk), *f = (void *)(b + d->FirstThunk);
        for (; o->u1.AddressOfData; o++, f++) {
            if (IMAGE_SNAP_BY_ORDINAL64(o->u1.Ordinal) || strcmp((char *)((IMAGE_IMPORT_BY_NAME *)(b + o->u1.AddressOfData))->Name, fn)) continue;
            DWORD p; *old = (void *)f->u1.Function;
            if (!VirtualProtect(&f->u1.Function, 8, PAGE_READWRITE, &p)) return 0;
            f->u1.Function = (ULONGLONG)hook; VirtualProtect(&f->u1.Function, 8, p, &p); return 1;
        }
    }
    return 0;
}

/* ---------- foveated rendering ----------
 * The engine can bind a shading rate image per render pass (variable rate shading, tier 2), but only fills it by image
 * content, and the feature is off at the highest quality. Bind our own image to the scene passes of each eye instead: full
 * detail where you look, one shading result per 2x2 or 4x4 pixels further out. Edges of objects keep the full resolution.
 * The centre follows the eye tracker if the OpenXR runtime offers XR_EXT_eye_gaze_interaction, otherwise it is straight ahead. */
typedef ID3D12GraphicsCommandList5 CL;
static struct { int tier, tile, extra; } g_cap = { -1, 0, 0 };
static int g_fovCfg; /* foveated rendering as saved; quad views keep it off while they are running */ static int g_fovOn = 1, g_fovFar = 4; static volatile LONG g_cfg; /* counts changes of the settings while the game is running */
static int g_pnFixed, g_fovEye = 1, g_fovTest, g_fovDiag; static float g_fovA[4] = { 15, 30, 24, 38 }; /* degrees: eye tracked inner/outer, fixed inner/outer */
static volatile LONG g_lastEv; static volatile LONG g_inW, g_inH; /* DLSS evaluations in the last frame, size of its input */
static CRITICAL_SECTION g_fcs;
static struct { float t[4], q[4], p[3]; int ok; } g_view[2]; /* tan of left/right/up/down, orientation, position; as submitted by the game */
static int g_nPass[3], g_nWrong; /* scene passes per eye and unknown ones, for the log */
/* Which OpenXR view (0 left, 1 right) the game draws first and second. PMR draws the right eye first; do not rely on it, but compare
 * the projection matrix the game gives to DLSS with the angles of the views. -1 = not known yet. */
static volatile LONG g_side[2] = { -1, -1 };
static void side_learn(uint32_t e, const float *m) { /* m: view to clip, m[2] = horizontal shift = (right + left) / (right - left) */
    if (e > 1 || !g_view[0].ok || !g_view[1].ok || !(m[0] > 0.1f)) return;
    float d[2]; int j; for (j = 0; j < 2; j++) { const float *t = g_view[j].t; d[j] = fabsf(m[2] - (t[1] + t[0]) / (t[1] - t[0])) + fabsf(m[0] - 2 / (t[1] - t[0])); }
    j = d[1] < d[0]; if (d[j] > 0.02f || fabsf(d[0] - d[1]) < 0.02f) return; /* not this projection, or both views are the same */
    if (g_side[e] != j) { static LONG n; g_side[e] = j; if (n++ < 20) logf_("Foveated: the game draws the %s eye %s", j ? "right" : "left", e ? "second" : "first"); }
}
static struct { float d[3]; int fixed; } g_ring[2]; /* direction in use, for the coloured rings */
static volatile LONG g_efEye; /* the eye in which distance and brightness are measured: the one on the side of the gaze */ static int g_gGot; /* the headset offers eye tracking */ static float g_gazeLag; static int g_gzN, g_gzBad, g_gzLost;
static volatile LONG g_gazeOk; static float g_gaze[3] = { 0, 0, -1 }; static LONG64 g_gazeT;
static CL *(*g_getcl)(void *); static void (*o_rate1)(void *, int); static void (*o_rate3)(void *, int, int, int);
static struct { void *volatile rc; volatile LONG on; } g_act[64];
static volatile LONG *act(void *rc, int add) {
    int i; for (i = 0; i < 64; i++) {
        if (g_act[i].rc == rc) return &g_act[i].on;
        if (!g_act[i].rc) { if (!add) return NULL; void *o = InterlockedCompareExchangePointer((void *volatile *)&g_act[i].rc, rc, NULL); if (!o || o == rc) return &g_act[i].on; }
    }
    return NULL;
}
static void set_rate(void *rc) { /* the engine sets rates per material without combiners, which would switch the image off */
    static const D3D12_SHADING_RATE_COMBINER cb[2] = { D3D12_SHADING_RATE_COMBINER_PASSTHROUGH, D3D12_SHADING_RATE_COMBINER_MAX };
    static const uint8_t map[7] = { 0, 1, 4, 5, 6, 9, 10 };
    int r = *(int *)((uint8_t *)rc + 0x2420); CL *c = g_getcl(rc);
    if (c) ID3D12GraphicsCommandList5_RSSetShadingRate(c, (D3D12_SHADING_RATE)(r >= 0 && r < 7 ? map[r] : 0), cb);
}
static void h_rate1(void *rc, int r) { int o = *(int *)((uint8_t *)rc + 0x2420); o_rate1(rc, r); if (v2_active) { v2_rate(rc, r); return; } if (o != r) { volatile LONG *a = act(rc, 0); if (a && *a) set_rate(rc); } }
static void h_rate3(void *rc, int r, int x, int y) { int o = *(int *)((uint8_t *)rc + 0x2420); o_rate3(rc, r, x, y); if (v2_active) { v2_rate(rc, r); return; } if (o != r) { volatile LONG *a = act(rc, 0); if (a && *a) set_rate(rc); } }
static ID3D12Resource *native(const uint8_t *t) {
    if (!t) return NULL;
    const uint8_t *p = *(const uint8_t *const *)(t + (*(const int *)(t + 0x10) == 4 ? 0xA0 : 0x98)); if (!p) return NULL;
    if (*(const int *)(t + 0x10) == 4) { p = *(const uint8_t *const *)(p + 0x38); return p ? *(ID3D12Resource *const *)(p + 0x38) : NULL; }
    return *(ID3D12Resource *const *)(p + 0x40);
}

/* GPU time from the first scene pass to the end of the right eye. The game records its passes on several threads, so every scene
 * pass gets a time stamp and the earliest one counts. Per frame: 0-3 before/after DLSS of the left and right eye, 4-15 scene passes. */
#define TSN 8
#define TSQ 16
static struct { ID3D12QueryHeap *h; ID3D12Resource *rb; const volatile uint64_t *m; double tick; uint32_t f; int bits, ns, on, bad; LONG fn; struct { int pend, on, ns; LONG fn; } s[TSN]; } T;
static float g_dR[64]; static volatile LONG g_dN; /* GPU time of DLSS, the last 64 values */
static float g_gpu[2][1024], g_gpuD[1024]; static volatile LONG g_ngpu[2], g_ngpuD; static ID3D12CommandQueue *g_queue;
static LONG64 g_phaseT; static volatile LONG g_phase = 1;
static ID3D12Resource *buffer(ID3D12Device *dv, UINT64 n, D3D12_HEAP_TYPE ty, D3D12_RESOURCE_STATES st) {
    D3D12_HEAP_PROPERTIES hp = { .Type = ty, .CreationNodeMask = 1, .VisibleNodeMask = 1 }; ID3D12Resource *r = NULL;
    D3D12_RESOURCE_DESC d = { .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, .Width = n, .Height = 1, .DepthOrArraySize = 1, .MipLevels = 1, .SampleDesc = { 1, 0 }, .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR };
    return SUCCEEDED(ID3D12Device_CreateCommittedResource(dv, &hp, D3D12_HEAP_FLAG_NONE, &d, st, NULL, &IID_ID3D12Resource, (void **)&r)) ? r : NULL;
}
/* ---- GPU time of the whole frame ----
 * From the first render pass of the engine (shadows, mirrors) to the end of its work, measured with a small command list at the end of the frame. */
#define WS 6
#define WQ 32
static struct { ID3D12QueryHeap *h; ID3D12Resource *rb; const volatile uint64_t *m; double tick; ID3D12CommandAllocator *a[WS]; ID3D12GraphicsCommandList *l; ID3D12Fence *f; UINT64 v[WS], vn; int ns[WS], st, cur; volatile LONG n, on; } W;
/* LightTest=n switches LightFix on and off every n seconds while driving and compares the times. Each phase is compared with the average of the ones before and after it. */
static int g_lights = 1, g_lgOk, g_lgTest, g_lgOn = 1; static struct { float v[2][2048]; int n[2]; } g_lg;
static void lg_add(int k, float ms) { if (g_lg.n[k] < 2048) g_lg.v[k][g_lg.n[k]++] = ms; }
static void lg_frame(int drive) { /* once per frame. 0 = graphics card, 1 = processor */
    static LONG64 t0; static float m[3][2]; static int st, cnt; static double sum[2], sq[2]; LONG64 t = now(); int k, i;
    if (!g_lgTest || !g_lgOk) return;
    if (!drive) { t0 = 0; st = 0; g_lgOn = 1; return; }
    if (!t0) { t0 = t; g_lg.n[0] = g_lg.n[1] = 0; } if (t - t0 < g_freq / 2) { g_lg.n[0] = g_lg.n[1] = 0; return; } /* the results come some frames later */
    lg_add(1, ms_(g_dp)); if (t - t0 < g_lgTest * g_freq) return;
    if (g_lg.n[0] < 30) st = 0; else {
        memmove(m, m + 1, 2 * sizeof *m); for (k = 0; k < 2; k++) { qsort(g_lg.v[k], g_lg.n[k], sizeof(float), cmpf); m[2][k] = g_lg.v[k][g_lg.n[k] / 2]; }
        if (++st >= 3) { float d[2]; cnt++; for (k = 0; k < 2; k++) { d[k] = (m[1][k] - (m[0][k] + m[2][k]) / 2) * (g_lgOn ? -1 : 1); sum[k] += d[k]; sq[k] += d[k] * d[k]; }
            if (cnt % 4 == 0) { float a[2], e[2]; for (i = 0; i < 2; i++) { a[i] = (float)(sum[i] / cnt); e[i] = (float)sqrt(fabs(sq[i] / cnt - a[i] * a[i]) / cnt); }
                logf_("LightTest: LightFix costs %+.2f ms (+-%.2f) on the graphics card, %+.2f ms (+-%.2f) on the processor, %d comparisons; now %.2f and %.2f ms", a[0], e[0], a[1], e[1], cnt, m[2][0], m[2][1]); } } }
    g_lgOn = !g_lgOn; t0 = t; g_lg.n[0] = g_lg.n[1] = 0;
}
static float g_wR[64], g_wL[1024]; static volatile LONG g_wN, g_wLN; /* the last 64 values for the panel, all of 10 s for the log */
static void whole_start(CL *c) { if (W.on != 1 || ID3D12GraphicsCommandList5_GetType(c) != D3D12_COMMAND_LIST_TYPE_DIRECT) return; LONG i = InterlockedIncrement(&W.n) - 1; if (i < WQ - 1) ID3D12GraphicsCommandList5_EndQuery(c, W.h, D3D12_QUERY_TYPE_TIMESTAMP, W.cur * WQ + i); }
static void whole_end(void) { /* before xrEndFrame: the game has submitted everything */
    int i, k; if (W.st < 0 || !g_queue || !g_hasPl) { InterlockedExchange(&W.on, 0); return; }
    if (!W.st) { W.st = -1; ID3D12Device *dv = NULL; UINT64 fq = 0; void *m = NULL; D3D12_QUERY_HEAP_DESC q = { D3D12_QUERY_HEAP_TYPE_TIMESTAMP, WQ * WS, 0 };
        if (FAILED(ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&dv)) || !dv || FAILED(ID3D12CommandQueue_GetTimestampFrequency(g_queue, &fq)) || !fq || FAILED(ID3D12Device_CreateQueryHeap(dv, &q, &IID_ID3D12QueryHeap, (void **)&W.h)) || !(W.rb = buffer(dv, 8 * WQ * WS, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST)) || FAILED(ID3D12Resource_Map(W.rb, 0, NULL, &m)) || FAILED(ID3D12Device_CreateFence(dv, 0, 0, &IID_ID3D12Fence, (void **)&W.f))) return;
        for (i = 0; i < WS; i++) if (FAILED(ID3D12Device_CreateCommandAllocator(dv, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&W.a[i]))) return;
        if (FAILED(ID3D12Device_CreateCommandList(dv, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, W.a[0], NULL, &IID_ID3D12GraphicsCommandList, (void **)&W.l))) return;
        ID3D12GraphicsCommandList_Close(W.l); W.m = m; W.tick = 1000. / fq; W.st = 1; }
    if (W.on == 1 && W.n > 0 && SUCCEEDED(ID3D12CommandAllocator_Reset(W.a[W.cur])) && SUCCEEDED(ID3D12GraphicsCommandList_Reset(W.l, W.a[W.cur], NULL))) {
        int b = W.cur * WQ, n = W.n < WQ - 1 ? W.n : WQ - 1; ID3D12GraphicsCommandList_EndQuery(W.l, W.h, D3D12_QUERY_TYPE_TIMESTAMP, b + WQ - 1);
        ID3D12GraphicsCommandList_ResolveQueryData(W.l, W.h, D3D12_QUERY_TYPE_TIMESTAMP, b, n, W.rb, 8 * b); ID3D12GraphicsCommandList_ResolveQueryData(W.l, W.h, D3D12_QUERY_TYPE_TIMESTAMP, b + WQ - 1, 1, W.rb, 8 * (b + WQ - 1));
        if (SUCCEEDED(ID3D12GraphicsCommandList_Close(W.l))) { ID3D12CommandList *x = (ID3D12CommandList *)W.l; ID3D12CommandQueue_ExecuteCommandLists(g_queue, 1, &x); W.ns[W.cur] = n; W.v[W.cur] = ++W.vn; ID3D12CommandQueue_Signal(g_queue, W.f, W.vn); W.cur = (W.cur + 1) % WS; } }
    UINT64 dn = ID3D12Fence_GetCompletedValue(W.f);
    for (i = 0; i < WS; i++) if (W.v[i] && W.v[i] <= dn) { const volatile uint64_t *m = W.m + i * WQ; uint64_t a = m[0], e = m[WQ - 1]; W.v[i] = 0; for (k = 1; k < W.ns[i]; k++) if (m[k] < a) a = m[k]; float ms = e > a ? (float)((e - a) * W.tick) : 0; if (ms < 0.2f || ms > 200) continue; g_wR[g_wN & 63] = ms; InterlockedIncrement(&g_wN); if (g_lgTest) lg_add(0, ms); if (g_wLN < 1024) { g_wL[g_wLN] = ms; InterlockedIncrement(&g_wLN); } }
    W.n = 0; InterlockedExchange(&W.on, !W.v[W.cur] && (g_pn || g_lgTest || g_fn % 8 == 0)); /* every frame only while the panel is open */
}
static float dlss_ms(void) { float t[64]; int n = g_dN < 64 ? g_dN : 64; if (n < 12 || g_lastEv < 2) return 0; memcpy(t, g_dR, sizeof t); qsort(t, n, sizeof *t, cmpf); return t[n / 2]; }
static float whole_ms(void) { float t[64]; int n = g_wN < 64 ? g_wN : 64; if (n < 20) return 0; memcpy(t, g_wR, sizeof t); qsort(t, n, sizeof *t, cmpf); return t[n / 2]; }
/* ---- texture detail ----
 * Texture detail: with DLSS the game chooses the mip level with log2(render / output size) - 0.5, NVIDIA recommends - 1.0. Add the difference where the
 * game takes over the value (for its texture samplers and for loading the textures). */
static int g_follow = 1; /* the panel follows the head */ static int g_tex, g_col[3] = { 100, 100, 100 }; /* 0-2; brightness, contrast, saturation in % */ static int g_texOk;
static float h_bias(float b) {
    static float last = 9; static LONG n; float v = b < -0.01f ? b - 0.25f * g_tex : b; /* 0 without upscaling */
    if (v != last && n++ < 40) logf_("texture detail %d: mip bias %.2f instead of %.2f", g_tex, v, b);
    last = v; return v;
}
static uint8_t *code_find(const uint8_t *p, int n) { /* the only place with these bytes */
    uint8_t *b = (uint8_t *)GetModuleHandleW(NULL), *hit = NULL, *q, *e; int i; IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew); IMAGE_SECTION_HEADER *sc = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, sc++) {
        if (!(sc->Characteristics & IMAGE_SCN_MEM_EXECUTE) || sc->Misc.VirtualSize < 1024) continue;
        for (q = b + sc->VirtualAddress, e = q + sc->Misc.VirtualSize - 512; q < e && (q = memchr(q, p[0], e - q)); q++) if (!memcmp(q, p, n)) { if (hit) return NULL; hit = q; }
    }
    return hit;
}
static int jump_to(uint8_t *at, const void *to) { /* 14 bytes: jmp [rip+0] */
    DWORD old; if (!VirtualProtect(at, 14, PAGE_EXECUTE_READWRITE, &old)) return 0;
    at[0] = 0xFF; at[1] = 0x25; memset(at + 2, 0, 4); memcpy(at + 6, &to, 8); VirtualProtect(at, 14, old, &old); FlushInstructionCache(GetCurrentProcess(), at, 14); return 1;
}
static int patch_tex(void) {
    static const uint8_t p[] = { 0xF3,0x0F,0x10,0xB0,0x54,2,0,0, 0x0F,0x28,0xCE, 0x49,0x8D,0x8F,0,0x23,0,0, 0xE8 }; uint8_t *h = code_find(p, sizeof p), *t; DWORD old; void *f;
    if (!h || memcmp(h - 7, "\x49\x8B\x87\x50\x86\0", 7) || memcmp(h + 0x1C, "\x41\x0F\x57\xF0\x0F\x28\xCE\x48\x8B\xC8\xE8", 11)) return 0;
    uint8_t c[] = { 0xF3,0x0F,0x10,0x80,0x54,2,0,0, 0xFF,0x15,0x1A,0,0,0, 0x0F,0x28,0xF0, 0x0F,0x28,0xCE, 0x49,0x8D,0x8F,0,0x23,0,0, 0xFF,0x25,0x0F,0,0,0 }; /* xmm0 = [rax+254]; call h_bias; xmm6 = xmm1 = xmm0; the rest as before */
    t = VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); if (!t) return 0;
    memcpy(t, c, sizeof c); f = (void *)h_bias; memcpy(t + 40, &f, 8); f = h + 18; memcpy(t + 48, &f, 8); return VirtualProtect(t, 64, PAGE_EXECUTE_READ, &old) && jump_to(h, t);
}
enum { P_ON, P_PRESET, P_IN, P_OUT, P_RATE, P_RINGS, P_TEST, P_DLSS, P_MODEL, P_SHARP, P_TEX, P_BRI, P_CON, P_SAT, P_EYE, P_LIGHT, P_FOCUS, P_MIRON, P_MIR0, P_MIR7 = P_MIR0 + 7 /* two lines for each mirror */, P_VON, P_VW, P_VBACK = P_VW + 6 /* as in g_vmS */, P_CARV, P_CARM, P_HUD, P_HZ = P_HUD + 3 /* as in g_hdS */, P_MON, P_MONB, P_MOND, P_MONC, P_MONU, P_MONS /* as in g_monS */, P_CENTER, P_SEATU, P_SEATF, P_SEATR, P_HOR, P_FOLLOW, P_MENUW, P_TILT, P_QW, P_QH, P_QUP, P_QEDGE, P_QDZ, P_QDEP, P_QOUT, P_QONE, P_N }; /* the main switch comes first */
static int g_pnSel;
/* ---- Sharpness ----
 * The game's sharpness setting does nothing with DLSS: the engine only passes it on to DLSS, which ignores it since version 3.1. Its own sharpening pass only
 * runs after FSR and XeSS. So sharpen the output of DLSS here, directly after it was written: the difference to the average at 1 and at 2.5 pixels distance is
 * added, on brightness only (no coloured edges), relative to the local brightness because the picture is still HDR, and limited by the darkest and brightest
 * neighbour so that nothing starts to flicker. While the line is selected in the panel, the left half of the view stays as it was, to compare. */
static const char g_shHlsl[] =
"Texture2D<float4> S : register(t0); RWTexture2D<float4> D : register(u0); SamplerState B : register(s0); cbuffer C : register(b0) { uint2 sz; float k; float split; };\n"
"float Y(float3 c) { return dot(max(c, 0.0), float3(0.299, 0.587, 0.114)); }\n"
"float L(int x, int y) { return Y(S.Load(int3(clamp(x, 0, (int)sz.x - 1), clamp(y, 0, (int)sz.y - 1), 0)).rgb); }\n"
"float M(float2 p) { return Y(S.SampleLevel(B, p / float2(sz), 0).rgb); }\n"
"[numthreads(8, 8, 1)] void main(uint3 p : SV_DispatchThreadID) {\n"
"  if (p.x >= sz.x || p.y >= sz.y) return;\n"
"  int x = (int)p.x, y = (int)p.y; float4 o = S.Load(int3(x, y, 0)); float2 u = float2(p.xy) + 0.5; float l = max(Y(o.rgb), 0.000001);\n"
"  float4 n = float4(L(x, y - 1), L(x - 1, y), L(x + 1, y), L(x, y + 1));\n"
"  float4 m = float4(M(u + float2(-0.5, -2.5)), M(u + float2(2.5, -0.5)), M(u + float2(0.5, 2.5)), M(u + float2(-2.5, 0.5)));\n"
"  float a = (2.0 * l + dot(n + m, float4(1, 1, 1, 1))) * 0.1 + 0.00001;\n"
"  if (split > 0.0 && abs(u.x - split) < 1.6) { D[p.xy] = float4(a * 4.0, a * 4.0, a * 4.0, o.a); return; }\n"
"  if (u.x < split) return;\n"
"  float e = l / (l + a); n = n / (n + a); m = m / (m + a);\n"
"  float4 lo = min(n, m), hi = max(n, m); float mn = min(e, min(min(lo.x, lo.y), min(lo.z, lo.w))), mx = max(e, max(max(hi.x, hi.y), max(hi.z, hi.w))), r = mx - mn;\n"
"  float c = e + k * r / (r + 0.03) * (1.2 * (e - dot(n, float4(0.25, 0.25, 0.25, 0.25))) + 2.0 * (e - dot(m, float4(0.25, 0.25, 0.25, 0.25))));\n"
"  c = clamp(c, max(mn - 0.6 * r * k, 0.3 * mn), min(mx + 0.96 * r * k * (1.0 - mx), 0.99));\n"
"  D[p.xy] = float4(max(o.rgb, 0.0) * (a * c / ((1.0 - c) * l)), o.a);\n"
"}\n";
static int g_sharp; /* percent */ static volatile LONG g_shSt; /* 0 not tried, 1 ready, -1 not possible */
static ID3D12RootSignature *g_shRs; static ID3D12PipelineState *g_shPs; static ID3D12DescriptorHeap *g_shH; static UINT g_shInc, g_shN; static __thread ID3D12Resource *g_outRes; static __thread uint32_t g_outSt; /* several pictures can be recorded at the same time */ static int g_outW, g_outH;
static struct { ID3D12Resource *r; UINT64 w; UINT h; DXGI_FORMAT f; LONG used; } g_shT[2]; static struct { ID3D12Resource *r; LONG fn; } g_shOld[8];
#define SHN 64 /* descriptor pairs in the ring */
static void sh_init(void) { /* log thread: compiling the shader takes a while */
    LONG st = -1; ID3D12Device *dv = NULL; void *code = NULL, *sig = NULL; const char *why = "device";
    typedef HRESULT (WINAPI *PC)(const void *, SIZE_T, const char *, const void *, void *, const char *, const char *, UINT, UINT, void **, void **); typedef HRESULT (WINAPI *PS)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, void **, void **);
    HMODULE m = LoadLibraryW(L"d3dcompiler_47.dll"); PC dc = m ? (PC)GetProcAddress(m, "D3DCompile") : NULL; HMODULE d12 = GetModuleHandleW(L"d3d12.dll"); PS ds = d12 ? (PS)GetProcAddress(d12, "D3D12SerializeRootSignature") : NULL;
    if (SUCCEEDED(ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&dv)) && dv) do {
        why = "compiler"; void *err = NULL; if (!dc || !ds || FAILED(dc(g_shHlsl, sizeof g_shHlsl - 1, NULL, NULL, NULL, "main", "cs_5_0", 1 << 15, 0, &code, &err)) || !code) { if (err) logf_("Sharpness: %.300s", (const char *)ID3D10Blob_GetBufferPointer((ID3D10Blob *)err)); break; }
        D3D12_DESCRIPTOR_RANGE rg[2] = { { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0 }, { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 1 } }; D3D12_ROOT_PARAMETER rp[2]; memset(rp, 0, sizeof rp);
        rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[0].DescriptorTable.NumDescriptorRanges = 2; rp[0].DescriptorTable.pDescriptorRanges = rg; rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[1].Constants.Num32BitValues = 4;
        D3D12_STATIC_SAMPLER_DESC sm = { .Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT, .AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER, .MaxLOD = 1 };
        D3D12_ROOT_SIGNATURE_DESC rd = { 2, rp, 1, &sm, D3D12_ROOT_SIGNATURE_FLAG_NONE }; why = "root signature"; if (FAILED(ds(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, NULL)) || !sig) break;
        if (FAILED(ID3D12Device_CreateRootSignature(dv, 0, ID3D10Blob_GetBufferPointer((ID3D10Blob *)sig), ID3D10Blob_GetBufferSize((ID3D10Blob *)sig), &IID_ID3D12RootSignature, (void **)&g_shRs))) break;
        D3D12_COMPUTE_PIPELINE_STATE_DESC pd = { 0 }; pd.pRootSignature = g_shRs; pd.CS.pShaderBytecode = ID3D10Blob_GetBufferPointer((ID3D10Blob *)code); pd.CS.BytecodeLength = ID3D10Blob_GetBufferSize((ID3D10Blob *)code);
        why = "pipeline"; if (FAILED(ID3D12Device_CreateComputePipelineState(dv, &pd, &IID_ID3D12PipelineState, (void **)&g_shPs))) break;
        D3D12_DESCRIPTOR_HEAP_DESC hd = { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2 * SHN, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 }; if (FAILED(ID3D12Device_CreateDescriptorHeap(dv, &hd, &IID_ID3D12DescriptorHeap, (void **)&g_shH))) break;
        g_shInc = ID3D12Device_GetDescriptorHandleIncrementSize(dv, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); st = 1;
    } while (0);
    if (code) ID3D10Blob_Release((ID3D10Blob *)code);
    if (sig) ID3D10Blob_Release((ID3D10Blob *)sig);
    if (st < 0) logf_("Sharpness: NOT possible (%s)", why);
    InterlockedExchange(&g_shSt, st);
}
static ID3D12Resource *sh_temp(ID3D12Device *dv, const D3D12_RESOURCE_DESC *o) {
    int i, k; for (i = 0; i < 2; i++) if (g_shT[i].r && g_shT[i].w == o->Width && g_shT[i].h == o->Height && g_shT[i].f == o->Format) { g_shT[i].used = g_fn; return g_shT[i].r; }
    k = !g_shT[0].r ? 0 : !g_shT[1].r ? 1 : g_shT[1].used - g_shT[0].used < 0; if (g_shT[k].r) { i = 0; while (i < 8 && g_shOld[i].r) i++; if (i == 8) return NULL; g_shOld[i].r = g_shT[k].r; g_shOld[i].fn = g_fn; g_shT[k].r = NULL; } /* the graphics card may still be using it */
    D3D12_HEAP_PROPERTIES hp = { .Type = D3D12_HEAP_TYPE_DEFAULT, .CreationNodeMask = 1, .VisibleNodeMask = 1 }; D3D12_RESOURCE_DESC d = *o; d.Flags = D3D12_RESOURCE_FLAG_NONE; d.MipLevels = 1; d.Alignment = 0; d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN; ID3D12Resource *r = NULL;
    if (FAILED(ID3D12Device_CreateCommittedResource(dv, &hp, (D3D12_HEAP_FLAGS)0x1000 /* not zeroed */, &d, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void **)&r)) && FAILED(ID3D12Device_CreateCommittedResource(dv, &hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void **)&r))) return NULL;
    g_shT[k].r = r; g_shT[k].w = o->Width; g_shT[k].h = o->Height; g_shT[k].f = o->Format; g_shT[k].used = g_fn; return r;
}
static void sh_bar(D3D12_RESOURCE_BARRIER *b, ID3D12Resource *r, D3D12_RESOURCE_STATES x, D3D12_RESOURCE_STATES y) { memset(b, 0, sizeof *b); b->Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b->Transition.pResource = r; b->Transition.Subresource = 0; b->Transition.StateBefore = x; b->Transition.StateAfter = y; }
static struct { ID3D12Resource *b; int st, k, n; LONG fn; LONG64 t; UINT p; DXGI_FORMAT f; } g_shC; /* check: is the picture really sharper afterwards? */
#define SCW 512
#define SCH 64
static float half_(uint16_t v) { int e = v >> 10 & 31, m = v & 1023; float f = e ? ldexpf(1.f + m / 1024.f, e - 15) : ldexpf(m / 1024.f, -14); return v >> 15 ? -f : f; }
static float sh_px(const uint8_t *q, int x) { /* green is enough */
    if (g_shC.f == DXGI_FORMAT_R11G11B10_FLOAT) { uint32_t v; memcpy(&v, q + 4 * x, 4); v = v >> 11 & 2047; int e = v >> 6, m = v & 63; return e ? ldexpf(1.f + m / 64.f, e - 15) : ldexpf(m / 64.f, -14); }
    uint16_t h; memcpy(&h, q + 8 * x + 2, 2); return half_(h);
}
static void sh_result(void) {
    void *m = NULL; int i, x, y; double g[2] = { 0, 0 }; if (g_shC.st != 1 || g_fn - g_shC.fn < 6) return;
    g_shC.st = 0; if (FAILED(ID3D12Resource_Map(g_shC.b, 0, NULL, &m)) || !m) return;
    for (i = 0; i < 2; i++) for (y = 0; y < SCH; y++) { const uint8_t *q = (uint8_t *)m + (size_t)g_shC.p * (y + i * SCH); for (x = 0; x + 1 < SCW; x++) { float a = sh_px(q, x), b = sh_px(q, x + 1); g[i] += fabsf(a - b) / (a + b + 1e-5f); } }
    ID3D12Resource_Unmap(g_shC.b, 0, NULL); logf_("Sharpness check at %d %%: local contrast %.4f before, %.4f after (%+.0f %%)", g_shC.k, g[0] / (SCW * SCH), g[1] / (SCW * SCH), g[0] > 0 ? 100 * (g[1] / g[0] - 1) : 0);
}
static int sh_check(ID3D12Device *dv, const D3D12_RESOURCE_DESC *d, DXGI_FORMAT vf) { /* 1 = copy a part of the picture this time */
    static int lk = -1; LONG64 t = now(); if (vf == DXGI_FORMAT_R32G32B32A32_FLOAT || g_shC.st || g_shC.n >= 40 || d->Width < 3 * SCW || d->Height < 3 * SCH || t - g_shC.t < g_freq * 2 || lk == g_sharp) return 0;
    if (!g_shC.b) { D3D12_HEAP_PROPERTIES hp = { .Type = D3D12_HEAP_TYPE_READBACK, .CreationNodeMask = 1, .VisibleNodeMask = 1 }; D3D12_RESOURCE_DESC q = { .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, .Width = SCW * 8 * SCH * 2, .Height = 1, .DepthOrArraySize = 1, .MipLevels = 1, .SampleDesc = { 1, 0 }, .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR };
        if (FAILED(ID3D12Device_CreateCommittedResource(dv, &hp, D3D12_HEAP_FLAG_NONE, &q, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void **)&g_shC.b))) { g_shC.n = 99; return 0; } }
    lk = g_sharp; g_shC.t = t; g_shC.n++; g_shC.k = g_sharp; g_shC.f = vf; g_shC.p = SCW * (vf == DXGI_FORMAT_R11G11B10_FLOAT ? 4 : 8); return 1;
}
static void sh_grab(ID3D12GraphicsCommandList *c, ID3D12Resource *r, const D3D12_RESOURCE_DESC *d, int i) {
    D3D12_TEXTURE_COPY_LOCATION to = { .pResource = g_shC.b, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT }, fr = { .pResource = r, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX };
    to.PlacedFootprint.Offset = (UINT64)g_shC.p * SCH * i; to.PlacedFootprint.Footprint = (D3D12_SUBRESOURCE_FOOTPRINT){ g_shC.f, SCW, SCH, 1, g_shC.p }; UINT x = (UINT)d->Width * 7 / 10 / 8 * 8, y = d->Height * 45 / 100; if (x + SCW > d->Width) x = (UINT)d->Width - SCW;
    D3D12_BOX b = { x, y, 0, x + SCW, y + SCH, 1 }; ID3D12GraphicsCommandList_CopyTextureRegion(c, &to, 0, 0, 0, &fr, &b);
}
static float sh_split(int e, float w) { /* column straight ahead, where the comparison is divided */
    int v = g_side[e]; if (!g_pn || g_pnSel != P_SHARP || v < 0 || v > 1 || !g_view[v].ok) return 0; float l = g_view[v].t[0], r = g_view[v].t[1]; return r - l > 0.1f && l < 0 && r > 0 ? floorf(w * -l / (r - l)) : 0;
}
static void sharpen(ID3D12GraphicsCommandList *c, int e) { /* after DLSS wrote its result; the engine sets everything again afterwards */
    int i, n; ID3D12Resource *o = g_outRes; if (g_sharp <= 0 || g_shSt != 1 || !o || !c) return;
    for (i = 0; i < 8; i++) if (g_shOld[i].r && g_fn - g_shOld[i].fn > 30) { ID3D12Resource_Release(g_shOld[i].r); g_shOld[i].r = NULL; }
    ID3D12Device *dv = NULL; if (FAILED(ID3D12GraphicsCommandList_GetDevice(c, &IID_ID3D12Device, (void **)&dv)) || !dv) return;
    D3D12_RESOURCE_DESC d = { 0 }; ((void *(STDMETHODCALLTYPE *)(ID3D12Resource *, D3D12_RESOURCE_DESC *))o->lpVtbl->GetDesc)(o, &d);
    DXGI_FORMAT vf = d.Format == DXGI_FORMAT_R16G16B16A16_TYPELESS ? DXGI_FORMAT_R16G16B16A16_FLOAT : d.Format == DXGI_FORMAT_R32G32B32A32_TYPELESS ? DXGI_FORMAT_R32G32B32A32_FLOAT : d.Format;
    int fine = (vf == DXGI_FORMAT_R16G16B16A16_FLOAT || vf == DXGI_FORMAT_R11G11B10_FLOAT || vf == DXGI_FORMAT_R32G32B32A32_FLOAT) && (d.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) && d.SampleDesc.Count == 1 && d.MipLevels == 1 && d.DepthOrArraySize == 1;
    { static UINT64 lw; static int n_; if (d.Width != lw && n_++ < 10) { lw = d.Width; logf_("Sharpness: %d %%, picture %llux%u, format %d, state %x%s", g_sharp, (unsigned long long)d.Width, d.Height, d.Format, g_outSt, fine ? "" : " - NOT possible"); } }
    ID3D12Resource *t = fine ? sh_temp(dv, &d) : NULL; if (!t) { ID3D12Device_Release(dv); return; }
    D3D12_RESOURCE_STATES s0 = g_outSt == 0xffffffff ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS : (D3D12_RESOURCE_STATES)g_outSt, ua = D3D12_RESOURCE_STATE_UNORDERED_ACCESS; D3D12_RESOURCE_BARRIER b[2];
    D3D12_CPU_DESCRIPTOR_HANDLE hc; D3D12_GPU_DESCRIPTOR_HANDLE hg; UINT k = 2 * (g_shN++ % SHN) * g_shInc;
    ((void *(STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_CPU_DESCRIPTOR_HANDLE *))g_shH->lpVtbl->GetCPUDescriptorHandleForHeapStart)(g_shH, &hc); ((void *(STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_GPU_DESCRIPTOR_HANDLE *))g_shH->lpVtbl->GetGPUDescriptorHandleForHeapStart)(g_shH, &hg); hc.ptr += k; hg.ptr += k;
    D3D12_SHADER_RESOURCE_VIEW_DESC sv = { 0 }; sv.Format = vf; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1; ID3D12Device_CreateShaderResourceView(dv, t, &sv, hc); hc.ptr += g_shInc;
    D3D12_UNORDERED_ACCESS_VIEW_DESC uv = { 0 }; uv.Format = vf; uv.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D; ID3D12Device_CreateUnorderedAccessView(dv, o, NULL, &uv, hc);
    sh_bar(b, o, s0, D3D12_RESOURCE_STATE_COPY_SOURCE); ID3D12GraphicsCommandList_ResourceBarrier(c, 1, b);
    ID3D12GraphicsCommandList_CopyResource(c, t, o);
    sh_bar(b, o, D3D12_RESOURCE_STATE_COPY_SOURCE, ua); sh_bar(b + 1, t, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE); ID3D12GraphicsCommandList_ResourceBarrier(c, 2, b);
    struct { UINT w, h; float k, p; } cb = { (UINT)d.Width, d.Height, g_sharp / 100.f, sh_split(e, (float)d.Width) };
    ID3D12GraphicsCommandList_SetDescriptorHeaps(c, 1, &g_shH); ID3D12GraphicsCommandList_SetComputeRootSignature(c, g_shRs); ID3D12GraphicsCommandList_SetPipelineState(c, g_shPs); ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(c, 0, hg); ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(c, 1, 4, &cb, 0);
    ID3D12GraphicsCommandList_Dispatch(c, (cb.w + 7) / 8, (cb.h + 7) / 8, 1);
    if (sh_check(dv, &d, vf)) {
        sh_bar(b, o, ua, D3D12_RESOURCE_STATE_COPY_SOURCE); sh_bar(b + 1, t, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE); ID3D12GraphicsCommandList_ResourceBarrier(c, 2, b);
        sh_grab(c, t, &d, 0); sh_grab(c, o, &d, 1); g_shC.fn = g_fn; g_shC.st = 1;
        sh_bar(b, o, D3D12_RESOURCE_STATE_COPY_SOURCE, ua); sh_bar(b + 1, t, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE); ID3D12GraphicsCommandList_ResourceBarrier(c, 2, b);
    }
    sh_bar(b, t, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST); n = 1; if (s0 != ua) sh_bar(b + n++, o, ua, s0); else { memset(b + n, 0, sizeof *b); b[n].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; b[n++].UAV.pResource = o; }
    ID3D12GraphicsCommandList_ResourceBarrier(c, n, b); ID3D12Device_Release(dv);
}
static ID3D12Device *device(CL *c) { static ID3D12Device *d; if (!d) ID3D12GraphicsCommandList5_GetDevice(c, &IID_ID3D12Device, (void **)&d); return d; }
static void ts_mark(CL *c, int i) { /* i: 0-3 as above, 4 = a scene pass */
    if (T.bad || !c || ID3D12GraphicsCommandList5_GetType(c) != D3D12_COMMAND_LIST_TYPE_DIRECT) return;
    if (!T.h) {
        ID3D12Device *dv = device(c); D3D12_QUERY_HEAP_DESC q = { D3D12_QUERY_HEAP_TYPE_TIMESTAMP, TSQ * TSN, 0 }; void *m = NULL; UINT64 fq = 0;
        if (!dv || !g_queue || FAILED(ID3D12CommandQueue_GetTimestampFrequency(g_queue, &fq)) || !fq || !(T.rb = buffer(dv, 8 * TSQ * TSN, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST))
            || FAILED(ID3D12Resource_Map(T.rb, 0, NULL, &m)) || FAILED(ID3D12Device_CreateQueryHeap(dv, &q, &IID_ID3D12QueryHeap, (void **)&T.h))) { T.bad = 1; logf_("GPU timer not available"); return; }
        T.m = m; T.tick = 1000.0 / fq;
    }
    uint32_t s = T.f % TSN;
    if (i == 4) {
        if (T.fn != g_fn) { /* first pass of a new frame: fetch old results */
            int k, j; for (k = 0; k < TSN; k++) if (T.s[k].pend && g_fn - T.s[k].fn >= 5) {
                T.s[k].pend = 0; const volatile uint64_t *m = T.m + TSQ * k; uint64_t a = m[4], b = m[3]; for (j = 1; j < T.s[k].ns; j++) if (m[4 + j] < a) a = m[4 + j];
                float ms = b > a ? (float)((b - a) * T.tick) : 0, dl = (float)((double)(m[1] - m[0] + m[3] - m[2]) * T.tick);
                int o = T.s[k].on; if (o >= 0 && ms > 0.2f && ms < 100) {
                    if (g_ngpu[o] < 1024) { g_gpu[o][g_ngpu[o]] = ms; InterlockedIncrement(&g_ngpu[o]); }
                    if (g_ngpuD < 1024) { g_gpuD[g_ngpuD] = dl; InterlockedIncrement(&g_ngpuD); } g_dR[g_dN & 63] = dl; InterlockedIncrement(&g_dN); }
            }
            T.fn = g_fn; T.ns = 0; T.bits = T.s[s].pend ? -1 : 0; T.on = now() - g_phaseT < g_freq / 2 ? -1 : g_phase && g_fovOn; /* not right after switching */
        }
        if (T.bits || T.ns >= TSQ - 4) return;
        ID3D12GraphicsCommandList5_EndQuery(c, T.h, D3D12_QUERY_TYPE_TIMESTAMP, TSQ * s + 4 + T.ns++); return;
    }
    if (T.fn != g_fn || !T.ns || T.bits != (1 << i) - 1) return;
    ID3D12GraphicsCommandList5_EndQuery(c, T.h, D3D12_QUERY_TYPE_TIMESTAMP, TSQ * s + i); T.bits |= 1 << i;
    if (i == 3) {
        ID3D12GraphicsCommandList5_ResolveQueryData(c, T.h, D3D12_QUERY_TYPE_TIMESTAMP, TSQ * s, 4 + T.ns, T.rb, 8 * TSQ * s);
        T.s[s].on = T.on; T.s[s].ns = T.ns; T.s[s].fn = g_fn; T.s[s].pend = 1; T.f++;
    }
}
static void fov_report(void) {
    float md[2] = { 0, 0 }; int n[2], i;
    for (i = 0; i < 2; i++) { n[i] = g_ngpu[i]; if (n[i] > 0) { qsort(g_gpu[i], n[i], sizeof(float), cmpf); md[i] = g_gpu[i][n[i] / 2]; } g_ngpu[i] = 0; }
    if (g_wLN > 20) { int k = g_wLN; qsort(g_wL, k, sizeof(float), cmpf); logf_("   GPU time of the whole frame: %.2f ms of %.1f ms", g_wL[k / 2], g_per); } g_wLN = 0;
    if (n[0] + n[1] == 0) return;
    if (n[1] > 60) { g_gt.msOn = md[1]; g_gt.tOn = GetTickCount(); }
    if (n[0] > 60) { g_gt.msOff = md[0]; g_gt.tOff = GetTickCount(); }
    if (g_ngpuD > 0) { int k = g_ngpuD; qsort(g_gpuD, k, sizeof(float), cmpf); logf_("   GPU time of DLSS for both eyes: %.2f ms", g_gpuD[k / 2]); g_ngpuD = 0; }
    if (n[0] && n[1]) logf_("   GPU time for both eyes: foveated %.2f ms (%d frames), normal %.2f ms (%d frames), saved %.0f %%", md[1], n[1], md[0], n[0], 100 * (1 - md[1] / md[0]));
    else logf_("   GPU time for both eyes: %s %.2f ms (%d frames)", n[1] ? "foveated" : "normal", md[n[1] ? 1 : 0], n[0] + n[1]);
    logf_("   scene passes first eye %d, second eye %d, unknown %d, wrong guesses %d", g_nPass[0], g_nPass[1], g_nPass[2], g_nWrong); g_nPass[0] = g_nPass[1] = g_nPass[2] = g_nWrong = 0;
    if (g_gzN) logf_("   eye tracker: %d frames, %d without valid gaze, lost for more than 0.5 s %d times, age of the gaze at display time %.0f ms", g_gzN, g_gzBad, g_gzLost, g_gazeLag);
    g_gzN = g_gzBad = g_gzLost = 0;
    logf_("   eye tracking: %s, looking at %.0f deg right, %.0f deg up", g_gazeOk ? "active" : "not active", 57.29578 * atan2(g_gaze[0], -g_gaze[2]), 57.29578 * atan2(g_gaze[1], -g_gaze[2]));
}

/* the shading rate image */
#define RING 6
static struct { ID3D12Resource *tex, *up; uint8_t *map, *ram; int w, h, tw, th, pitch, ring, ok; LONG fn, cfg; float c[16]; } g_img[3]; /* left, right, both (for passes whose eye is not known) */
/* The image is updated with a command list of its own, which is submitted at once. The game records passes in parallel, so a copy inside one
 * of its lists could run after other passes that need it. */
static struct { ID3D12CommandAllocator *a[RING]; UINT64 v[RING]; ID3D12GraphicsCommandList *l; } g_up[3]; static ID3D12Fence *g_upF; static UINT64 g_upV;
static void rot_inv(const float *q, const float *v, float *o) { /* rotate v by the inverse of q */
    float x = -q[0], y = -q[1], z = -q[2], w = q[3], a = 2 * (y * v[2] - z * v[1]), b = 2 * (z * v[0] - x * v[2]), c = 2 * (x * v[1] - y * v[0]);
    o[0] = v[0] + w * a + y * c - z * b; o[1] = v[1] + w * b + z * a - x * c; o[2] = v[2] + w * c + x * b - y * a;
}
#include "hz_code.h"
static void hz_pose(float *p) { if (g_hzR.on) hz_turn(p, p + 4, 0); }
static void fov_dir(int e, float *d) { /* viewing direction in the space of this eye */
    float g[3] = { 0, 0, -1 }, h[4], r[4], n = 0; const float *a = g_view[0].q, *b = g_view[1].q; int i;
    if (g_gazeOk && g_fovEye) memcpy(g, g_gaze, sizeof g);
    float s = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0 ? -1 : 1; const float *q = g_view[e].q;
    for (i = 0; i < 4; i++) { h[i] = a[i] + s * b[i]; n += h[i] * h[i]; }
    n = 1 / sqrtf(n > 1e-6f ? n : 1); for (i = 0; i < 4; i++) h[i] *= n;
    /* r = inverse(head) * eye */
    r[0] = h[3] * q[0] - h[0] * q[3] - h[1] * q[2] + h[2] * q[1]; r[1] = h[3] * q[1] + h[0] * q[2] - h[1] * q[3] - h[2] * q[0];
    r[2] = h[3] * q[2] - h[0] * q[1] + h[1] * q[0] - h[2] * q[3]; r[3] = h[3] * q[3] + h[0] * q[0] + h[1] * q[1] + h[2] * q[2];
    rot_inv(r, g, d);
}
/* ---------- eyes: light adaptation and depth of field, controlled by the eye tracker ----------
 * Behind DLSS a small shader measures in every frame how bright the picture is where you look and how far away that is. The result arrives a few frames later.
 *  EyeLight  Moves the exposure of the game (its "exposure bias"): a dark spot you look at gets brighter, a bright one darker, like eyes that adapt.
 *  EyeFocus  Everything nearer or farther than the thing you look at gets blurred. The blur is that of a real eye: pupil size times difference in dioptres. */
static int g_eyeLight, g_eyeFocus; /* percent */ static float g_efDark; /* night 0-1 */ static int g_efHave; static volatile LONG g_efSt; /* 0 not tried, 1 ready, -1 not possible */ static int g_evOk;
static float *g_evOut; /* the game adds this to its exposure bias */ static float g_efF, g_efK, g_efEv, g_efAvg; /* focus in dioptres, how much of the blur is on (0-1), exposure, mean log2 of the brightness */ static LONG g_efFn; /* frame of the last measurement */
static __thread ID3D12Resource *g_depRes; static __thread uint32_t g_depSt; static float g_proj[4][16];
static const char g_efHlsl[] =
"cbuffer C : register(b0) { uint2 sz; uint2 hs; float4 pr; float foc; float k; float R; float lim; float2 gz; float2 dg; uint id; float flo; };\n"
"Texture2D<float4> S : register(t0); Texture2D<float4> T1 : register(t1); Texture2D<float4> T2 : register(t2); Texture2D<float4> T3 : register(t3); SamplerState B : register(s0);\n"
"float Y(float3 c) { return dot(max(c, 0.0), float3(0.299, 0.587, 0.114)); }\n"
"float dpt(float d) { return min(abs((d * pr.z - pr.x) / (pr.y - d * pr.w)), 20.0); }\n" /* 1 / distance in metres */
"float coc(float p) { float x = foc - p; return clamp(sign(x) * max(abs(x) - 0.12, 0.0) * k, -R, R); }\n" /* radius in half resolution pixels, negative = nearer */
"#ifdef M\n"
"RWByteAddressBuffer O : register(u0); groupshared int A[72];\n"
"[numthreads(24, 24, 1)] void main(uint3 t : SV_GroupThreadID, uint i : SV_GroupIndex) {\n"
"  if (i < 72) A[i] = 0; GroupMemoryBarrierWithGroupSync();\n"
"  float2 g = (float2(t.xy) + 0.5) / 24.0, q = g * 2.0 - 1.0, u; float l, w;\n"
"  l = log2(max(Y(S.SampleLevel(B, g, 0).rgb), flo)); InterlockedAdd(A[0], (int)(l * 1024.0));\n"
"  u = gz + q * 12.0 * dg; if (all(u > 0.0) && all(u < 1.0)) { w = exp(-dot(q, q) * 2.88); l = log2(max(Y(S.SampleLevel(B, u, 0).rgb), flo)); InterlockedAdd(A[1], (int)(w * l * 1024.0)); InterlockedAdd(A[2], (int)(w * 1024.0)); }\n"
"  u = gz + q * 1.8 * dg; if (all(u > 0.0) && all(u < 1.0)) { uint a, b; T1.GetDimensions(a, b); float p = dpt(T1.Load(int3(u * float2(a, b), 0)).r); uint n = min((uint)(p * 10.0), 31u); w = exp(-dot(q, q) * 2.0); InterlockedAdd(A[4 + n], (int)(w * 1024.0)); InterlockedAdd(A[36 + n], (int)(w * p * 1024.0)); }\n"
"  GroupMemoryBarrierWithGroupSync();\n"
"  if (i == 0) { O.Store(0, id); for (uint j = 0; j < 72; j++) O.Store(4 + 4 * j, asuint(A[j])); O.Store(292, id); }\n"
"}\n"
"#endif\n"
"#ifdef P1\n" /* half resolution: colour and blur radius */
"RWTexture2D<float4> D : register(u0);\n"
"[numthreads(8, 8, 1)] void main(uint3 p : SV_DispatchThreadID) {\n"
"  if (p.x >= hs.x || p.y >= hs.y) return; float2 u = (float2(p.xy) + 0.5) / float2(hs); uint a, b; T1.GetDimensions(a, b);\n"
"  float3 c = max(S.SampleLevel(B, u, 0).rgb, 0.0); float l = Y(c); if (l > lim) c *= lim / l; D[p.xy] = float4(c, coc(dpt(T1.Load(int3(u * float2(a, b), 0)).r)));\n"
"}\n"
"#endif\n"
"#ifdef P2\n" /* a point nearer than this one spreads over it by its own radius, a point behind shows through by the radius of this one */
"RWTexture2D<float4> D : register(u0);\n"
"#define N 40\n"
"[numthreads(8, 8, 1)] void main(uint3 p : SV_DispatchThreadID) {\n"
"  if (p.x >= hs.x || p.y >= hs.y) return; float2 c = float2(p.xy) + 0.5; float4 o = S.Load(int3(p.xy, 0)); float3 a = o.rgb, n = 0; float wa = 1, wn = 0, r0 = abs(o.a);\n"
"  for (int i = 0; i < N; i++) { float r = sqrt((i + 0.5) / N) * R, s, t; sincos(i * 2.3999632, s, t); float4 q = S.SampleLevel(B, (c + r * float2(t, s)) / float2(hs), 0);\n"
"    if (q.a < o.a - 0.6) { float x = max(abs(q.a), 0.7), w = saturate(x - r + 0.5) * R * R / (N * x * x); n += q.rgb * w; wn += w; }\n"
"    else { float w = saturate(r0 - r + 0.5); a += q.rgb * w; wa += w; } }\n"
"  float v = saturate(wn); a /= wa; if (wn > 0.0) a = lerp(a, n / wn, v); D[p.xy] = float4(a, v);\n"
"}\n"
"#endif\n"
"#ifdef P3\n" /* put the blurred parts into the picture */
"RWTexture2D<float4> D : register(u0); float CO(int2 p, int2 m) { return coc(dpt(T1.Load(int3(clamp(p, 0, m), 0)).r)); }\n"
"[numthreads(8, 8, 1)] void main(uint3 p : SV_DispatchThreadID) {\n"
"  if (p.x >= sz.x || p.y >= sz.y) return; float2 u = (float2(p.xy) + 0.5) / float2(sz), h = 0.5 / float2(hs);\n"
"  float4 o = S.Load(int3(p.xy, 0)); float3 n = o.rgb;\n"
"  if (k > 0.0) { uint a, b; T1.GetDimensions(a, b); float2 q = u * float2(a, b) - 0.5, w = frac(q); int2 i = (int2)floor(q), m = int2(a, b) - 1; float4 c;\n" /* own blur radius from the full depth picture, soft at the edges */
"    c.x = CO(i, m); c.y = CO(i + int2(1, 0), m); c.z = CO(i + int2(0, 1), m); c.w = CO(i + int2(1, 1), m); c = abs(c); float r = 2.0 * lerp(lerp(c.x, c.y, w.x), lerp(c.z, c.w, w.x), w.y); float4 g = T2.SampleLevel(B, u, 0);\n"
"    float4 v = (T2.SampleLevel(B, u + h, 0) + T2.SampleLevel(B, u - h, 0) + T2.SampleLevel(B, u + float2(h.x, -h.y), 0) + T2.SampleLevel(B, u + float2(-h.x, h.y), 0)) * 0.25; g = lerp(g, v, saturate(max(r * 0.4 - 0.4, v.a * 8.0)));\n"
"    n = lerp(n, g.rgb, max(saturate((r - 0.6) / 1.6), saturate(g.a * 4.0))); }\n"
"  if (any(n != o.rgb)) D[p.xy] = float4(n, o.a);\n"
"}\n"
"#endif\n";
typedef struct { UINT w, h, hw, hh; float pr[4], foc, k, R, lim, gz[2], dg[2]; UINT id; float flo; } EfC;
#define EFN 256 /* blocks of 5 descriptors: 4 textures, 1 output */
#define EFS 6
static ID3D12RootSignature *g_efRs; static ID3D12PipelineState *g_efPs[4]; static ID3D12DescriptorHeap *g_efH; static UINT g_efInc, g_efN, g_efId; static ID3D12Resource *g_efB, *g_efR; static const volatile uint32_t *g_efM; static struct { UINT id; LONG fn; } g_efS[EFS];
static struct { ID3D12Resource *r[2]; UINT w, h; LONG used; } g_efT; /* half resolution pictures, for both eyes */
static void ef_init(void) { /* log thread */
    LONG st = -1; ID3D12Device *dv = NULL; void *sig = NULL, *m = NULL; const char *why = "device"; int i;
    typedef HRESULT (WINAPI *PC)(const void *, SIZE_T, const char *, const void *, void *, const char *, const char *, UINT, UINT, void **, void **); typedef HRESULT (WINAPI *PS)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, void **, void **);
    HMODULE l = LoadLibraryW(L"d3dcompiler_47.dll"); PC dc = l ? (PC)GetProcAddress(l, "D3DCompile") : NULL; HMODULE d12 = GetModuleHandleW(L"d3d12.dll"); PS ds = d12 ? (PS)GetProcAddress(d12, "D3D12SerializeRootSignature") : NULL;
    if (SUCCEEDED(ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&dv)) && dv) do {
        D3D12_DESCRIPTOR_RANGE rg[2] = { { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 4, 0, 0, 0 }, { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 4 } }; D3D12_ROOT_PARAMETER rp[2]; memset(rp, 0, sizeof rp);
        rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[0].DescriptorTable.NumDescriptorRanges = 2; rp[0].DescriptorTable.pDescriptorRanges = rg; rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[1].Constants.Num32BitValues = sizeof(EfC) / 4;
        D3D12_STATIC_SAMPLER_DESC sm = { .Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT, .AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER, .MaxLOD = 1 };
        D3D12_ROOT_SIGNATURE_DESC rd = { 2, rp, 1, &sm, D3D12_ROOT_SIGNATURE_FLAG_NONE }; why = "root signature"; if (!dc || !ds || FAILED(ds(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, NULL)) || !sig) break;
        if (FAILED(ID3D12Device_CreateRootSignature(dv, 0, ID3D10Blob_GetBufferPointer((ID3D10Blob *)sig), ID3D10Blob_GetBufferSize((ID3D10Blob *)sig), &IID_ID3D12RootSignature, (void **)&g_efRs))) break;
        static const char *const nm[4] = { "M", "P1", "P2", "P3" }; for (i = 0; i < 4; i++) {
            struct { const char *n, *d; } mc[2] = { { nm[i], "1" }, { NULL, NULL } }; void *code = NULL, *err = NULL; why = "compiler";
            if (FAILED(dc(g_efHlsl, sizeof g_efHlsl - 1, NULL, mc, NULL, "main", "cs_5_0", 1 << 15, 0, &code, &err)) || !code) { if (err) logf_("Eyes: %.300s", (const char *)ID3D10Blob_GetBufferPointer((ID3D10Blob *)err)); break; }
            D3D12_COMPUTE_PIPELINE_STATE_DESC pd = { 0 }; pd.pRootSignature = g_efRs; pd.CS.pShaderBytecode = ID3D10Blob_GetBufferPointer((ID3D10Blob *)code); pd.CS.BytecodeLength = ID3D10Blob_GetBufferSize((ID3D10Blob *)code);
            HRESULT r = ID3D12Device_CreateComputePipelineState(dv, &pd, &IID_ID3D12PipelineState, (void **)&g_efPs[i]); ID3D10Blob_Release((ID3D10Blob *)code); why = "pipeline"; if (FAILED(r)) break;
        }
        if (i < 4) break;
        D3D12_DESCRIPTOR_HEAP_DESC hd = { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 5 * EFN, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 }; why = "memory"; if (FAILED(ID3D12Device_CreateDescriptorHeap(dv, &hd, &IID_ID3D12DescriptorHeap, (void **)&g_efH))) break;
        g_efInc = ID3D12Device_GetDescriptorHandleIncrementSize(dv, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_HEAP_PROPERTIES hp = { .Type = D3D12_HEAP_TYPE_DEFAULT, .CreationNodeMask = 1, .VisibleNodeMask = 1 }; D3D12_RESOURCE_DESC q = { .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, .Width = 512, .Height = 1, .DepthOrArraySize = 1, .MipLevels = 1, .SampleDesc = { 1, 0 }, .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR, .Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS };
        if (FAILED(ID3D12Device_CreateCommittedResource(dv, &hp, D3D12_HEAP_FLAG_NONE, &q, D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource, (void **)&g_efB)) || !(g_efR = buffer(dv, 512 * EFS, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST)) || FAILED(ID3D12Resource_Map(g_efR, 0, NULL, &m))) break;
        g_efM = m; st = 1;
    } while (0);
    if (sig) ID3D10Blob_Release((ID3D10Blob *)sig);
    if (dv) ID3D12Device_Release(dv);
    logf_("Eyes: %s%s%s", st > 0 ? "ready" : "NOT possible (", st > 0 ? "" : why, st > 0 ? "" : ")"); InterlockedExchange(&g_efSt, st);
}
static float ef_lag(float dt, float tau) { return 1 - expf(-dt / tau); }
static struct { float g[3]; } g_efG[EFS];
static void ef_result(void) { /* new measurement: update focus and exposure. Once per frame, before the first eye */
    static LONG64 last, movT, pendT, logT; static UINT got; static float want, pend = -1, slow, ev, lastD, dir[3], age; static LONG logs; LONG64 t = now(); float dt = last ? (float)((t - last) / (double)g_freq) : 0, b[32], d[32], w = 0; int i, k = -1; last = t; if (dt > 0.1f) dt = 0.1f;
    for (i = 0; i < EFS; i++) if (g_efS[i].id > got && g_fn - g_efS[i].fn >= 3 && g_efM[128 * i] == g_efS[i].id && g_efM[128 * i + 73] == g_efS[i].id && (k < 0 || g_efS[i].id > g_efS[k].id)) k = i;
    if (k >= 0) {
        const volatile int32_t *a = (const volatile int32_t *)g_efM + 128 * k + 1; got = g_efS[k].id; float avg = a[0] / (1024.f * 576), at = a[2] > 0 ? (float)a[1] / a[2] : avg, near_ = want; g_efAvg += (avg - g_efAvg) * (g_efHave ? ef_lag(dt, 0.2f) : 1);
        for (i = 0; i < 32; i++) { b[i] = a[4 + i] / 1024.f; d[i] = a[36 + i] / 1024.f; w += b[i]; }
        if (w > 1) { /* the distance most of the spot has; the present one is preferred */
            float best = -1, x; int n = -1, c = (int)(want * 10); for (i = 0; i < 32; i++) { x = b[i] + (i ? b[i - 1] : 0) + (i < 31 ? b[i + 1] : 0); if (g_efHave && i >= c - 1 && i <= c + 1) x *= 1.8f; if (x > best * 1.0001f) { best = x; n = i; } }
            float s = 0, v = 0; for (i = n - 1; i <= n + 1; i++) if (i >= 0 && i < 32) { s += b[i]; v += d[i]; } if (s > 0) near_ = v / s; }
        /* Another distance counts at once after an eye movement. While the eyes rest it has to last for 0.35 s, so that the focus does not jump at edges, spokes and pillars. */
        const float *g = g_efG[k].g; if (g[0] * dir[0] + g[1] * dir[1] + g[2] * dir[2] < 0.99966f * sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2])) { float l = 1 / sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]); for (i = 0; i < 3; i++) dir[i] = g[i] * l; movT = t; } /* more than 1.5 degrees */
        if (!g_efHave || fabsf(near_ - want) <= (want > 2.5f ? 0.06f * want : 0.15f)) { want = near_; pend = -1; }
        else { if (pend < 0 || fabsf(near_ - pend) > (near_ > 2.5f ? 0.08f * near_ : 0.2f)) pendT = t; pend = near_; if (t - pendT >= (t - movT < g_freq / 4 ? g_freq / 60 : g_freq * 35 / 100)) { want = near_; pend = -1; } }
        float r = at - avg; if (dt >= 0.1f) age = 0; age += dt; if (!g_efHave) { slow = r; g_efF = want; g_efHave = 1; }
        slow += (r - slow) * ef_lag(dt, 2 + (age < 28 ? age : 28)); ev = -(r - 0.8f * slow) * 0.75f; ev = ev < -1.6f ? -1.6f : ev > 2.2f ? 2.2f : ev;
        /* The picture is already exposed. How dark the scene really is tells the exposure of the game (without our part of it): 2^-12 to 2^-15 by day, 2^-4 on an unlit track at night. */
        { static int none; static LONG n; if (w > 1) none = 0; else if (++none == 45 && n++ < 20) logf_("Eyes: nothing measured, gaze %.0f deg right, %.0f deg up, %s eye", atan2f(g[0], -g[2]) * 57.3f, atan2f(g[1], -g[2]) * 57.3f, g_efEye ? "right" : "left"); }
        float ex = g_evOut && g_evOut[3] > 0 ? log2f(g_evOut[3]) - g_efEv : -99, dk = ex > -25 && ex < 8 ? (ex + 9.5f) / 3 : 0; dk = dk < 0 ? 0 : dk > 1 ? 1 : dk; g_efDark += (dk - g_efDark) * ef_lag(dt, 3);
        if (logs < 150 && ((fabsf(want - lastD) > 0.3f && t - logT > g_freq / 5) || t - logT > 10 * g_freq)) { logs++; lastD = want; logT = t; logf_("Eyes: gaze %.0f right %.0f up, looking at %.2f m (focus %.2f m), brightness there %+.1f, exposure %+.2f, blur %d %%, light %d %% | picture %.1f, exposure of the game %.1f, night %.2f", atan2f(g[0], -g[2]) * 57.3f, atan2f(g[1], -g[2]) * 57.3f, want > 0.001f ? 1 / want : 999.f, g_efF > 0.001f ? 1 / g_efF : 999.f, r, g_efEv, g_eyeFocus, g_eyeLight, g_efAvg, ex, g_efDark); }
    }
    if (!g_efHave) return;
    float on = g_gazeOk && g_eyeFocus > 0, e = ev * g_eyeLight / 100.f; g_efF += (want - g_efF) * ef_lag(dt, 0.08f); g_efK += (on - g_efK) * ef_lag(dt, 0.15f); if (g_efK < 0.01f) g_efK = 0;
    g_efEv += (e - g_efEv) * ef_lag(dt, e > g_efEv ? 0.45f : 0.22f);
    if (g_evOut) *g_evOut = g_eyeLight > 0 || fabsf(g_efEv) > 0.01f ? g_efEv : 0;
}
static DXGI_FORMAT dep_fmt(DXGI_FORMAT f) { return f == DXGI_FORMAT_R32_TYPELESS || f == DXGI_FORMAT_D32_FLOAT ? DXGI_FORMAT_R32_FLOAT : f == DXGI_FORMAT_R32G8X24_TYPELESS || f == DXGI_FORMAT_D32_FLOAT_S8X24_UINT ? DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS : f == DXGI_FORMAT_R24G8_TYPELESS || f == DXGI_FORMAT_D24_UNORM_S8_UINT ? DXGI_FORMAT_R24_UNORM_X8_TYPELESS : f == DXGI_FORMAT_R16_TYPELESS || f == DXGI_FORMAT_D16_UNORM ? DXGI_FORMAT_R16_UNORM : f; }
static void ef_run(ID3D12Device *dv, ID3D12GraphicsCommandList *c, int ps, const EfC *cb, ID3D12Resource **t, const DXGI_FORMAT *f, ID3D12Resource *u, DXGI_FORMAT uf, UINT x, UINT y) {
    D3D12_CPU_DESCRIPTOR_HANDLE hc; D3D12_GPU_DESCRIPTOR_HANDLE hg; UINT k = 5 * (g_efN++ % EFN) * g_efInc; int i;
    ((void *(STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_CPU_DESCRIPTOR_HANDLE *))g_efH->lpVtbl->GetCPUDescriptorHandleForHeapStart)(g_efH, &hc); ((void *(STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_GPU_DESCRIPTOR_HANDLE *))g_efH->lpVtbl->GetGPUDescriptorHandleForHeapStart)(g_efH, &hg); hc.ptr += k; hg.ptr += k;
    for (i = 0; i < 4; i++, hc.ptr += g_efInc) { D3D12_SHADER_RESOURCE_VIEW_DESC sv = { 0 }; sv.Format = t[i] ? f[i] : DXGI_FORMAT_R8G8B8A8_UNORM; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1; ID3D12Device_CreateShaderResourceView(dv, t[i], &sv, hc); }
    D3D12_UNORDERED_ACCESS_VIEW_DESC uv = { 0 }; if (ps) { uv.Format = uf; uv.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D; } else { uv.Format = DXGI_FORMAT_R32_TYPELESS; uv.ViewDimension = D3D12_UAV_DIMENSION_BUFFER; uv.Buffer.NumElements = 128; uv.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW; }
    ID3D12Device_CreateUnorderedAccessView(dv, u, NULL, &uv, hc);
    ID3D12GraphicsCommandList_SetDescriptorHeaps(c, 1, &g_efH); ID3D12GraphicsCommandList_SetComputeRootSignature(c, g_efRs); ID3D12GraphicsCommandList_SetPipelineState(c, g_efPs[ps]); ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(c, 0, hg); ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(c, 1, sizeof *cb / 4, cb, 0);
    ID3D12GraphicsCommandList_Dispatch(c, x, y, 1);
}
static void eyes(ID3D12GraphicsCommandList *c, int e) { /* after DLSS, before sharpening */
    int i, n, v = v2_active ? e & 1 : g_side[e]; float qt[4]; ID3D12Resource *o = g_outRes, *dp = g_depRes; if ((g_eyeLight <= 0 && g_eyeFocus <= 0 && g_efK <= 0 && fabsf(g_efEv) < 0.01f) || g_efSt != 1 || !o || !dp || !c || g_lastEv < 2 || v < 0 || v > 1 || !g_view[v].ok) return;
    ID3D12Device *dv = NULL; if (FAILED(ID3D12GraphicsCommandList_GetDevice(c, &IID_ID3D12Device, (void **)&dv)) || !dv) return;
    D3D12_RESOURCE_DESC d = { 0 }, z = { 0 }; ((void *(STDMETHODCALLTYPE *)(ID3D12Resource *, D3D12_RESOURCE_DESC *))o->lpVtbl->GetDesc)(o, &d); ((void *(STDMETHODCALLTYPE *)(ID3D12Resource *, D3D12_RESOURCE_DESC *))dp->lpVtbl->GetDesc)(dp, &z);
    DXGI_FORMAT vf = d.Format == DXGI_FORMAT_R16G16B16A16_TYPELESS ? DXGI_FORMAT_R16G16B16A16_FLOAT : d.Format, zf = dep_fmt(z.Format), hf = DXGI_FORMAT_R16G16B16A16_FLOAT; float *m = g_proj[e], q[4] = { m[10], m[11], m[14], m[15] };
    if (fabsf(fabsf(m[14]) - 1) > 0.001f && fabsf(fabsf(m[11]) - 1) < 0.001f) { q[1] = m[14]; q[2] = m[11]; } /* the other way of writing a matrix */
    int fine = (vf == hf || vf == DXGI_FORMAT_R11G11B10_FLOAT) && (d.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) && d.SampleDesc.Count == 1 && d.MipLevels == 1 && d.DepthOrArraySize == 1 && (zf == DXGI_FORMAT_R32_FLOAT || zf == DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS || zf == DXGI_FORMAT_R24_UNORM_X8_TYPELESS || zf == DXGI_FORMAT_R16_UNORM) && z.SampleDesc.Count == 1 && !(z.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) && fabsf(fabsf(q[2]) - 1) < 0.001f && fabsf(q[1]) > 1e-6f && m[0] > 0.1f && m[5] != 0;
    { static UINT64 lw; static int n_; if (d.Width != lw && n_++ < 10) { lw = d.Width; logf_("Eyes: picture %llux%u format %d, depth %llux%u format %d state %x, projection %g %g %g %g%s", (unsigned long long)d.Width, d.Height, d.Format, (unsigned long long)z.Width, z.Height, z.Format, g_depSt, m[10], m[11], m[14], m[15], fine ? "" : " - NOT possible"); } }
    if (!fine) { ID3D12Device_Release(dv); return; }
    { static LONG once = -1; if (once != g_fn) { once = g_fn; ef_result(); } }
    const D3D12_RESOURCE_STATES ua = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, rd = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, cs = D3D12_RESOURCE_STATE_COPY_SOURCE, cd = D3D12_RESOURCE_STATE_COPY_DEST; D3D12_RESOURCE_STATES s0 = g_outSt == 0xffffffff ? ua : (D3D12_RESOURCE_STATES)g_outSt, zs = g_depSt == 0xffffffff ? rd : (D3D12_RESOURCE_STATES)g_depSt; int zb = !(zs & rd); D3D12_RESOURCE_BARRIER b[4];
    const float *tn = v2_active && v2_tan(e, qt) ? qt : g_view[v].t; float g[3], ppt = d.Width / (tn[1] - tn[0]); fov_dir(v, g); if (g[2] > -0.1f) { g[0] = g[1] = 0; g[2] = -1; }
    EfC cb = { (UINT)d.Width, d.Height, (UINT)(d.Width + 1) / 2, (d.Height + 1) / 2, { q[0], q[1], q[2], q[3] } }; cb.gz[0] = (g[0] / -g[2] - tn[0]) / (tn[1] - tn[0]); cb.gz[1] = (tn[2] - g[1] / -g[2]) / (tn[2] - tn[3]); cb.dg[0] = 0.0174533f / (tn[1] - tn[0]); cb.dg[1] = 0.0174533f / (tn[2] - tn[3]);
    if (zb) { sh_bar(b, dp, zs, rd); ID3D12GraphicsCommandList_ResourceBarrier(c, 1, b); }
    if (e < 2 && v == g_efEye) { /* measure in one eye, both use the result */
        int s = (int)(++g_efId % EFS); cb.id = g_efId; ID3D12Resource *t[4] = { o, dp }; DXGI_FORMAT f[4] = { vf, zf }; memcpy(g_efG[s].g, g_gaze, 12); n = 0; if (s0 != rd) sh_bar(b + n++, o, s0, rd); sh_bar(b + n++, g_efB, D3D12_RESOURCE_STATE_COMMON, ua); ID3D12GraphicsCommandList_ResourceBarrier(c, n, b);
        cb.flo = exp2f(-16.6f + 8.6f * g_efDark + g_efEv); /* black parts must not decide about the exposure at night */ ef_run(dv, c, 0, &cb, t, f, g_efB, 0, 1, 1);
        n = 0; if (s0 != rd) sh_bar(b + n++, o, rd, s0); sh_bar(b + n++, g_efB, ua, cs); ID3D12GraphicsCommandList_ResourceBarrier(c, n, b);
        ID3D12GraphicsCommandList_CopyBufferRegion(c, g_efR, 512 * s, g_efB, 0, 296); sh_bar(b, g_efB, cs, D3D12_RESOURCE_STATE_COMMON); ID3D12GraphicsCommandList_ResourceBarrier(c, 1, b); g_efS[s].id = g_efId; g_efS[s].fn = g_fn; g_efFn = g_fn; }
    float k = 0.0025f * (g_eyeFocus > 0 ? g_eyeFocus : 50) / 100.f * g_efK * ppt * 0.5f, R = k * (g_efF > 1.6f ? g_efF : 3.2f - g_efF); /* pupil of 5 mm at 100 % */ ID3D12Resource *t = NULL;
    if (k > 0.1f && (g_efT.w != cb.hw || g_efT.h != cb.hh || !g_efT.r[0])) { /* another size: the old pictures may still be in use */
        int fr = 0; for (i = 0; i < 8; i++) fr += !g_shOld[i].r; if (fr < 2) k = 0; else {
            for (n = 0; n < 2; n++) if (g_efT.r[n]) { i = 0; while (g_shOld[i].r) i++; g_shOld[i].r = g_efT.r[n]; g_shOld[i].fn = g_fn; g_efT.r[n] = NULL; }
            D3D12_HEAP_PROPERTIES hp = { .Type = D3D12_HEAP_TYPE_DEFAULT, .CreationNodeMask = 1, .VisibleNodeMask = 1 }; D3D12_RESOURCE_DESC w = d; w.Width = cb.hw; w.Height = cb.hh; w.Format = hf; w.Alignment = 0; w.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN; w.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            for (n = 0; n < 2; n++) if (FAILED(ID3D12Device_CreateCommittedResource(dv, &hp, D3D12_HEAP_FLAG_NONE, &w, ua, NULL, &IID_ID3D12Resource, (void **)&g_efT.r[n]))) k = 0;
            g_efT.w = cb.hw; g_efT.h = cb.hh; } }
    for (i = 0; i < 8; i++) if (g_shOld[i].r && g_fn - g_shOld[i].fn > 30) { ID3D12Resource_Release(g_shOld[i].r); g_shOld[i].r = NULL; }
    if (g_efHave && k > 0.1f && (t = sh_temp(dv, &d))) {
        cb.foc = g_efF; cb.k = k; cb.R = R < 1 ? 1 : R > 14 ? 14 : R; cb.lim = 60; ID3D12Resource *H = g_efT.r[0], *G = g_efT.r[1];
        sh_bar(b, o, s0, cs); ID3D12GraphicsCommandList_ResourceBarrier(c, 1, b); ID3D12GraphicsCommandList_CopyResource(c, t, o); sh_bar(b, o, cs, ua); sh_bar(b + 1, t, cd, rd); ID3D12GraphicsCommandList_ResourceBarrier(c, 2, b);
        if (k > 0) { { ID3D12Resource *x[4] = { t, dp, NULL, NULL }; DXGI_FORMAT f[4] = { vf, zf, 0, 0 }; ef_run(dv, c, 1, &cb, x, f, H, hf, (cb.hw + 7) / 8, (cb.hh + 7) / 8); } sh_bar(b, H, ua, rd); ID3D12GraphicsCommandList_ResourceBarrier(c, 1, b);
        { ID3D12Resource *x[4] = { H, NULL, NULL, NULL }; DXGI_FORMAT f[4] = { hf, 0, 0, 0 }; ef_run(dv, c, 2, &cb, x, f, G, hf, (cb.hw + 7) / 8, (cb.hh + 7) / 8); } sh_bar(b, G, ua, rd); ID3D12GraphicsCommandList_ResourceBarrier(c, 1, b); }
        { ID3D12Resource *x[4] = { t, dp, k > 0 ? G : NULL }; DXGI_FORMAT f[4] = { vf, zf, hf }; ef_run(dv, c, 3, &cb, x, f, o, vf, (cb.w + 7) / 8, (cb.h + 7) / 8); }
        sh_bar(b, t, rd, cd); n = 1; if (k > 0) { sh_bar(b + 1, H, rd, ua); sh_bar(b + 2, G, rd, ua); n = 3; } if (s0 != ua) sh_bar(b + n++, o, ua, s0); else { memset(b + n, 0, sizeof *b); b[n].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; b[n++].UAV.pResource = o; } ID3D12GraphicsCommandList_ResourceBarrier(c, n, b);
    }
    if (zb) { sh_bar(b, dp, rd, zs); ID3D12GraphicsCommandList_ResourceBarrier(c, 1, b); }
    ID3D12Device_Release(dv);
}
/* The game hands its exposure settings to the graphics card in every frame (rbx = the constants, +0x28 the exposure bias). Add our value there. */
static int patch_exposure(void) {
    static const uint8_t p[] = { 0x0F,0x57,0xC9, 0x33,0xF6, 0xF3,0x0F,0x11,0x43,0x0C, 0xF3,0x0F,0x10,0x85,0x50,1,0,0, 0x0F,0x2F,0xC1, 0x76,0x04, 0x48,0x89,0x73,0x10 }; uint8_t *h = code_find(p, sizeof p), *t; DWORD old; void *f;
    if (!h || !(g_evOut = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE))) return 0;
    uint8_t c[128]; int n = 18; memcpy(c, p, 18); c[n++] = 0x48; c[n++] = 0xB8; memcpy(c + n, &g_evOut, 8); n += 8; /* mov rax, g_evOut */
    static const uint8_t a[] = { 0xF3,0x0F,0x10,0x53,0x28, 0xF3,0x0F,0x58,0x10, 0xF3,0x0F,0x11,0x53,0x28, 0xF3,0x0F,0x10,0x53,0x08, 0xF3,0x0F,0x11,0x50,0x04, 0xF3,0x0F,0x10,0x53,0x0C, 0xF3,0x0F,0x11,0x50,0x08, 0xF3,0x41,0x0F,0x10,0x96,0x48,0x28,0,0, 0xF3,0x0F,0x11,0x50,0x0C, 0xFF,0x25,0,0,0,0 }; memcpy(c + n, a, sizeof a); n += sizeof a; f = h + 18; memcpy(c + n, &f, 8); n += 8; /* [rbx+28] += [rax]; [rax+4], [rax+8] = darkest and brightest value the game adapts to, [rax+12] = [r14+2848] the present one; back */
    t = VirtualAlloc(NULL, 128, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); if (!t) return 0; memcpy(t, c, n); return VirtualProtect(t, 128, PAGE_EXECUTE_READ, &old) && jump_to(h, t);
}
static ID3D12Resource *fov_image(CL *c, int e, int w, int h) {
    ID3D12Device *dv = device(c); if (!dv) return NULL;
    if (g_cap.tier < 0) {
        D3D12_FEATURE_DATA_D3D12_OPTIONS6 o = { 0 }; g_cap.tier = 0;
        if (SUCCEEDED(ID3D12Device_CheckFeatureSupport(dv, D3D12_FEATURE_D3D12_OPTIONS6, &o, sizeof o))) { g_cap.tier = o.VariableShadingRateTier; g_cap.tile = o.ShadingRateImageTileSize; g_cap.extra = o.AdditionalShadingRatesSupported; }
        logf_("Foveated: shading rate tier %d, tile %d, 4x4 %s", g_cap.tier, g_cap.tile, g_cap.extra ? "yes" : "no");
    }
    if (g_cap.tier < 2 || g_cap.tile < 1) return NULL;
    if (g_img[e].w != w || g_img[e].h != h) { /* old textures may still be in use by the GPU, so they are kept; this only happens on a change of resolution */
        int tw = (w + g_cap.tile - 1) / g_cap.tile, th = (h + g_cap.tile - 1) / g_cap.tile; void *m = NULL;
        D3D12_HEAP_PROPERTIES hp = { .Type = D3D12_HEAP_TYPE_DEFAULT, .CreationNodeMask = 1, .VisibleNodeMask = 1 };
        D3D12_RESOURCE_DESC d = { .Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D, .Width = tw, .Height = th, .DepthOrArraySize = 1, .MipLevels = 1, .Format = DXGI_FORMAT_R8_UINT, .SampleDesc = { 1, 0 } };
        free(g_img[e].ram); memset(&g_img[e], 0, sizeof g_img[e]); g_img[e].w = w; g_img[e].h = h; g_img[e].tw = tw; g_img[e].th = th; g_img[e].pitch = (tw + 255) & ~255; g_img[e].fn = -1;
        HRESULT r = ID3D12Device_CreateCommittedResource(dv, &hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_SHADING_RATE_SOURCE, NULL, &IID_ID3D12Resource, (void **)&g_img[e].tex);
        g_img[e].up = buffer(dv, (UINT64)g_img[e].pitch * th * RING, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
        g_img[e].ok = SUCCEEDED(r) && g_img[e].up && SUCCEEDED(ID3D12Resource_Map(g_img[e].up, 0, NULL, &m)); g_img[e].map = m; g_img[e].ram = calloc(g_img[e].pitch, th); if (!g_img[e].ram) g_img[e].ok = 0;
        int v = e < 2 ? g_side[e] : 0; logf_("Foveated: %s eye, %dx%d, image %dx%d %s, view left %.1f right %.1f up %.1f down %.1f deg", e == 2 ? "any" : v ? "right" : "left", w, h, tw, th, g_img[e].ok ? "ok" : "FAILED",
              57.29578 * atan(g_view[v].t[0]), 57.29578 * atan(g_view[v].t[1]), 57.29578 * atan(g_view[v].t[2]), 57.29578 * atan(g_view[v].t[3]));
    }
    if (!g_img[e].ok) return NULL;
    if (g_img[e].fn == g_fn) return g_img[e].tex;
    g_img[e].fn = g_fn;
    float k[16] = { 0 }; int g = g_gazeOk && g_fovEye ? 0 : 2, i, j, same = 1, n = e == 2 ? 2 : 1;
    for (j = 0; j < n; j++) { int q = e == 2 ? j : g_side[e]; fov_dir(q, k + 8 * j); k[8 * j + 3] = g_fovA[g]; memcpy(k + 8 * j + 4, g_view[q].t, 16); if (e < 2) { memcpy(g_ring[q].d, k, 12); g_ring[q].fixed = g != 0; } }
    LONG cfg = g_cfg; if (cfg != g_img[e].cfg) same = 0;
    for (i = 0; i < 16; i++) if (fabsf(k[i] - g_img[e].c[i]) > 0.004f) same = 0;
    if (same) return g_img[e].tex;
    int sl = g_img[e].ring % RING; ID3D12GraphicsCommandList *ul;
    if (!g_queue || (!g_upF && FAILED(ID3D12Device_CreateFence(dv, 0, 0, &IID_ID3D12Fence, (void **)&g_upF)))) return NULL;
    if (g_up[e].v[sl] && ID3D12Fence_GetCompletedValue(g_upF) < g_up[e].v[sl]) return g_img[e].tex; /* GPU is far behind: keep the old picture */
    if (!g_up[e].a[sl]) { if (FAILED(ID3D12Device_CreateCommandAllocator(dv, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&g_up[e].a[sl]))) return NULL; }
    else ID3D12CommandAllocator_Reset(g_up[e].a[sl]);
    if (!g_up[e].l) { if (FAILED(ID3D12Device_CreateCommandList(dv, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_up[e].a[sl], NULL, &IID_ID3D12GraphicsCommandList, (void **)&g_up[e].l))) return NULL; }
    else if (FAILED(ID3D12GraphicsCommandList_Reset(g_up[e].l, g_up[e].a[sl], NULL))) return g_img[e].tex;
    ul = g_up[e].l; g_img[e].ring++; g_img[e].cfg = cfg; memcpy(g_img[e].c, k, sizeof k);
    UINT64 off = (UINT64)g_img[e].pitch * g_img[e].th * sl;
    for (j = 0; j < n; j++) zones_fill(g_img[e].ram, g_img[e].pitch, g_img[e].tw, g_img[e].th, w, h, g_cap.tile, k + 8 * j + 4, k + 8 * j, g_fovA[g], g_fovA[g + 1], g_cap.extra && g_fovFar >= 4 ? 10 : 5, j);
    memcpy(g_img[e].map + off, g_img[e].ram, (size_t)g_img[e].pitch * g_img[e].th); /* reading back from upload memory, as the picture for both eyes needs it, takes 10 ms and more */
    D3D12_RESOURCE_BARRIER b = { .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, .Transition = { g_img[e].tex, 0, D3D12_RESOURCE_STATE_SHADING_RATE_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST } };
    D3D12_TEXTURE_COPY_LOCATION dst = { .pResource = g_img[e].tex, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX }, src = { .pResource = g_img[e].up, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT };
    src.PlacedFootprint.Offset = off; src.PlacedFootprint.Footprint = (D3D12_SUBRESOURCE_FOOTPRINT){ DXGI_FORMAT_R8_UINT, g_img[e].tw, g_img[e].th, 1, g_img[e].pitch };
    ID3D12GraphicsCommandList_ResourceBarrier(ul, 1, &b);
    ID3D12GraphicsCommandList_CopyTextureRegion(ul, &dst, 0, 0, 0, &src, NULL);
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST; b.Transition.StateAfter = D3D12_RESOURCE_STATE_SHADING_RATE_SOURCE;
    ID3D12GraphicsCommandList_ResourceBarrier(ul, 1, &b);
    if (SUCCEEDED(ID3D12GraphicsCommandList_Close(ul))) { ID3D12CommandList *x = (ID3D12CommandList *)ul; ID3D12CommandQueue_ExecuteCommandLists(g_queue, 1, &x); g_up[e].v[sl] = ++g_upV; ID3D12CommandQueue_Signal(g_queue, g_upF, g_upV); }
    return g_img[e].tex;
}
/* Most passes of both eyes are recorded in parallel, before DLSS runs for the left eye. Only the last pass of each eye is certain: it is
 * recorded by the thread that then calls DLSS for this eye. Remember which depth targets belong to which eye; the game uses several in turn. */
static struct { ID3D12Resource *z; int eye, n; LONG fn; } g_dep[16]; static __thread ID3D12Resource *t_z;
static void eye_learn(ID3D12Resource *z, int e) {
    int i, o = 0; if (!z) return;
    for (i = 0; i < 16; i++) { if (g_dep[i].z == z) break; if (g_dep[i].fn < g_dep[o].fn) o = i; }
    if (i == 16) { i = o; g_dep[i].z = z; g_dep[i].eye = e; g_dep[i].n = 0; }
    else if (g_dep[i].fn == g_fn && g_dep[i].eye == e) return;
    if (g_dep[i].eye == e) g_dep[i].n++; else { if (g_dep[i].n >= 2) g_nWrong++; g_dep[i].eye = e; g_dep[i].n = 1; }
    g_dep[i].fn = g_fn;
}
static int eye_of(ID3D12Resource *z) { /* 0, 1 or 2 = not known (yet) */
    int i; for (i = 0; z && i < 16; i++) if (g_dep[i].z == z) return g_dep[i].n >= 2 && g_fn - g_dep[i].fn < 90 ? g_dep[i].eye : 2;
    return 2;
}
static int tdesc(const uint8_t *t, char *o, int n) {
    ID3D12Resource *r = native(t); uint64_t d[8] = { 0 }; if (!r) return snprintf(o, n, " (none)");
    ((void *(*)(void *, void *))((void **)*(void **)r)[10])(r, d);
    return snprintf(o, n, " %llux%u f%u @%04x", (unsigned long long)d[2], (uint32_t)d[3], ((uint32_t *)d)[8], (unsigned)((uintptr_t)r >> 8) & 0xffff);
}
/* Called by the engine right before it begins a render pass, instead of its own binding of the shading rate image.
 * Pass description: +0 number of colour targets, +8 colour targets (stride 30h), +C8h depth target, +100h shading rate image. box: x, y, w, h. */
static void fov_begin(void *rc, uint8_t *d, const uint64_t *box) {
    CL *c = g_getcl(rc); if (!c) return;
    whole_start(c); if (v2_active) { v2_pass(rc, d, box); ID3D12GraphicsCommandList5_RSSetShadingRateImage(c, native(*(uint8_t **)(d + 0x100))); return; }
    ID3D12Resource *img = native(*(uint8_t **)(d + 0x100)); volatile LONG *a = act(rc, 1); int on = 0;
    uint32_t nrt = *(uint32_t *)d, w = (uint32_t)box[2], h = (uint32_t)box[3]; LONG ev = g_eye;
    int stereo = vr_active() && g_lastEv >= 2, scene = stereo && nrt > 0 && nrt <= 4 && *(void **)(d + 0xC8) && !(uint32_t)box[0] && !(uint32_t)box[1] && (LONG)w == g_inW && (LONG)h == g_inH && ev < 2;
    if (stereo && g_fovDiag > 0) { /* list the render passes of a whole frame, twice */
        static LONG from = 0, cnt; LONG f = g_fn;
        if (!from) from = f + 200;
        if (f == from || f == from + 1500) {
            char b[600]; int o = 0; uint32_t i; LONG k = InterlockedIncrement(&cnt);
            if (k < 500) {
                for (i = 0; i < nrt && i < 4 && o < 400; i++) o += tdesc(*(uint8_t **)(d + 8 + 0x30 * i), b + o, sizeof b - o);
                b[o] = 0; char z[80] = " -"; if (*(void **)(d + 0xC8)) tdesc(*(uint8_t **)(d + 0xC8), z, sizeof z);
                logf_("pass %ld eye %ld thread %lu list %04x %ux%u+%u+%u colour%s depth%s%s%s", f - from, ev, GetCurrentThreadId(), (unsigned)((uintptr_t)rc >> 4) & 0xffff, w, h, (uint32_t)box[0], (uint32_t)box[1], b, z, img ? " VRS" : "", scene ? " *" : "");
            }
        }
    }
    if (scene) {
        EnterCriticalSection(&g_fcs);
        ID3D12Resource *z = native(*(uint8_t **)(d + 0xC8)); if (ev == 1) eye_learn(z, 1); t_z = z;
        int e = ev == 1 ? 1 : eye_of(z); if (e < 2 && g_side[e] < 0) e = 2; g_nPass[e]++;
        if (ev == 0 && (g_fovOn || g_pn)) ts_mark(c, 4);
        if (g_phase && g_fovOn && g_view[0].ok) { ID3D12Resource *m = fov_image(c, e, (int)w, (int)h); if (m) { img = m; on = 1; } }
        LeaveCriticalSection(&g_fcs);
    }
    ID3D12GraphicsCommandList5_RSSetShadingRateImage(c, (ID3D12Resource *)img);
    if (a) { LONG was = InterlockedExchange(a, on); if (on) set_rate(rc); else if (was) {
        static const uint8_t map[7] = { 0, 1, 4, 5, 6, 9, 10 }; int r = *(int *)((uint8_t *)rc + 0x2420); ID3D12GraphicsCommandList5_RSSetShadingRate(c, (D3D12_SHADING_RATE)(r >= 0 && r < 7 ? map[r] : 0), NULL); } }
}
/* End of a frame: remember the projection of both eyes. XrFrameEndInfo: 1Ch count, 20h layers. Projection layer (type 35): 20h count, 28h views;
 * each view (60h): 10h orientation, 2Ch angles left, right, up, down */
static void fov_frame(const void *info, LONG ev) {
    const uint8_t *i = info; uint32_t n, k; int e; if (!i) return;
    const uint8_t *const *l = *(const uint8_t *const *const *)(i + 0x20); n = *(const uint32_t *)(i + 0x1C);
    for (k = 0; l && k < n && k < 16; k++) {
        if (!l[k] || *(const int *)l[k] != 35 || *(const uint32_t *)(l[k] + 0x20) != 2) continue;
        const uint8_t *v = *(const uint8_t *const *)(l[k] + 0x28);
        for (e = 0; v && e < 2; e++, v += 0x60) { const float *a = (const float *)(v + 0x2C); int j; for (j = 0; j < 4; j++) g_view[e].t[j] = tanf(a[j]); memcpy(g_view[e].q, v + 0x10, 16); memcpy(g_view[e].p, v + 0x20, 12); g_view[e].ok = a[1] > a[0] && a[2] > a[3]; }
        break;
    }
    g_lastEv = ev;
    if (!g_fovTest) g_phase = 1;
    else { LONG64 t = now(); if (!g_phaseT) g_phaseT = t; if (t - g_phaseT > (LONG64)g_fovTest * g_freq) { g_phaseT = t; g_phase ^= 1; } }
}
static int patch_fov(void) {
    static const uint8_t a[] = { 0x45,0x8B,0xF0,0x48,0x8B,0xF2,0x48,0x8B,0x01,0xFF,0x50,0x30,0x80,0xB8,0xE1,0,0,0,0,0x74,0x6A,0x48,0x83,0xBE,0,1,0,0,0,0x48,0x8B,0xCF,0x74,0x49,0xE8 };
    static const uint8_t r1[] = { 0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xEC,0x20,0x8B,0xF2,0x48,0x8B,0xF9,0x3B,0x91,0x20,0x24,0,0 };
    static const uint8_t r3[] = { 0x48,0x89,0x6C,0x24,0x18,0x56,0x57,0x41,0x56,0x48,0x83,0xEC,0x20,0x41,0x8B,0xE9,0x45,0x8B,0xF0,0x8B,0xF2,0x48,0x8B,0xF9,0x3B,0x91,0x20,0x24,0,0 };
    uint8_t *b = (uint8_t *)GetModuleHandleW(NULL), *hit = NULL; int n = 0, i; int32_t rel; DWORD old;
    IMAGE_NT_HEADERS64 *nt = (void *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew); IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt), *t = NULL;
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (!(s[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) || s[i].Misc.VirtualSize < 256) continue;
        uint8_t *p = b + s[i].VirtualAddress, *e = p + s[i].Misc.VirtualSize - 200;
        for (; p < e && (p = memchr(p, a[0], e - p)); p++) if (!memcmp(p, a, sizeof a)) { hit = p; t = &s[i]; n++; }
    }
    if (n != 1) return -n - 1;
    memcpy(&rel, hit + sizeof a, 4); uint8_t *lo = b + t->VirtualAddress, *hi = lo + t->Misc.VirtualSize, *gc = hit + sizeof a + 4 + rel, *fn = hit - 0x1F;
    if (gc < lo || gc + 32 > hi || (gc[0] != 0x40 && gc[0] != 0x53)) return 0;
    /* the virtual function table that holds this function, for the two functions that set a rate */
    void **vt = NULL; n = 0;
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (memcmp(s[i].Name, ".rdata", 6)) continue;
        void **p = (void **)(b + s[i].VirtualAddress), **e = p + s[i].Misc.VirtualSize / 8 - 32;
        for (; p < e; p++) if (*p == (void *)fn) { vt = p; n++; }
    }
    if (n != 1 || (uint8_t *)vt[20] < lo || (uint8_t *)vt[20] + 64 > hi || (uint8_t *)vt[21] < lo || (uint8_t *)vt[21] + 64 > hi || memcmp(vt[20], r3, sizeof r3) || memcmp(vt[21], r1, sizeof r1)) return 0;
    uint8_t c[28] = { 0x48,0x8B,0xCF, 0x48,0x8B,0xD6, 0x4C,0x8D,0x84,0x24,0x90,0,0,0, 0x48,0xB8, 0,0,0,0,0,0,0,0, 0xFF,0xD0, 0xEB,0x4E }; void *q = (void *)fov_begin; memcpy(c + 16, &q, 8);
    g_getcl = (CL * (*)(void *))gc; o_rate3 = (void (*)(void *, int, int, int))vt[20]; o_rate1 = (void (*)(void *, int))vt[21];
    if (!VirtualProtect(vt + 20, 16, PAGE_READWRITE, &old)) return 0;
    vt[20] = (void *)h_rate3; vt[21] = (void *)h_rate1; VirtualProtect(vt + 20, 16, old, &old);
    if (!VirtualProtect(hit + 0x15, sizeof c, PAGE_EXECUTE_READWRITE, &old)) return 0;
    memcpy(hit + 0x15, c, sizeof c); VirtualProtect(hit + 0x15, sizeof c, old, &old); FlushInstructionCache(GetCurrentProcess(), hit, 64);
    return 1;
}

/* ---------- eye tracker (OpenXR extension XR_EXT_eye_gaze_interaction) ---------- */
static XrHandle g_inst, g_sess, g_gSet, g_gAct, g_gSpace, g_gView; static int g_gExt, g_gReady;
#define XF(T, n, ...) typedef XrResult (*P_##n) T; static P_##n p_##n; if (!p_##n) p_##n = (P_##n)orig(#n)
typedef struct { int32_t type; void *next; } XrHead;
static void gaze_setup(XrHandle sess, uint64_t sys) {
    XF((XrHandle, uint64_t, void *), xrGetSystemProperties); XF((XrHandle, const char *, uint64_t *), xrStringToPath);
    XF((XrHandle, const void *, XrHandle *), xrCreateActionSet); XF((XrHandle, const void *, XrHandle *), xrCreateAction);
    XF((XrHandle, const void *), xrSuggestInteractionProfileBindings); XF((XrHandle, const void *, XrHandle *), xrCreateActionSpace);
    XF((XrHandle, const void *), xrAttachSessionActionSets); XF((XrHandle, const void *, XrHandle *), xrCreateReferenceSpace);
    g_gReady = 0; if (!g_gExt || !p_xrGetSystemProperties || !p_xrStringToPath || !p_xrCreateActionSet || !p_xrCreateAction || !p_xrSuggestInteractionProfileBindings || !p_xrCreateActionSpace || !p_xrAttachSessionActionSets || !p_xrCreateReferenceSpace) return;
    struct { XrHead h; uint32_t ok; } eg = { { 1000030000, NULL }, 0 }; uint64_t sp[80] = { 0 }; ((XrHead *)sp)->type = 5; ((XrHead *)sp)->next = &eg;
    XrResult r = p_xrGetSystemProperties(g_inst, sys, sp);
    if (r < 0 || !eg.ok) { logf_("eye tracking: not offered by the headset (%d, %u)", r, eg.ok); return; }
    if (!g_gSet) {
        struct { XrHead h; char name[64], loc[128]; uint32_t prio; } as = { { 28, NULL }, "pmr_vr_fix_gaze", "PMR VR Fix eye tracking", 0 };
        struct { XrHead h; char name[64]; int32_t type; uint32_t n; const uint64_t *p; char loc[128]; } ac = { { 29, NULL }, "gaze", 4, 0, NULL, "Gaze" };
        struct { XrHandle a; uint64_t p; } bd; struct { XrHead h; uint64_t prof; uint32_t n; const void *b; } sb = { { 51, NULL }, 0, 1, &bd };
        if ((r = p_xrCreateActionSet(g_inst, &as, &g_gSet)) < 0 || (r = p_xrCreateAction(g_gSet, &ac, &g_gAct)) < 0) { logf_("eye tracking: action failed (%d)", r); g_gSet = 0; return; }
        bd.a = g_gAct; if ((r = p_xrStringToPath(g_inst, "/user/eyes_ext/input/gaze_ext/pose", &bd.p)) < 0 || (r = p_xrStringToPath(g_inst, "/interaction_profiles/ext/eye_gaze_interaction", &sb.prof)) < 0
            || (r = p_xrSuggestInteractionProfileBindings(g_inst, &sb)) < 0) { logf_("eye tracking: binding failed (%d)", r); return; }
    }
    struct { XrHead h; XrHandle a; uint64_t sub; float pose[7]; } cs = { { 38, NULL }, g_gAct, 0, { 0, 0, 0, 1, 0, 0, 0 } }; struct { XrHead h; int32_t type; float pose[7]; } rs = { { 37, NULL }, 1, { 0, 0, 0, 1, 0, 0, 0 } };
    struct { XrHead h; uint32_t n; const XrHandle *s; } at = { { 60, NULL }, 1, &g_gSet };
    if ((r = p_xrCreateActionSpace(sess, &cs, &g_gSpace)) < 0 || (r = p_xrCreateReferenceSpace(sess, &rs, &g_gView)) < 0 || (r = p_xrAttachSessionActionSets(sess, &at)) < 0) { logf_("eye tracking: setup failed (%d)", r); return; }
    g_sess = sess; g_gReady = g_gGot = 1; logf_("eye tracking: ready");
}
static void gaze_update(int64_t time) { /* right after xrWaitFrame, before the game draws the frame */
    if (!g_fovEye) { g_gazeOk = 0; g_gaze[0] = g_gaze[1] = 0; g_gaze[2] = -1; return; } /* switched off */
    XF((XrHandle, const void *), xrSyncActions); XF((XrHandle, XrHandle, int64_t, void *), xrLocateSpace);
    if (!g_gReady || !p_xrSyncActions || !p_xrLocateSpace) return;
    struct { XrHandle s; uint64_t p; } aa = { g_gSet, 0 }; struct { XrHead h; uint32_t n; const void *a; } si = { { 61, NULL }, 1, &aa };
    struct { XrHead h; uint64_t flags; float q[4], p[3]; } l = { { 42, NULL }, 0, { 0, 0, 0, 1 }, { 0 } }; struct { XrHead h; int64_t t; } gt = { { 1000030001, NULL }, 0 }; l.h.next = &gt;
    XrResult r = p_xrSyncActions(g_sess, &si), z = r == 0 ? p_xrLocateSpace(g_gSpace, g_gView, time, &l) : -1; LONG64 t = now();
    static int last = 99; int st = r != 0 ? 1 : z < 0 ? 2 : !(l.flags & 1) ? 3 : 0; static LONG n;
    if (st != last && n < 40) { n++; last = st; logf_("eye tracking: %s (%d %d flags %llu)", st == 0 ? "receiving gaze" : st == 1 ? "no input focus" : st == 2 ? "error" : "no valid gaze", r, z, (unsigned long long)l.flags); }
    if (st == 0) {
        const float *q = l.q; float d[3] = { -2 * (q[0] * q[2] + q[3] * q[1]), -2 * (q[1] * q[2] - q[3] * q[0]), -1 + 2 * (q[0] * q[0] + q[1] * q[1]) };
        if (gt.t) g_gazeLag += ((float)((time - gt.t) * 1e-6) - g_gazeLag) * 0.05f;
        if (d[2] < -0.3f) { g_gzN++; if (d[0] > 0.05f) g_efEye = 1; else if (d[0] < -0.05f) g_efEye = 0; memcpy(g_gaze, d, sizeof g_gaze); g_gazeT = t; g_gazeOk = 1; return; }
    }
    g_gzN++; g_gzBad++;
    if (g_gazeOk && t - g_gazeT > g_freq / 2) { g_gzLost++; g_gazeOk = 0; g_gaze[0] = g_gaze[1] = 0; g_gaze[2] = -1; } /* a blink keeps the last position */
}
/* ---------- coloured rings around the zones (only a test aid) ----------
 * One quad layer per eye in front of it, facing the direction in use: inner ring = limit of full detail, outer ring = limit of half detail.
 * Green/red with eye tracking, both blue while there is no valid gaze and the fixed zone in the middle is used. The picture is drawn once. */
static int g_rings; static XrHandle g_rsc, g_rscSess; /* 0 not created, 1 ready, -1 failed */
#define RS 1024
typedef struct { XrHead h; uint64_t flags; XrHandle space; int32_t eye; int32_t pad; XrHandle sc; int32_t off[2], ext[2]; uint32_t arr, pad2; float q[4], p[3], size[2]; } XrQuad;
static float ring_a(float r, float at, float w) { float d = fabsf(r - at) - w; return d < 0 ? 1 : d < 1 ? 1 - d : 0; }
static void ring_draw(uint8_t *m, int pitch) { /* green with centre, red, blue with centre, blue */
    static const uint8_t c[4][3] = { { 0, 255, 60 }, { 255, 40, 30 }, { 60, 140, 255 }, { 60, 140, 255 } }; int x, y, v;
    for (v = 0; v < 4; v++) for (y = 0; y < RS; y++) for (x = 0; x < RS; x++) {
        float r = hypotf(x + 0.5f - RS / 2, y + 0.5f - RS / 2), a = ring_a(r, RS / 2 / 1.05f, v & 1 ? 1.6f : 2.6f); uint8_t *p = m + (size_t)y * pitch + 4 * (x + v * RS); if (!(v & 1) && r < 6) a = 1;
        p[0] = (uint8_t)(c[v][0] * a); p[1] = (uint8_t)(c[v][1] * a); p[2] = (uint8_t)(c[v][2] * a); p[3] = (uint8_t)(255 * a);
    }
}
static int ring_create(XrHandle sess) {
    XF((XrHandle, const void *, XrHandle *), xrCreateSwapchain); XF((XrHandle, uint32_t, uint32_t *, void *), xrEnumerateSwapchainImages); XF((XrHandle, const void *, uint32_t *), xrAcquireSwapchainImage);
    XF((XrHandle, const void *), xrWaitSwapchainImage); XF((XrHandle, const void *), xrReleaseSwapchainImage);
    if (!p_xrCreateSwapchain || !p_xrEnumerateSwapchainImages || !p_xrAcquireSwapchainImage || !p_xrWaitSwapchainImage || !p_xrReleaseSwapchainImage || !g_queue) return -1;
    struct { XrHead h; uint64_t create, usage; int64_t fmt; uint32_t smp, w, hh, faces, arr, mips; } ci = { { 9, NULL }, 0, 1 | 0x10, 29, 1, 4 * RS, RS, 1, 1, 1 };
    XrResult r = p_xrCreateSwapchain(sess, &ci, &g_rsc); if (r < 0) { logf_("rings: swapchain failed (%d)", r); return -1; }
    struct { XrHead h; ID3D12Resource *t; } im[16] = { 0 }; uint32_t n = 0, i, ix = 0; for (i = 0; i < 16; i++) im[i].h.type = 1000028001;
    struct { XrHead h; int64_t to; } wi = { { 56, NULL }, 1000000000 };
    if ((r = p_xrEnumerateSwapchainImages(g_rsc, 16, &n, im)) < 0 || (r = p_xrAcquireSwapchainImage(g_rsc, NULL, &ix)) < 0 || ix >= n || (r = p_xrWaitSwapchainImage(g_rsc, &wi)) != 0) { logf_("rings: image failed (%d)", r); return -1; }
    ID3D12Device *dv = NULL; ID3D12CommandAllocator *al = NULL; ID3D12GraphicsCommandList *l = NULL; ID3D12Fence *f = NULL; void *m = NULL; int pitch = 4 * RS * 4, ok = 0; ID3D12Resource *up = NULL;
    ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&dv);
    if (dv && (up = buffer(dv, (UINT64)pitch * RS, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ)) && SUCCEEDED(ID3D12Resource_Map(up, 0, NULL, &m))
        && SUCCEEDED(ID3D12Device_CreateCommandAllocator(dv, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&al)) && SUCCEEDED(ID3D12Device_CreateCommandList(dv, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, al, NULL, &IID_ID3D12GraphicsCommandList, (void **)&l))
        && SUCCEEDED(ID3D12Device_CreateFence(dv, 0, 0, &IID_ID3D12Fence, (void **)&f))) {
        ring_draw(m, pitch); ID3D12Resource_Unmap(up, 0, NULL);
        D3D12_RESOURCE_BARRIER b = { .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, .Transition = { im[ix].t, 0, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_DEST } };
        D3D12_TEXTURE_COPY_LOCATION dst = { .pResource = im[ix].t, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX }, src = { .pResource = up, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT };
        src.PlacedFootprint.Footprint = (D3D12_SUBRESOURCE_FOOTPRINT){ DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, 4 * RS, RS, 1, pitch };
        ID3D12GraphicsCommandList_ResourceBarrier(l, 1, &b); ID3D12GraphicsCommandList_CopyTextureRegion(l, &dst, 0, 0, 0, &src, NULL);
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST; b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET; ID3D12GraphicsCommandList_ResourceBarrier(l, 1, &b);
        if (SUCCEEDED(ID3D12GraphicsCommandList_Close(l))) {
            ID3D12CommandList *e = (ID3D12CommandList *)l; HANDLE ev = CreateEventW(NULL, FALSE, FALSE, NULL); ID3D12CommandQueue_ExecuteCommandLists(g_queue, 1, &e);
            ID3D12CommandQueue_Signal(g_queue, f, 1); ID3D12Fence_SetEventOnCompletion(f, 1, ev); ok = WaitForSingleObject(ev, 2000) == 0; CloseHandle(ev);
        }
    }
    r = p_xrReleaseSwapchainImage(g_rsc, NULL);
    if (ok) { ID3D12GraphicsCommandList_Release(l); ID3D12CommandAllocator_Release(al); ID3D12Fence_Release(f); ID3D12Resource_Release(up); }
    if (dv) ID3D12Device_Release(dv);
    logf_("rings: %s", ok && r >= 0 ? "ready" : "drawing failed"); return ok && r >= 0 ? 1 : -1;
}
/* ---------- DLSS mode ----------
 * The game locks DLSS in VR, but only in its menu. Call its own functions for it, from the main loop, where the game's scripts call them too.
 * Graphics settings object: +A0h anti-aliasing (0 off, 1 TAA, 2 DLAA, 3 FSR 3, 4 XeSS), +A4h DLSS (0 off, 1 ultra quality, 2 quality, 3 balanced, 4 performance) */
enum { DL_GAME, DL_OFF, DL_PERF, DL_BAL, DL_QUAL, DL_DLAA, DL_UQ, DL_N }; /* numbers as in the ini file */
static const uint8_t g_dlOrd[DL_N] = { DL_GAME, DL_OFF, DL_PERF, DL_BAL, DL_QUAL, DL_UQ, DL_DLAA }; /* order in the panel */
static volatile LONG g_uq, g_uqBad; static int g_uqScale = 77; /* ultra quality: the quality mode with a larger picture, see h_optimal */
static int g_dlss_mode, g_dlOk, g_dlRefused; static volatile LONG64 g_dlWait; /* let the user finish choosing, every change rebuilds the picture */ static uint8_t *(*g_mgr)(void); static uint8_t (*g_dlSup)(void *, int), (*g_aaSup)(void *, int); static void (*g_dlSet)(void *, int), (*g_aaSet)(void *, int); static uint32_t g_offSet, g_offRen; static uint8_t *volatile g_gfx;
static uint8_t *find_setter(uint32_t field) { /* the script function that sets this field */
    static const uint8_t a[] = { 0x48,0x89,0x5C,0x24,0x10,0x48,0x89,0x6C,0x24,0x18,0x56,0x57,0x41,0x56,0x48,0x83,0xEC,0x20,0x48,0x8B,0xD9,0xE8 }, z[] = { 0x8B,0x33,0x45,0x33,0xF6,0x8B,0xA8 };
    uint8_t *b = (uint8_t *)GetModuleHandleW(NULL), *hit = NULL; int n = 0, i; IMAGE_NT_HEADERS64 *nt = (void *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew); IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, s++) {
        if (!(s->Characteristics & IMAGE_SCN_MEM_EXECUTE) || s->Misc.VirtualSize < 512) continue;
        uint8_t *p = b + s->VirtualAddress, *e = p + s->Misc.VirtualSize - 256;
        for (; p < e && (p = memchr(p, a[0], e - p)); p++) if (!memcmp(p, a, sizeof a) && !memcmp(p + 0x1A, z, sizeof z) && !memcmp(p + 0x21, &field, 4)) { hit = p; n++; }
    }
    if (n != 1 || hit[0x7C] != 0xE8 || hit[0xC2] != 0xE8 || hit[0x75] != 0x48 || hit[0x76] != 0x8B || hit[0x77] != 0x88 || hit[0xBB] != 0x48 || hit[0xBC] != 0x8D || hit[0xBD] != 0x88) return NULL;
    return hit;
}
static void *rel_(uint8_t *c) { int32_t d; memcpy(&d, c + 1, 4); return c + 5 + d; }
static int find_dlss(void) {
    uint8_t *d = find_setter(0x834), *a = find_setter(0x830); uint32_t o; if (!d || !a) return 0;
    g_mgr = (uint8_t *(*)(void))rel_(d + 0x15); g_dlSup = (uint8_t (*)(void *, int))rel_(d + 0x7C); g_aaSup = (uint8_t (*)(void *, int))rel_(a + 0x7C); g_dlSet = (void (*)(void *, int))rel_(d + 0xC2); g_aaSet = (void (*)(void *, int))rel_(a + 0xC2);
    memcpy(&g_offRen, d + 0x78, 4); memcpy(&g_offSet, d + 0xBE, 4); memcpy(&o, a + 0xBE, 4); return g_mgr == (uint8_t *(*)(void))rel_(a + 0x15) && o == g_offSet && g_offSet + 0xA4 == 0x834;
}
static int dlss_now(void) { /* what the game is using */
    const uint8_t *g = g_gfx; if (!g) return DL_GAME; int d = *(const int *)(g + 0xA4), a = *(const int *)(g + 0xA0);
    return d == 4 || d == 5 ? DL_PERF : d == 3 ? DL_BAL : d ? DL_QUAL : a == 2 ? DL_DLAA : DL_OFF;
}
static void dlss_apply(void) { /* main loop, between two frames */
    static int done = DL_GAME, d0, a0; static LONG64 next; static LONG n; LONG64 t = now(); if (!g_dlOk || t < g_dlWait || (g_dlss_mode == done && t < next)) return;
    next = t + g_freq / 2; uint8_t *m = g_mgr(), *g; if (!m || !*(void **)(m + g_offRen)) return;
    g = m + g_offSet; g_gfx = g; int d = *(int *)(g + 0xA4), a = *(int *)(g + 0xA0), wd = 0, wa = 0;
    if (g_dlss_mode == DL_GAME) { if (done == DL_GAME) return; wd = d0; wa = a0; } /* back to what it was */
    else { if (done == DL_GAME) { d0 = d; a0 = a; } if (g_dlss_mode == DL_OFF) wa = 1; else if (g_dlss_mode == DL_DLAA) wa = 2; else wd = g_dlss_mode == DL_QUAL || g_dlss_mode == DL_UQ ? 2 : g_dlss_mode == DL_BAL ? 3 : 4; }
    LONG uq = g_dlss_mode == DL_UQ; if (uq != g_uq) { if (d == 2 && wd == 2) { g_dlSet(g, 3); done = -1; return; } g_uq = uq; } /* one frame in another mode, so that DLSS starts again with the new size */
    g_dlRefused = uq && g_uqBad; if (d == wd && (wd || a == wa)) { done = g_dlss_mode; return; }
    if (wd ? !g_dlSup(*(void **)(m + g_offRen), wd) : wa > 1 && !g_aaSup(*(void **)(m + g_offRen), wa)) { g_dlRefused = 1; if (done != g_dlss_mode && n++ < 40) logf_("DLSS: mode %d is not available here", g_dlss_mode); done = g_dlss_mode; return; }
    if (wd) g_dlSet(g, wd); else { if (d) g_dlSet(g, 0); g_aaSet(g, wa); }
    done = g_dlss_mode; if (n++ < 40) logf_("DLSS: mode %d set (DLSS %d -> %d, anti-aliasing %d -> %d)", g_dlss_mode, d, wd, a, *(int *)(g + 0xA0));
}

/* ---------- settings: also takes over changes of the ini file while the game is running ---------- */
static wchar_t g_ini[MAX_PATH + 40]; static int g_rings; static FILETIME g_iniT;
static int ini_get(const wchar_t *k, int old) { int v = GetPrivateProfileIntW(L"Fix", k, -1, g_ini); return v < 0 ? old : v; } /* missing, or the file is being written right now */
/* On and off: the graphics profile of the game sets how many mirrors are calculated, and copies that number into the settings of every frame. Change it on the way: at least lo, at most hi. */
static struct { volatile LONG lo, hi, seen; } g_mirC = { 0, 0x7FFFFFFF, -1 }; static int g_mirMode, g_mirSwOk; /* 0 as set in the game, 1 on, 2 off */
static void mir_mode(int m) { g_mirMode = m; if (m == 2) { InterlockedExchange(&g_mirC.lo, 0); InterlockedExchange(&g_mirC.hi, 0); } else { InterlockedExchange(&g_mirC.hi, 0x7FFFFFFF); InterlockedExchange(&g_mirC.lo, m == 1 ? 4 : 0); } }
enum { MO_FILL, MO_BOTH, MO_DIST, MO_CALM, MO_PART, MO_SHARP, MO_N }; static int g_monS[MO_N] = { 0, 0, -1, 0, 0, 1 }, g_monOk, g_monCan; /* picture on the monitor: fill the window; both eyes; distance that fits at the seam, cm, 0 = far, -1 = every point its own; calmed, 0..3; which part, %; sharp part of the quad views. See mon_code.h */ static void vm_ini(void); static void car_ini(void); static void hud_ini(void); static void mon_ini(void);
static void ini_zones(void) {
    static const wchar_t *const k[4] = { L"FoveatedInner", L"FoveatedOuter", L"FoveatedFixedInner", L"FoveatedFixedOuter" }; int i, v;
    for (i = 0; i < 4; i++) { v = ini_get(k[i], (int)g_fovA[i]); if (v >= 1 && v <= 85) g_fovA[i] = (float)v; }
    v = ini_get(L"Sharpness", g_sharp); if (v >= 0 && v <= 100) g_sharp = v;
    v = ini_get(L"PanelFollow", g_follow); if (v == 0 || v == 1) g_follow = v;
    v = ini_get(L"EyeLight", g_eyeLight); if (v >= 0 && v <= 150) g_eyeLight = v;
    v = ini_get(L"EyeFocus", g_eyeFocus); if (v >= 0 && v <= 200) g_eyeFocus = v;
    { static const wchar_t *const w[3] = { L"SeatUp", L"SeatForward", L"SeatRight" }; int c; for (c = 0; c < 3; c++) { v = (int)GetPrivateProfileIntW(L"Fix", w[c], 999, g_ini); if (v >= -50 && v <= 50 && v != g_seat[c]) { g_seat[c] = v; g_seatGo = 1; } } }
    vm_ini(); car_ini(); hud_ini(); mon_ini(); v = ini_get(L"RearMirrors", g_mirMode); if (v >= 0 && v <= 2 && v != g_mirMode) mir_mode(v);
    v = ini_get(L"MenuWidth", g_menuW); if (v >= 50 && v <= 150) g_menuW = v;
    v = ini_get(L"TextureDetail", g_tex); if (v >= 0 && v <= 2) g_tex = v;
    { static const wchar_t *const cn[3] = { L"Brightness", L"Contrast", L"Saturation" }; int j; for (j = 0; j < 3; j++) { v = ini_get(cn[j], g_col[j]); if (v != g_col[j] && v >= (j == 2 ? 0 : 50) && v <= (j == 2 ? 200 : 150)) g_col[j] = v; } }
    v = ini_get(L"DlssUltraScale", g_uqScale); if (v >= 70 && v <= 95) g_uqScale = v;
    g_fovFar = ini_get(L"FoveatedOuterRate", g_fovFar); g_fovTest = ini_get(L"FoveatedTest", g_fovTest); g_rings = ini_get(L"FoveatedRings", g_rings);
}
static void ini_watch(void) { /* log thread */
    WIN32_FILE_ATTRIBUTE_DATA a; static int first = 1;
    if (!g_fov) return;
    if (GetFileAttributesExW(g_ini, GetFileExInfoStandard, &a) && CompareFileTime(&a.ftLastWriteTime, &g_iniT)) {
        g_iniT = a.ftLastWriteTime;
        if (!first) {
            int e = g_fovEye; ini_zones(); v2_live(); g_fovCfg = ini_get(L"Foveated", g_fovCfg) != 0; g_fovOn = !v2_active && g_fovCfg; g_fovEye = ini_get(L"FoveatedEyeTracking", g_fovEye) != 0; InterlockedIncrement(&g_cfg); g_ngpu[0] = g_ngpu[1] = 0; /* measure anew */
            static LONG n; if (n++ < 200) logf_("settings: foveated %d, eye tracking %d, zones %.0f/%.0f, fixed %.0f/%.0f deg, outside %dx%d, rings %d, test %d", g_fovOn, g_fovEye, g_fovA[0], g_fovA[1], g_fovA[2], g_fovA[3], g_fovFar, g_fovFar, g_rings, g_fovTest);
            if (e != g_fovEye) g_pnFixed = !g_fovEye;
        }
        first = 0;
    }
}
/* ---- brightness, contrast, saturation ----
 * Applied to the finished picture of each eye: xrReleaseSwapchainImage of an eye picture is put off until xrEndFrame, when all work of the game has been
 * submitted; then a full screen pass from a copy, then the release. At 100/100/100 nothing of this happens. */
static const char g_gdHlsl[] =
"Texture2DArray<float4> S : register(t0); cbuffer C : register(b0) { float bri; float con; float sat; float lin; };\n"
"float4 V(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3.0 : -1.0, i == 2 ? -3.0 : 1.0, 0.0, 1.0); }\n"
"float3 dec(float3 c) { return c <= 0.04045 ? c / 12.92 : pow((abs(c) + 0.055) / 1.055, 2.4); }\n"
"float3 enc(float3 c) { return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(abs(c), 1.0 / 2.4) - 0.055; }\n"
"float4 P(float4 p : SV_Position) : SV_Target {\n"
"  float4 o = S.Load(int4(p.xy, 0, 0)); float3 c = saturate(o.rgb); if (lin < 0.5) c = dec(c);\n"
"  c = lerp(dot(c, float3(0.2126, 0.7152, 0.0722)).xxx, c, sat);\n"
"  float m = max(c.r, max(c.g, c.b)), g = bri * bri; c = max(c * (g > 1.0 ? g / (1.0 + max(m, 0.0) * (g - 1.0)) : g), 0.0);\n" /* brighter: white stays white */
"  c = enc(min(c, 1.0)); const float v = 0.42;\n"
"  c = con < 1.0 ? v + (c - v) * con : c < v ? v * pow(abs(c) / v, con) : 1.0 - (1.0 - v) * pow(abs(1.0 - c) / (1.0 - v), con);\n"
"  c = saturate(c + (frac(52.9829189 * frac(dot(floor(p.xy), float2(0.06711056, 0.00583715)))) - 0.5) / 255.0);\n" /* against steps in the sky */
"  return float4(lin < 0.5 ? c : dec(c), o.a);\n"
"}\n";
typedef struct { XrHandle h; int64_t fmt; ID3D12Resource *im[8]; uint32_t n, q[8], qh, qt; int eye, pend; } Swc; static Swc g_sw[32]; /* swapchains of the game */
static volatile LONG g_gdSt; static ID3D12RootSignature *g_gdRs; static ID3D12PipelineState *g_gdPs; static DXGI_FORMAT g_gdFmt; static void *g_gdVs, *g_gdPc; static ID3D12DescriptorHeap *g_gdH, *g_gdRt; static UINT g_gdHi, g_gdRi, g_gdN; static ID3D12Fence *g_gdF; static UINT64 g_gdV;
static struct { ID3D12CommandAllocator *a; ID3D12GraphicsCommandList *l; UINT64 v; } g_gdA[16]; static struct { ID3D12Resource *r; D3D12_RESOURCE_DESC d; } g_gdT[2]; static struct { ID3D12Resource *b; UINT64 v; int st, n; LONG64 t; uint32_t key; } g_gdC;
static int col_on(void) { return g_col[0] != 100 || g_col[1] != 100 || g_col[2] != 100; }
static Swc *sw_of(XrHandle h) { int i; for (i = 0; i < 32; i++) if (g_sw[i].h == h && h) return g_sw + i; return NULL; }
static void gd_init(void) { /* log thread: compiling takes a while */
    LONG st = -1; ID3D12Device *dv = NULL; void *sig = NULL, *err = NULL; const char *why = "device";
    typedef HRESULT (WINAPI *PC)(const void *, SIZE_T, const char *, const void *, void *, const char *, const char *, UINT, UINT, void **, void **); typedef HRESULT (WINAPI *PS)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, void **, void **);
    HMODULE m = LoadLibraryW(L"d3dcompiler_47.dll"); PC dc = m ? (PC)GetProcAddress(m, "D3DCompile") : NULL; HMODULE d12 = GetModuleHandleW(L"d3d12.dll"); PS ds = d12 ? (PS)GetProcAddress(d12, "D3D12SerializeRootSignature") : NULL; int i;
    if (SUCCEEDED(ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&dv)) && dv) do {
        why = "compiler"; if (!dc || !ds || FAILED(dc(g_gdHlsl, sizeof g_gdHlsl - 1, NULL, NULL, NULL, "V", "vs_5_0", 1 << 15, 0, &g_gdVs, &err)) || FAILED(dc(g_gdHlsl, sizeof g_gdHlsl - 1, NULL, NULL, NULL, "P", "ps_5_0", 1 << 15, 0, &g_gdPc, &err))) { if (err) logf_("Colours: %.300s", (const char *)ID3D10Blob_GetBufferPointer((ID3D10Blob *)err)); break; }
        D3D12_DESCRIPTOR_RANGE rg = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0 }; D3D12_ROOT_PARAMETER rp[2]; memset(rp, 0, sizeof rp); rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[0].DescriptorTable.NumDescriptorRanges = 1; rp[0].DescriptorTable.pDescriptorRanges = &rg; rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[1].Constants.Num32BitValues = 4;
        D3D12_ROOT_SIGNATURE_DESC rd = { 2, rp, 0, NULL, D3D12_ROOT_SIGNATURE_FLAG_NONE }; why = "root signature"; if (FAILED(ds(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, NULL)) || !sig) break;
        if (FAILED(ID3D12Device_CreateRootSignature(dv, 0, ID3D10Blob_GetBufferPointer((ID3D10Blob *)sig), ID3D10Blob_GetBufferSize((ID3D10Blob *)sig), &IID_ID3D12RootSignature, (void **)&g_gdRs))) break;
        why = "memory"; D3D12_DESCRIPTOR_HEAP_DESC hd = { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 64, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 }, hr = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 64, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
        if (FAILED(ID3D12Device_CreateDescriptorHeap(dv, &hd, &IID_ID3D12DescriptorHeap, (void **)&g_gdH)) || FAILED(ID3D12Device_CreateDescriptorHeap(dv, &hr, &IID_ID3D12DescriptorHeap, (void **)&g_gdRt)) || FAILED(ID3D12Device_CreateFence(dv, 0, 0, &IID_ID3D12Fence, (void **)&g_gdF))) break;
        g_gdHi = ID3D12Device_GetDescriptorHandleIncrementSize(dv, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); g_gdRi = ID3D12Device_GetDescriptorHandleIncrementSize(dv, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        for (i = 0; i < 16; i++) { if (FAILED(ID3D12Device_CreateCommandAllocator(dv, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&g_gdA[i].a)) || FAILED(ID3D12Device_CreateCommandList(dv, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_gdA[i].a, NULL, &IID_ID3D12GraphicsCommandList, (void **)&g_gdA[i].l))) break; ID3D12GraphicsCommandList_Close(g_gdA[i].l); }
        if (i == 16) st = 1;
    } while (0);
    if (sig) ID3D10Blob_Release((ID3D10Blob *)sig);
    if (st < 0) logf_("Colours: NOT possible (%s)", why);
    if (dv) ID3D12Device_Release(dv);
    InterlockedExchange(&g_gdSt, st);
}
static void gd_check(void) { /* log thread: did the picture really change? */
    void *m = NULL; int i, k, c; double s[2][3] = { { 0 } }; if (g_gdC.st != 1 || ID3D12Fence_GetCompletedValue(g_gdF) < g_gdC.v) return;
    if (SUCCEEDED(ID3D12Resource_Map(g_gdC.b, 0, NULL, &m)) && m) {
        for (i = 0; i < 2; i++) for (k = 0; k < 256 * 256; k++) for (c = 0; c < 3; c++) s[i][c] += ((uint8_t *)m)[i * 262144 + 4 * k + c];
        ID3D12Resource_Unmap(g_gdC.b, 0, NULL); logf_("Colours check, brightness %u contrast %u saturation %u: average %.0f %.0f %.0f before, %.0f %.0f %.0f after", g_gdC.key >> 20, g_gdC.key >> 10 & 1023, g_gdC.key & 1023, s[0][0] / 65536, s[0][1] / 65536, s[0][2] / 65536, s[1][0] / 65536, s[1][1] / 65536, s[1][2] / 65536);
    }
    g_gdC.st = 0;
}
static void gd_run(Swc *w, ID3D12Resource *o) {
    D3D12_RESOURCE_DESC d = { 0 }; ID3D12Device *dv = NULL; int i, k; UINT a; if (g_gdSt != 1 || !o || !g_queue) return;
    ((void *(STDMETHODCALLTYPE *)(ID3D12Resource *, D3D12_RESOURCE_DESC *))o->lpVtbl->GetDesc)(o, &d); DXGI_FORMAT f = (DXGI_FORMAT)w->fmt; int srgb = f == 29 || f == 91, fine = (srgb || f == 28 || f == 87 || f == 24) && d.SampleDesc.Count == 1 && !(d.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
    { static int n; if (!n++) logf_("Colours: picture %llux%u, %u layer(s), format %d (texture %d)%s", (unsigned long long)d.Width, d.Height, d.DepthOrArraySize, (int)f, (int)d.Format, fine ? "" : " - NOT possible"); }
    if (!fine) { InterlockedExchange(&g_gdSt, -1); return; }
    UINT64 done = ID3D12Fence_GetCompletedValue(g_gdF); i = 0; while (i < 16 && g_gdA[i].v > done) i++;
    if (i == 16) return;
    if (FAILED(ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&dv)) || !dv) return;
    if (g_gdFmt != f) { /* once */
        if (g_gdPs) { ID3D12Device_Release(dv); return; } /* the eyes always have the same format */
        D3D12_GRAPHICS_PIPELINE_STATE_DESC p; memset(&p, 0, sizeof p); p.pRootSignature = g_gdRs; p.VS.pShaderBytecode = ID3D10Blob_GetBufferPointer((ID3D10Blob *)g_gdVs); p.VS.BytecodeLength = ID3D10Blob_GetBufferSize((ID3D10Blob *)g_gdVs); p.PS.pShaderBytecode = ID3D10Blob_GetBufferPointer((ID3D10Blob *)g_gdPc); p.PS.BytecodeLength = ID3D10Blob_GetBufferSize((ID3D10Blob *)g_gdPc);
        p.BlendState.RenderTarget[0].RenderTargetWriteMask = 15; p.SampleMask = ~0u; p.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; p.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; p.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; p.NumRenderTargets = 1; p.RTVFormats[0] = f; p.SampleDesc.Count = 1;
        if (FAILED(ID3D12Device_CreateGraphicsPipelineState(dv, &p, &IID_ID3D12PipelineState, (void **)&g_gdPs))) { logf_("Colours: NOT possible (pipeline)"); InterlockedExchange(&g_gdSt, -1); ID3D12Device_Release(dv); return; }
        g_gdFmt = f;
    }
    for (k = 0; k < 2 && g_gdT[k].r && (g_gdT[k].d.Width != d.Width || g_gdT[k].d.Height != d.Height || g_gdT[k].d.Format != d.Format || g_gdT[k].d.DepthOrArraySize != d.DepthOrArraySize); k++) ;
    if (k == 2) { if (done < g_gdV) { ID3D12Device_Release(dv); return; } k = 0; ID3D12Resource_Release(g_gdT[0].r); g_gdT[0].r = NULL; } /* another size and the old one is no longer in use */
    if (!g_gdT[k].r) {
        D3D12_HEAP_PROPERTIES hp = { .Type = D3D12_HEAP_TYPE_DEFAULT, .CreationNodeMask = 1, .VisibleNodeMask = 1 }; D3D12_RESOURCE_DESC q = d; q.Flags = D3D12_RESOURCE_FLAG_NONE; q.Alignment = 0; q.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        if (FAILED(ID3D12Device_CreateCommittedResource(dv, &hp, D3D12_HEAP_FLAG_NONE, &q, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void **)&g_gdT[k].r))) { g_gdT[k].r = NULL; ID3D12Device_Release(dv); return; } g_gdT[k].d = d;
    }
    ID3D12Resource *t = g_gdT[k].r; ID3D12GraphicsCommandList *l = g_gdA[i].l; D3D12_RESOURCE_BARRIER b[2]; ID3D12CommandAllocator_Reset(g_gdA[i].a); if (FAILED(ID3D12GraphicsCommandList_Reset(l, g_gdA[i].a, g_gdPs))) { ID3D12Device_Release(dv); return; }
#define GB(n, r, x, y) (sh_bar(b + n, r, x, y), b[n].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES)
    GB(0, o, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE); ID3D12GraphicsCommandList_ResourceBarrier(l, 1, b); ID3D12GraphicsCommandList_CopyResource(l, t, o);
    GB(0, o, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET); GB(1, t, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); ID3D12GraphicsCommandList_ResourceBarrier(l, 2, b);
    D3D12_VIEWPORT vp_ = { 0, 0, (float)d.Width, (float)d.Height, 0, 1 }; D3D12_RECT rc = { 0, 0, (LONG)d.Width, (LONG)d.Height }; float cb[4] = { g_col[0] / 100.f, g_col[1] / 100.f, g_col[2] / 100.f, (float)srgb };
    ID3D12GraphicsCommandList_SetDescriptorHeaps(l, 1, &g_gdH); ID3D12GraphicsCommandList_SetGraphicsRootSignature(l, g_gdRs); ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(l, 1, 4, cb, 0); ID3D12GraphicsCommandList_RSSetViewports(l, 1, &vp_); ID3D12GraphicsCommandList_RSSetScissorRects(l, 1, &rc); ID3D12GraphicsCommandList_IASetPrimitiveTopology(l, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    for (a = 0; a < d.DepthOrArraySize && a < 2; a++) {
        UINT s = g_gdN++ % 64; D3D12_CPU_DESCRIPTOR_HANDLE hc, hr; D3D12_GPU_DESCRIPTOR_HANDLE hg;
        ((void *(STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_CPU_DESCRIPTOR_HANDLE *))g_gdH->lpVtbl->GetCPUDescriptorHandleForHeapStart)(g_gdH, &hc); ((void *(STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_GPU_DESCRIPTOR_HANDLE *))g_gdH->lpVtbl->GetGPUDescriptorHandleForHeapStart)(g_gdH, &hg); ((void *(STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_CPU_DESCRIPTOR_HANDLE *))g_gdRt->lpVtbl->GetCPUDescriptorHandleForHeapStart)(g_gdRt, &hr);
        hc.ptr += s * g_gdHi; hg.ptr += s * g_gdHi; hr.ptr += s * g_gdRi;
        D3D12_SHADER_RESOURCE_VIEW_DESC sv = { 0 }; sv.Format = f; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY; sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2DArray.MipLevels = 1; sv.Texture2DArray.FirstArraySlice = a; sv.Texture2DArray.ArraySize = 1; ID3D12Device_CreateShaderResourceView(dv, t, &sv, hc);
        D3D12_RENDER_TARGET_VIEW_DESC rv = { 0 }; rv.Format = f; rv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY; rv.Texture2DArray.FirstArraySlice = a; rv.Texture2DArray.ArraySize = 1; ID3D12Device_CreateRenderTargetView(dv, o, &rv, hr);
        ID3D12GraphicsCommandList_OMSetRenderTargets(l, 1, &hr, FALSE, NULL); ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(l, 0, hg); ID3D12GraphicsCommandList_DrawInstanced(l, 3, 1, 0, 0);
    }
    uint32_t key = (uint32_t)g_col[0] << 20 | (uint32_t)g_col[1] << 10 | (uint32_t)g_col[2]; int chk = !g_gdC.st && g_gdC.key != key && g_gdC.n < 40 && f != 24 && d.Width >= 1024 && d.Height >= 1024 && now() - g_gdC.t > g_freq;
    if (chk && !g_gdC.b) { D3D12_HEAP_PROPERTIES hp = { .Type = D3D12_HEAP_TYPE_READBACK, .CreationNodeMask = 1, .VisibleNodeMask = 1 }; D3D12_RESOURCE_DESC q = { .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, .Width = 524288, .Height = 1, .DepthOrArraySize = 1, .MipLevels = 1, .SampleDesc = { 1, 0 }, .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR };
        if (FAILED(ID3D12Device_CreateCommittedResource(dv, &hp, D3D12_HEAP_FLAG_NONE, &q, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void **)&g_gdC.b))) { g_gdC.n = 99; chk = 0; } }
    GB(0, t, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, chk ? D3D12_RESOURCE_STATE_COPY_SOURCE : D3D12_RESOURCE_STATE_COPY_DEST); if (chk) GB(1, o, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE); ID3D12GraphicsCommandList_ResourceBarrier(l, chk ? 2 : 1, b);
    if (chk) {
        D3D12_BOX bx = { (UINT)d.Width * 6 / 10, d.Height * 4 / 10, 0, (UINT)d.Width * 6 / 10 + 256, d.Height * 4 / 10 + 256, 1 };
        for (k = 0; k < 2; k++) { D3D12_TEXTURE_COPY_LOCATION to = { .pResource = g_gdC.b, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT }, fr = { .pResource = k ? o : t, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX }; to.PlacedFootprint.Offset = 262144 * k; to.PlacedFootprint.Footprint = (D3D12_SUBRESOURCE_FOOTPRINT){ f, 256, 256, 1, 1024 }; ID3D12GraphicsCommandList_CopyTextureRegion(l, &to, 0, 0, 0, &fr, &bx); }
        GB(0, t, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST); GB(1, o, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET); ID3D12GraphicsCommandList_ResourceBarrier(l, 2, b);
    }
    ID3D12Device_Release(dv); if (FAILED(ID3D12GraphicsCommandList_Close(l))) return;
    ID3D12CommandList *e = (ID3D12CommandList *)l; ID3D12CommandQueue_ExecuteCommandLists(g_queue, 1, &e); g_gdA[i].v = ++g_gdV; ID3D12CommandQueue_Signal(g_queue, g_gdF, g_gdV);
    if (chk) { g_gdC.key = key; g_gdC.t = now(); g_gdC.n++; g_gdC.v = g_gdV; g_gdC.st = 1; }
}
static XrResult sw_release(Swc *w) { /* the release that was put off */
    XF((XrHandle, const void *), xrReleaseSwapchainImage); w->pend = 0; return p_xrReleaseSwapchainImage ? p_xrReleaseSwapchainImage(w->h, NULL) : -2;
}
static void gd_frame(const void *info) { /* before xrEndFrame */
    int i; uint32_t k, c, e; for (i = 0; i < 32; i++) if (g_sw[i].h && g_sw[i].pend) { Swc *w = g_sw + i; if (col_on() && w->pend <= (int)w->n) gd_run(w, w->im[w->pend - 1]); sw_release(w); }
    if (!info) return;
    const uint8_t *const *l = *(const uint8_t *const *const *)((const uint8_t *)info + 0x20); c = *(const uint32_t *)((const uint8_t *)info + 0x1C); /* which swapchains belong to the eyes: views of a projection layer */
    for (k = 0; l && k < c; k++) if (l[k] && *(const int *)l[k] == 35) for (e = 0; e < *(const uint32_t *)(l[k] + 0x20) && e < 2; e++) { Swc *w = sw_of(*(const XrHandle *)(*(const uint8_t *const *)(l[k] + 0x28) + 0x60 * e + 0x40)); if (w) w->eye = 1; }
}
EXPORT XrResult xrCreateSwapchain(XrHandle s, const void *info, XrHandle *out) {
    XF((XrHandle, const void *, XrHandle *), xrCreateSwapchain); if (!p_xrCreateSwapchain) return -2;
    XrResult r = p_xrCreateSwapchain(s, info, out); int i;
    if (r >= 0 && out) { Swc *w = sw_of(*out); if (w) w->h = 0; } /* left over from an earlier session */
    if (r >= 0 && out && info) for (i = 0; i < 32; i++) if (!g_sw[i].h) { memset(g_sw + i, 0, sizeof g_sw[i]); g_sw[i].h = *out; g_sw[i].fmt = *(const int64_t *)((const uint8_t *)info + 0x20); break; }
    if (r >= 0 && out && info && g_fov) v2_created(info, *out);
    return r;
}
EXPORT XrResult xrEnumerateSwapchainImages(XrHandle h, uint32_t cap, uint32_t *n, void *im) {
    XF((XrHandle, uint32_t, uint32_t *, void *), xrEnumerateSwapchainImages); if (!p_xrEnumerateSwapchainImages) return -2;
    XrResult r = p_xrEnumerateSwapchainImages(h, cap, n, im); Swc *w = sw_of(h); uint32_t i;
    if (r >= 0 && w && cap && im && n) for (i = 0; i < *n && i < 8; i++) { const uint8_t *q = (const uint8_t *)im + 0x18 * i; if (*(const int *)q == 1000028001) { w->im[i] = *(ID3D12Resource *const *)(q + 0x10); w->n = i + 1; } }
    return r;
}
EXPORT XrResult xrAcquireSwapchainImage(XrHandle h, const void *a, uint32_t *ix) {
    XF((XrHandle, const void *, uint32_t *), xrAcquireSwapchainImage); if (!p_xrAcquireSwapchainImage) return -2;
    Swc *w = sw_of(h); if (w && w->pend) sw_release(w); /* a frame without xrEndFrame */
    XrResult r = p_xrAcquireSwapchainImage(h, a, ix); if (r >= 0 && w && ix) w->q[w->qh++ % 8] = *ix;
    return r;
}
EXPORT XrResult xrReleaseSwapchainImage(XrHandle h, const void *a) {
    XF((XrHandle, const void *), xrReleaseSwapchainImage); if (!p_xrReleaseSwapchainImage) return -2;
    if (g_monCan) mon_releasing(h);
    Swc *w = sw_of(h); uint32_t ix = 99; if (w && w->qt != w->qh) ix = w->q[w->qt++ % 8];
    if (v2_active) { v2_releasing(h); return p_xrReleaseSwapchainImage(h, a); }
    if (w && w->eye && col_on() && g_gdSt == 1 && !w->pend && ix < w->n && w->qt == w->qh) { w->pend = (int)ix + 1; return 0; }
    return p_xrReleaseSwapchainImage(h, a);
}
EXPORT XrResult xrDestroySwapchain(XrHandle h) {
    XF((XrHandle), xrDestroySwapchain); Swc *w = sw_of(h); if (w) { if (w->pend) sw_release(w); memset(w, 0, sizeof *w); }
    return p_xrDestroySwapchain ? p_xrDestroySwapchain(h) : -2;
}
/* ---------- settings panel in the headset ----------
 * Ctrl+Enter opens and closes it, Ctrl+up/down selects a line, Ctrl+left/right changes it. The panel is drawn with GDI by the log thread
 * and shown as a quad layer in front of the driver, where the head was when it was opened. */
#define PW 1152
#define PH 792
#define PRH 54 /* height of a line */
static volatile LONG g_pnDirty; static XrHandle g_pnSc, g_pnSess; static volatile LONG64 g_pnSave;
static struct { ID3D12Resource *up; uint8_t *m; ID3D12CommandAllocator *a; UINT64 v; volatile LONG full; } g_pb[3]; static int g_pbShow = -1; static ID3D12Resource *g_pnTex[16]; static uint32_t g_pnTexN; static ID3D12GraphicsCommandList *g_pnL; static ID3D12Fence *g_pnF; static UINT64 g_pnV;
#define PGS 9
static int g_page; static const struct { int a, b; const wchar_t *n; } g_pg[PGS] = { { P_ON, P_TEST, L"Foveated" }, { P_DLSS, P_SAT, L"Picture" }, { P_EYE, P_FOCUS, L"Eyes" }, { P_MIRON, P_MIR7, L"Mirrors" }, { P_VON, P_VBACK, L"Virtual mirror" }, { P_CARV, P_CARM, L"Cars" }, { P_HUD, P_HZ, L"FPS" }, { P_MON, P_MONS, L"Monitor" }, { P_CENTER, P_TILT, L"General" } };
/* Foveated rendering and quad views share a page: the first line chooses one of them, below are the lines that belong to it. */
static int pn_mode(void) { return v2s.on && !v2_bad ? 2 : g_fovCfg ? 1 : 0; }
static int mir_list(int *l); static int pn_rows(int *l) { int i, a = g_pg[g_page].a, b = g_pg[g_page].b, m = pn_mode(), n = 0; if (a == P_MIRON) { int z[8], k = mir_list(z); b = P_MIRON + 2 * (k > 4 ? 4 : k); } if (g_page) for (i = a; i <= b; i++) l[n++] = i; else { l[n++] = P_ON; if (m) for (i = m == 2 ? P_QW : P_PRESET; i <= (m == 2 ? P_QONE : P_TEST); i++) l[n++] = i; } return n; }
static float g_pnPose[7]; static volatile LONG64 g_glassT; /* something about the picture was changed: show the panel almost transparent for a moment */
static int glass(void) { LONG64 t = g_glassT; return t && now() - t < 3 * g_freq; }
static void pn_text(HDC d, HFONT f, COLORREF c, int x, int y, const wchar_t *t, int right) { SelectObject(d, f); SetTextColor(d, c); SetTextAlign(d, right ? TA_RIGHT : TA_LEFT); ExtTextOutW(d, x, y, 0, NULL, t, (UINT)wcslen(t), NULL); }
static const int g_pre[3][5] = { { 22, 40, 32, 46, 2 }, { 15, 30, 24, 38, 4 }, { 11, 20, 18, 28, 4 } }; /* inner, outer, fixed inner, fixed outer, rate outside */
static int pn_preset(void) { int i, o = g_pnFixed ? 2 : 0; for (i = 0; i < 3; i++) if ((int)g_fovA[o] == g_pre[i][o] && (int)g_fovA[o + 1] == g_pre[i][o + 1] && (g_fovFar >= 4) == (g_pre[i][4] >= 4)) return i; return -1; }
static const struct { int p; const wchar_t *n; } g_mod[4] = { { 0, L"as set in the game" }, { 6, L"F (older)" }, { 10, L"J (transformer)" }, { 11, L"K (transformer)" } };
static int pn_model(void) { int i; for (i = 0; i < 4; i++) if (g_mod[i].p == g_preset) return i; return -1; }
static int g_glassDrawn;
/* ---- Mirrors ----
 * For every view the game collects the reflecting surfaces and computes a mirrored camera from the normal and a point of each one. Tilt the normal of the mirrors of the own car
 * before it does: that is what turning the glass does to the picture in it. Own car = near the driver and always at the same place in the car. The angles are saved per car (the game
 * tells which one the driver, number 0, gets) and mirror (by its mesh). A mirror is only found while it is visible, so its place is saved too: next time the list is complete at once. Reflecting surface (68h): +00h normal, +0Ch distance, +10h point, +48h list of shapes, +60h own camera (screens instead of mirrors). */
#define MIR 8
static struct { const uint8_t *o; uint32_t key; float c[3]; int n, known; LONG fn; short up, side; } g_mir[MIR]; static int g_mirN, g_mirOk, g_mirSave; static LONG64 g_mirT; static LONG g_mirCarN;
static char g_car[64]; static volatile LONG g_carN; /* car of the driver, counts the changes */ static wchar_t g_mirSec[80] = L"Mirrors";
static void (*o_refl)(uint8_t *, uint64_t, void *, void *, void *);
static void h_car(int driver, const char *path) { /* data/vehicles/HONDA_NSX_GT3/data/honda_nsx_gt3_actor.xml */
    const char *p; char n[64]; int i = 0; if (driver || !path) return; p = strstr(path, "vehicles/"); if (p) p += 9; else { p = strrchr(path, '/'); p = p ? p + 1 : path; }
    for (; *p && *p != '/' && *p != '\\' && i < 63; p++) n[i++] = (*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || *p == '-' || *p == '_' ? *p : '_'; n[i] = 0;
    if (strcmp(n, g_car)) { strcpy(g_car, n); logf_("car of the driver: %s", n); } InterlockedIncrement(&g_carN);
}
static void mir_write(int i) { /* tenths of a degree: up, right; cm: right, up, in front */
    wchar_t k[16], v[64]; if (!g_mir[i].key) return; swprintf(k, 16, L"m%08X", g_mir[i].key); swprintf(v, 64, L"%d,%d,%d,%d,%d", g_mir[i].up, g_mir[i].side, (int)lroundf(100 * g_mir[i].c[0]), (int)lroundf(100 * g_mir[i].c[1]), (int)lroundf(-100 * g_mir[i].c[2])); WritePrivateProfileStringW(g_mirSec, k, v, g_ini);
}
static const wchar_t *const g_monN[MO_N] = { L"MonitorFill", L"MonitorBothEyes", L"MonitorSeam", L"MonitorCalm", L"MonitorPart", L"MonitorSharp" }; static int mon_get(int i) { wchar_t t[16]; GetPrivateProfileStringW(L"Fix", g_monN[i], L"", t, 16, g_ini); int v = t[0] ? _wtoi(t) : i == MO_DIST ? -1 : i == MO_SHARP; if (i == MO_DIST) return v < 0 ? -1 : !v ? 0 : v < 40 ? 40 : v > 5000 ? 5000 : v; if (i == MO_CALM) return v < 0 ? 0 : v > 3 ? 3 : v; return i == MO_PART ? v < -100 ? -100 : v > 100 ? 100 : v : v != 0; }
static int hz_get(void) { int v = (int)GetPrivateProfileIntW(L"Fix", L"HorizonLock", 0, g_ini); return v < 0 ? 0 : v > 100 ? 100 : v; }
static void mon_ini(void) { int i; g_hz = hz_get(); for (i = 0; i < MO_N; i++) g_monS[i] = mon_get(i); }
static void mon_save(void) { int i; wchar_t b[16]; if (hz_get() != g_hz) { swprintf(b, 16, L"%d", g_hz); WritePrivateProfileStringW(L"Fix", L"HorizonLock", b, g_ini); logf_("panel: HorizonLock=%d", g_hz); } for (i = 0; i < MO_N; i++) if (mon_get(i) != g_monS[i]) { swprintf(b, 16, L"%d", g_monS[i]); WritePrivateProfileStringW(L"Fix", g_monN[i], b, g_ini); logf_("panel: %ls=%d", g_monN[i], g_monS[i]); } }
static void mir_load(void) { /* perhaps another car: forget everything, read what is known about this one */
    int i, a, b, x, y, z; uint32_t k; static wchar_t t[2048]; const wchar_t *p; for (i = 0; i < g_mirN; i++) if (g_mirSave >> i & 1) mir_write(i);
    g_mirSave = 0; g_mirN = 0; memset(g_mir, 0, sizeof g_mir); if (g_car[0]) swprintf(g_mirSec, 80, L"Mirrors %hs", g_car);
    t[0] = t[1] = 0; GetPrivateProfileSectionW(g_mirSec, t, 2048, g_ini);
    for (p = t; *p && g_mirN < MIR; p += wcslen(p) + 1) if (swscanf(p, L"m%x=%d,%d,%d,%d,%d", &k, &a, &b, &x, &y, &z) == 6 && k && abs(a) <= 200 && abs(b) <= 200) { i = g_mirN; g_mir[i].key = k; g_mir[i].up = (short)a; g_mir[i].side = (short)b; g_mir[i].c[0] = x / 100.f; g_mir[i].c[1] = y / 100.f; g_mir[i].c[2] = -z / 100.f; g_mir[i].known = 1; g_mirN++; }
    logf_("mirrors: %d known for %ls", g_mirN, g_mirSec);
}
static void mir_tilt(uint8_t *e, const float *cam, float up, float side) { /* degrees */
    float *n = (float *)e, *p = (float *)(e + 0x10), l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), s = n[0] * (cam[0] - p[0]) + n[1] * (cam[1] - p[1]) + n[2] * (cam[2] - p[2]) < 0 ? -1 : 1, d0 = n[0] * p[0] + n[1] * p[1] + n[2] * p[2]; if (!(l > 0.5f)) return;
    float a[3] = { s * n[0] / l, s * n[1] / l, s * n[2] / l }, h = sqrtf(a[0] * a[0] + a[2] * a[2]); if (h < 0.3f) return; /* the normal towards the driver; r = up x normal: to the right, u = normal x r: up along the glass */
    float r[3] = { a[2] / h, 0, -a[0] / h }, u[3] = { a[1] * r[2], a[2] * r[0] - a[0] * r[2], -a[1] * r[0] }, x = tanf(side * 0.0174533f), y = tanf(up * 0.0174533f), m[3]; int i;
    for (i = 0; i < 3; i++) m[i] = a[i] + x * r[i] + y * u[i]; l = sqrtf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]); for (i = 0; i < 3; i++) n[i] = s * m[i] / l;
    float d1 = n[0] * p[0] + n[1] * p[1] + n[2] * p[2]; n[3] = n[3] * d0 < 0 ? -d1 : d1;
}
#include "vm_code.h"
static void h_refl(uint8_t *t, uint64_t a, void *b, void *c, void *d) {
    int vv = -1;
    { const uint8_t *r = *(uint8_t **)(t + 8); static LONG was[2] = { -1, -1 }, n_; LONG m = *(const LONG *)(r + 0xBC), k = (LONG)((*(uint8_t **)(t + 0x28) - *(uint8_t **)(t + 0x20)) / 0x68); if ((m != was[0] || (k > 0 && !was[1])) && n_ < 30) { n_++; was[0] = m; was[1] = k > 0; logf_("mirrors: %ld surfaces in the view, limit %ld, pictures %ld, size %.2f", k, m, *(const LONG *)(r + 0xC0), *(const float *)(r + 0xC4)); } }
    const uint8_t *view = *(uint8_t **)(t + 0x10); uint8_t *e = *(uint8_t **)(t + 0x20), *z = *(uint8_t **)(t + 0x28);
    if (view && g_drive && vr_active()) {
        const float *V = (const float *)view, *P = (const float *)(view + 0x80), *cam = (const float *)(view + 0x394); int v = P[8] > 0, i, j, k4 = v2_four(); if (k4) { int x = v2_view_of(view); v = x == 1 || x == 4; k4 = x < 0 || x == 2 ? -1 : 1; { static LONG once; if (k4 < 0 && !once++) logf_("mirrors: a view that is not known (%d)", x); } } const float *q = g_view[v].q; hz_view(V, P, v);
        if (g_mirT != g_driveT || g_mirCarN != g_carN) { g_mirT = g_driveT; g_mirCarN = g_carN; mir_load(); }
        if (g_view[v].ok && k4 >= 0 && (k4 || fabsf(P[8]) > 0.001f)) vv = v;
        if (vv >= 0 && e) for (; e + 0x68 <= z; e += 0x68) {
            const uint8_t *const *sh = *(const uint8_t *const *const *)(e + 0x48); const float *p = (const float *)(e + 0x10), *n = (const float *)e; if (*(void **)(e + 0x60)) { static LONG q_; float x_ = p[0] - cam[0], y_ = p[1] - cam[1], z_ = p[2] - cam[2]; if (x_ * x_ + y_ * y_ + z_ * z_ < 4 && g_fn % 900 < 2 && q_++ < 12) logf_("mirrors: a screen with its own camera, %.2f m away, %.2f up", sqrtf(x_ * x_ + y_ * y_ + z_ * z_), y_); continue; } if (!sh || !*sh || fabsf(n[1]) > 0.8f) continue;
            float w[3] = { p[0] - cam[0], p[1] - cam[1], p[2] - cam[2] }, k[3], o[3], x[4]; if (w[0] * w[0] + w[1] * w[1] + w[2] * w[2] > 2.6f * 2.6f) continue;
            for (i = 0; i < 3; i++) k[i] = V[i] * w[0] + V[4 + i] * w[1] + V[8 + i] * w[2]; /* seen from the eye */
            x[0] = -q[0]; x[1] = -q[1]; x[2] = -q[2]; x[3] = q[3]; rot_inv(x, k, o); for (i = 0; i < 3; i++) o[i] += g_view[v].p[i]; /* in the car */
            for (i = 0; i < g_mirN && g_mir[i].o != *sh; i++) ;
            if (i == g_mirN) { const uint32_t *h = (const uint32_t *)(*sh + 0x26C); uint32_t g = 2166136261u; for (j = 0; j < 4; j++) g = (g ^ h[j]) * 16777619u; g ^= g >> 15; if (o[0] > 0) g ^= 0x5bd1e995u; /* the bounding sphere of the mesh; left and right may be the same mesh */
                for (i = 0; i < g_mirN; i++) if (!g_mir[i].o && g_mir[i].key == g && fabsf(o[0] - g_mir[i].c[0]) + fabsf(o[1] - g_mir[i].c[1]) + fabsf(o[2] - g_mir[i].c[2]) < 0.6f) break; /* known from last time */
                if (i == g_mirN) { for (i = 0; i < g_mirN && g_mir[i].key; i++) ; if (i == MIR) continue; memset(&g_mir[i], 0, sizeof g_mir[i]); if (i == g_mirN) g_mirN++; }
                g_mir[i].o = *sh; g_mir[i].key = g; memcpy(g_mir[i].c, o, 12); }
            float dx = fabsf(o[0] - g_mir[i].c[0]) + fabsf(o[1] - g_mir[i].c[1]) + fabsf(o[2] - g_mir[i].c[2]); if (dx > 0.25f) { g_mir[i].n = 0; memcpy(g_mir[i].c, o, 12); continue; } /* another car passing by, or the head was centred again */
            if (g_mir[i].fn != g_fn) { g_mir[i].fn = g_fn; if (++g_mir[i].n == 60) {
                for (j = 0; j < g_mirN; j++) if (j != i && g_mir[j].key == g_mir[i].key) { if (g_mir[j].known && !g_mir[i].known) { g_mir[i].up = g_mir[j].up; g_mir[i].side = g_mir[j].side; } memset(&g_mir[j], 0, sizeof g_mir[j]); } /* the same one at another place */
                if (!g_mir[i].known) { g_mir[i].known = 1; g_mirSave |= 1 << i; g_pnSave = now(); }
                logf_("mirror %08X: %.2f right, %.2f up, %.2f m in front of the driver, tilted %.1f up, %.1f right", g_mir[i].key, o[0], o[1], -o[2], g_mir[i].up / 10.f, g_mir[i].side / 10.f); } }
            if ((g_mir[i].up || g_mir[i].side) && g_mir[i].n > 2) mir_tilt(e, cam, g_mir[i].up / 10.f, g_mir[i].side / 10.f);
        }
    }
    int on = vv >= 0 && g_vmOn && g_vmOk && g_vm.st == 1; o_refl(t, a, b, c, d); if (on && g_vm.fn != g_fn && vm_inside(view)) vm_render(t, b, c, view, vv);
}
static int mir_list(int *l) { /* the mirrors from left to right */
    int i, j, n = 0; for (i = 0; i < g_mirN; i++) if (g_mir[i].known && g_mir[i].key) { for (j = n++; j > 0 && g_mir[l[j - 1]].c[0] > g_mir[i].c[0]; j--) l[j] = l[j - 1]; l[j] = i; } return n;
}
static int mir_side(const int *l, int m, int q) { /* 0 left, 1 middle, 2 right. The middle one is higher than those outside; alone it is at eye level or higher */
    const float *c = g_mir[l[q]].c, *o; if (m == 3) return q; if (m == 2) { o = g_mir[l[!q]].c; return c[1] > o[1] + 0.12f ? 1 : o[1] > c[1] + 0.12f ? (c[0] < 0 ? 0 : 2) : 2 * q; }
    return c[1] > -0.02f && fabsf(c[0]) < 0.8f ? 1 : c[0] < 0 ? 0 : 2;
}
static int patch_car(void) { /* the game notes in its log which car every driver gets */
    static const uint8_t p[] = { 0x89,0x74,0x24,0x30, 0x4C,0x89,0x74,0x24,0x28, 0x48,0x89,0x44,0x24,0x20, 0x4D,0x8B,0xCC, 0x45,0x8B,0xC7, 0x48,0x8D,0x15 }; uint8_t *h = code_find(p, sizeof p), *t; int32_t d; DWORD old; void *f; const char *s;
    if (!h || memcmp(h + 27, "\x48\x8B\xCF\xE8", 4)) return 0;
    memcpy(&d, h + 23, 4); s = (const char *)h + 27 + d; if (IsBadReadPtr(s, 64) || memcmp(s, "Vehicle planning envelope selected: driver=%d car=%s", 52)) return 0;
    uint8_t c[] = { 0x48,0x83,0xEC,0x40, 0x44,0x89,0xF9, 0x4C,0x89,0xE2, 0xFF,0x15,0x1A,0,0,0, 0x48,0x83,0xC4,0x40, 0x4D,0x8B,0xCC, 0x45,0x8B,0xC7, 0x48,0x8B,0x15,0x11,0,0,0, 0x48,0x8B,0xCF, 0xFF,0x25,0x10,0,0,0 }; /* h_car(r15d, r12); then what was here: r9, r8d, rdx = the text, rcx; back */
    t = VirtualAlloc(NULL, 128, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); if (!t) return 0; memcpy(t, c, sizeof c);
    d = 48 - 16; memcpy(t + 12, &d, 4); d = 56 - 33; memcpy(t + 29, &d, 4); d = 64 - 42; memcpy(t + 38, &d, 4); f = (void *)h_car; memcpy(t + 48, &f, 8); f = (void *)s; memcpy(t + 56, &f, 8); f = h + 30; memcpy(t + 64, &f, 8);
    return VirtualProtect(t, 128, PAGE_EXECUTE_READ, &old) && jump_to(h + 14, t);
}
static int patch_mirror_switch(void) {
    static const uint8_t p[] = { 0x41,0x8B,0x86,0x8C,0,0,0, 0x89,0x86,0x94,6,0,0, 0x41,0x8B,0x86,0x90,0,0,0, 0x89,0x86,0x9C,6,0,0 }; uint8_t *h = code_find(p, sizeof p), *t, *q; DWORD old; void *f = (void *)&g_mirC;
    static const uint8_t c[] = { 0x89,0x41,0x08, 0x3B,0x01, 0x0F,0x42,0x01, 0x3B,0x41,0x04, 0x0F,0x47,0x41,0x04 }; /* rcx = &g_mirC: seen = eax; if (eax < lo) eax = lo; if (eax > hi) eax = hi. rcx is free here */
    if (!h || !(t = q = VirtualAlloc(NULL, 96, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE))) return 0;
    memcpy(q, p, 7); q += 7; memcpy(q, "\x48\xB9", 2); memcpy(q + 2, &f, 8); q += 10; memcpy(q, c, sizeof c); q += sizeof c; memcpy(q, p + 7, 13); q += 13; memcpy(q, "\xFF\x25\0\0\0\0", 6); f = h + 20; memcpy(q + 6, &f, 8);
    return VirtualProtect(t, 96, PAGE_EXECUTE_READ, &old) && jump_to(h, t);
}
static int patch_mirrors(void) {
    static const uint8_t p[] = { 0x48,0x8B,0xC4, 0x48,0x89,0x50,0x10, 0x55,0x53,0x56,0x57, 0x41,0x54, 0x41,0x55, 0x41,0x56, 0x41,0x57, 0x48,0x8D,0xA8,0x58,0xFC,0xFF,0xFF, 0x48,0x81,0xEC,0x68,4,0,0 }; uint8_t *h = code_find(p, sizeof p), *t; DWORD old; void *f;
    if (!h || !(t = VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE))) return 0;
    memcpy(t, p, 15); memcpy(t + 15, "\xFF\x25\0\0\0\0", 6); f = h + 15; memcpy(t + 21, &f, 8); *(void **)&o_refl = t; return VirtualProtect(t, 64, PAGE_EXECUTE_READ, &old) && jump_to(h, (void *)h_refl);
}
static const wchar_t *mir_name(int r) { /* line of the page: which mirror, and up or down before left or right */
    static wchar_t t[60]; static const wchar_t *const w[3] = { L"Left mirror", L"Middle mirror", L"Right mirror" }; int l[MIR], m = mir_list(l), g = r / 2, a, two = 0, nr = 1, s; if (g >= m) return L""; s = mir_side(l, m, g);
    for (a = 0; a < m; a++) if (mir_side(l, m, a) == s) { two++; nr += a < g; } if (two > 1) swprintf(t, 60, L"%ls %d, %ls", w[s], nr, r & 1 ? L"left or right" : L"up or down"); else swprintf(t, 60, L"%ls, %ls", w[s], r & 1 ? L"left or right" : L"up or down"); return t;
}
#include "hud_code.h"
static float g_vmU, g_vmB; /* used, available, GB */
static void pn_draw(void) { /* log thread: draw into a free buffer */
    static HDC dc; static HBITMAP bm; static uint8_t *px; static HFONT f[3]; static uint8_t *map; static int mapN; int i, b = -1;
    if (!dc) {
        BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), PW, -PH, 1, 32, BI_RGB } }; dc = CreateCompatibleDC(NULL); bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0); if (!bm) return; SelectObject(dc, bm); SetBkMode(dc, TRANSPARENT);
        static const int h[3] = { 40, 34, 27 }; for (i = 0; i < 3; i++) f[i] = CreateFontW(-h[i], 0, 0, 0, i ? FW_NORMAL : FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
    }
    for (i = 0; i < 3; i++) if (i != g_pbShow && !g_pb[i].full && g_pb[i].m) b = i;
    if (b < 0) { InterlockedExchange(&g_pnDirty, 1); return; }
    int gl = glass(); g_glassDrawn = gl;
    wchar_t t[260], v[120]; RECT c = { 0, 0, PW, PH }; HBRUSH br = CreateSolidBrush(RGB(24, 28, 35)); FillRect(dc, &c, br); DeleteObject(br);
    const COLORREF ink = RGB(240, 243, 247), soft = RGB(165, 174, 186), hi = RGB(80, 230, 130); int o = g_pnFixed ? 2 : 0; double part = 1, tot = 0;
    if (g_inW > 200 && g_view[0].ok) { /* same calculation as for the picture itself */
        int e, n[3] = { 0 }, tw = (g_inW + 15) / 16, th = (g_inH + 15) / 16; float g[3] = { 0, 0, -1 }; if (!g_pnFixed) memcpy(g, g_gaze, 12);
        if (tw * th > mapN) { free(map); mapN = tw * th; map = malloc(mapN); }
        if (map) { for (e = 0; e < 2; e++) { zones_fill(map, tw, tw, th, g_inW, g_inH, 16, g_view[e].t, g, g_fovA[o], g_fovA[o + 1], g_cap.extra && g_fovFar >= 4 ? 10 : 5, 0); for (i = 0; i < tw * th; i++) n[map[i] == 0 ? 0 : map[i] == 5 ? 1 : 2]++; }
            tot = 2.0 * g_inW * g_inH / 1e6; part = (n[0] + n[1] / 4.0 + n[2] / 16.0) / (n[0] + n[1] + n[2]); }
    }
    pn_text(dc, f[0], ink, 40, 24, L"PMR VR Fix", 0);
    swprintf(t, 160, L"%.0f fps, %d missed in the last second", g_pnFps, g_pnMiss); pn_text(dc, f[2], g_pnMiss ? RGB(255, 170, 70) : hi, PW - 40, 34, t, 1);
    int fl = g_fovOk && g_fovOn; if (g_page == 1 && g_lastEv >= 2 && g_outW) swprintf(t, 160, L"%d x %d calculated, %d x %d shown per eye", (int)g_inW, (int)g_inH, g_outW, g_outH); else if (g_page == 2) { if (g_efSt == 1 && g_lastEv >= 2 && g_gazeOk && (g_eyeLight || g_eyeFocus)) { if (g_efF > 0.01f) swprintf(t, 160, L"You look at something %.1f m away, light %+.1f", 1 / g_efF, g_efEv); else swprintf(t, 160, L"You look into the distance, light %+.1f", g_efEv); } else wcscpy(t, !g_fovEye ? L"Eye tracking is off: the centre of the view counts" : g_lastEv >= 2 && !g_gazeOk ? L"Eye tracking is not active" : L"Follows your eyes, needs eye tracking and DLSS"); }
    else if (g_page == 3) wcscpy(t, !g_mirOk ? L"Not available" : g_mirSwOk && g_mirMode == 2 ? L"No mirrors: saves work for processor and graphics card" : g_mirSwOk && !g_mirMode && !g_mirC.seen ? L"Your graphics settings switch the mirrors off" : g_lastEv < 2 && !g_hasPl ? L"Works while driving" : (i = mir_list((int[MIR]){ 0 })) > 1 ? L"Look into the mirror while you turn it. Saved per car" : i ? L"New car: look into the other mirrors once" : L"New car: look into every mirror once");
    else if (g_page == 5) { if (!g_carOk) wcscpy(t, L"Not available"); else if (g_carMax[0] >= CARALL && g_carMax[1] >= CARALL) wcscpy(t, L"Fewer cars save time, above all at the start of a race"); else if (g_hasPl < 1) wcscpy(t, L"Works while driving"); else swprintf(t, 160, L"In view %d of %d, in the mirrors %d of %d", g_carShown[0], g_carNear[0], g_carShown[1], g_carNear[1]); }
    else if (g_page == 6) wcscpy(t, g_hd.st < 0 ? L"Not available" : L"A small line in the headset"); else if (g_page == 7) wcscpy(t, !g_monOk ? L"Not available" : L"For streams and videos, changes nothing in the headset");
    else if (g_page == 4) wcscpy(t, !g_vmOk || g_vm.st < 0 ? L"Not available" : !g_vmOn ? L"A wide mirror that floats in the car" : !g_vm.car ? L"Appears as soon as you are in the car" : L"The same picture for both eyes, calculated once");
    else if (!g_page && pn_mode() == 2) { if (!v2_active) wcscpy(t, L"Quad views are being switched on"); else if (v2_four()) swprintf(t, 160, L"Four pictures with %d x %d pixels, sharp part %d x %d %%", (int)g_inW, (int)g_inH, v2_size(0), v2_size(1)); else wcscpy(t, g_hasPl ? L"Quad views start in a moment" : L"Quad views start as soon as you are in the car"); }
    else if (!g_page && v2_active) wcscpy(t, L"Quad views are being switched off");
    else if (!g_page && !pn_mode()) wcscpy(t, L"All pixels are calculated in full detail");
    else if (g_page) wcscpy(t, g_page == 1 ? L"DLSS and sharpness work while driving" : L"Settings are saved in pmr_vr_fix.ini");
    else if (g_lastEv < 2) wcscpy(t, L"Foveated rendering works while driving with DLSS or DLAA"); else if (fl) swprintf(t, 160, L"%.0f %% fewer pixels to shade (%.1f instead of %.1f million)", 100 * (1 - part), tot * part, tot); else wcscpy(t, L"Foveated rendering is off: all pixels are shaded");
    pn_text(dc, f[1], ink, 40, 82, t, 0);
    uint32_t tk = GetTickCount(); int both = g_gt.msOff > 0 && g_gt.msOn > 0 && g_gt.tOff && tk - g_gt.tOff < 25000 && tk - g_gt.tOn < 25000;
    if (g_fovTest && !both) swprintf(t, 160, L"%ls", L"Graphics card: measuring, takes 10 to 20 seconds ...");
    else if (both) swprintf(t, 160, L"Graphics card: %.1f ms instead of %.1f ms (%.0f %% less)", g_gt.msOn, g_gt.msOff, 100 * (1 - g_gt.msOn / g_gt.msOff));
    float wm = whole_ms(); int tight = 0;
    if (!g_fovTest && !both) { if (wm > 0 && g_per > 0) { swprintf(t, 160, L"Graphics card: %.1f of %.1f ms per frame", wm, g_per); tight = wm > 0.92f * g_per; } else t[0] = 0; }
    pn_text(dc, f[2], both ? hi : tight ? RGB(255, 170, 70) : soft, 40, 126, t, 0);
    static const wchar_t *const n[P_N] = { L"Method", L"Preset", L"Full detail up to", L"Half detail up to", L"Outside of that", L"Always show rings", L"Measure (on/off every 5 s)", L"DLSS", L"DLSS model", L"Sharpness", L"Texture detail", L"Brightness", L"Contrast", L"Colour saturation", L"Eye tracking", L"Light adaptation", L"Depth of field", L"Rear-view mirrors", L"", L"", L"", L"", L"", L"", L"", L"", L"Virtual mirror", L"Width", L"Higher or lower", L"Left or right", L"Distance", L"Angle of view", L"Looks up or down", L"Camera behind the driver", L"Opponents in view", L"Opponents in the mirrors", L"FPS, CPU and GPU display", L"Left or right", L"Higher or lower", L"Size", L"Picture on the monitor", L"Monitor: joined from both eyes", L"Monitor: seam fits at a distance of", L"Monitor: calm picture", L"Monitor: higher or lower part", L"Monitor: sharp part of quad views", L"Centre the view now", L"Seat height", L"Seat forward or back", L"Seat left or right", L"Horizon lock", L"Panel follows the head", L"Menu width in the headset", L"Centring also resets tilt", L"Sharp part, width", L"Sharp part, height", L"Sharp part, higher or lower", L"Soft edge", L"Follows from an eye movement of", L"Sharp part adapts to the distance", L"DLSS model of the surroundings", L"One picture for the headset" };
    static const wchar_t *const pr[4] = { L"Quality", L"Balanced", L"Performance", L"own values" }, *const dl[DL_N] = { L"as set in the game", L"off (TAA)", L"Performance", L"Balanced", L"Quality", L"DLAA (sharpest, slowest)", L"Ultra Quality" };
    int sy = 166, x0 = 44; if (g_pnSel < 0) { RECT z = { 24, sy, PW - 24, sy + PRH - 3 }; br = CreateSolidBrush(RGB(48, 62, 84)); FillRect(dc, &z, br); DeleteObject(br); pn_text(dc, f[1], hi, PW - 44, sy + 1, L"‹  ›", 1); }
    int gap, tf = 1; for (;; tf = 2) { SIZE z; int sum = 0; SelectObject(dc, f[tf]); for (i = 0; i < PGS; i++) { GetTextExtentPoint32W(dc, g_pg[i].n, (int)wcslen(g_pg[i].n), &z); sum += z.cx; } gap = (PW - 160 - sum) / (PGS - 1); if (gap > 34) gap = 34; if (gap >= 14 || tf == 2) break; } /* depends on the font */
    for (i = 0; i < PGS; i++) { SIZE z; pn_text(dc, f[tf], i == g_page ? ink : RGB(120, 128, 140), x0, sy + 1, g_pg[i].n, 0); GetTextExtentPoint32W(dc, g_pg[i].n, (int)wcslen(g_pg[i].n), &z); if (i == g_page) { RECT u = { x0, sy + PRH - 8, x0 + z.cx, sy + PRH - 5 }; br = CreateSolidBrush(hi); FillRect(dc, &u, br); DeleteObject(br); } x0 += z.cx + gap; }
    int rw[P_N], rn = pn_rows(rw), ri; for (ri = 0; ri < rn; ri++) {
        i = rw[ri]; int y = 232 + ri * PRH, sub = i > P_ON && i < P_DLSS, dim = (sub && !fl) || (i == P_DLSS && !g_dlOk) || (i > P_MIRON && i <= P_MIR7 && g_mirSwOk && (g_mirMode == 2 || (!g_mirMode && !g_mirC.seen))) || (i > P_VON && i <= P_VBACK && !g_vmOn) || (i > P_HUD && i <= P_HZ && !g_hdS[H_MODE]) || (i == P_MOND && !g_monS[MO_BOTH]) || (i == P_MONU && !g_monS[MO_FILL]) || (i == P_MONS && !v2_active) || (i == P_SHARP && (g_lastEv < 2 || (g_shSt < 0 && !v2_active))) || (i == P_TEX && (g_lastEv < 2 || !g_texOk)) || (i >= P_BRI && i <= P_SAT && g_gdSt < 0);
        if (i == g_pnSel) { RECT z = { 24, y, PW - 24, y + PRH - 3 }; sy = y; br = CreateSolidBrush(RGB(48, 62, 84)); FillRect(dc, &z, br); DeleteObject(br); }
        if (i >= P_QW && i <= P_QDEP && v2_four()) { static const COLORREF q[6] = { RGB(60, 230, 110), RGB(60, 230, 110), RGB(60, 230, 110), RGB(255, 225, 40), RGB(70, 160, 255), RGB(255, 255, 255) }; int two = i <= P_QH && (i == P_QW ? v2s.fw : v2s.fh) != v2_size(i == P_QH); RECT z = { 28, y + 12, 37, y + PRH - 16 }; br = CreateSolidBrush(q[i - P_QW]); FillRect(dc, &z, br); DeleteObject(br); if (two) { z.top = (z.top + z.bottom) / 2; br = CreateSolidBrush(RGB(255, 140, 0)); FillRect(dc, &z, br); DeleteObject(br); } } /* colour of the lines in the picture */
        pn_text(dc, f[1], i == g_pnSel ? ink : dim ? RGB(95, 102, 113) : soft, 44, y + 1, i >= P_MIR0 && i <= P_MIR7 ? mir_name(i - P_MIR0) : n[i], 0);
        if (i >= P_MIR0 && i <= P_MIR7) { int l[MIR], m = mir_list(l), g = (i - P_MIR0) / 2, u = !((i - P_MIR0) & 1); if (g < m) { int q = u ? g_mir[l[g]].up : g_mir[l[g]].side; if (!q) wcscpy(v, L"as in the game"); else swprintf(v, 80, L"%.1f° %ls", fabsf(q / 10.f), u ? q > 0 ? L"up" : L"down" : q > 0 ? L"to the right" : L"to the left"); } }
        else switch (i) {
        case P_ON: { int m = pn_mode(), now_ = v2_active ? 2 : g_fovOn ? 1 : 0; swprintf(v, 80, L"%ls%ls", m == 2 ? L"quad views" : m == 1 ? !g_fovOk ? L"foveated rendering: not available" : L"foveated rendering" : L"off", m != now_ && (m == 2 || v2_active) ? L" …" : L""); break; }
        case P_PRESET: wcscpy(v, pr[pn_preset() < 0 ? 3 : pn_preset()]); break;
        case P_IN: case P_OUT: swprintf(v, 80, L"%.0f°", g_fovA[o + i - P_IN]); break;
        case P_RATE: wcscpy(v, g_fovFar >= 4 ? L"quarter detail (4 x 4)" : L"half detail (2 x 2)"); break;
        case P_DLSS: if (g_dlOk && v2_active) { if (v2s.dlss == DL_UQ) swprintf(v, 80, L"Ultra Quality (%d %%)", g_uqScale); else wcscpy(v, dl[v2s.dlss]); break; } if (!g_dlOk) wcscpy(v, L"not available"); else if (g_dlss_mode == DL_GAME) swprintf(v, 80, L"%ls (%ls)", dl[0], g_gfx ? dlss_now() == DL_DLAA ? L"DLAA" : dl[dlss_now()] : L"?"); else if (g_dlRefused) swprintf(v, 80, L"%ls: not possible here", g_dlss_mode == DL_DLAA ? L"DLAA" : dl[g_dlss_mode]); else if (g_dlss_mode == DL_UQ) swprintf(v, 80, L"Ultra Quality (%d %%)", g_uqScale); else wcscpy(v, dl[g_dlss_mode]); break;
        case P_MODEL: { int q = pn_model(); if (q < 0) swprintf(v, 80, L"preset %c", g_preset + 64); else { float ms = dlss_ms(); if (ms > 0) swprintf(v, 80, L"%ls, %.1f ms", g_mod[q].n, ms); else wcscpy(v, g_mod[q].n); } break; }
        case P_SHARP: if (g_shSt < 0 && !v2_active) wcscpy(v, L"not available"); else if (g_sharp) swprintf(v, 80, g_lastEv < 2 ? L"%d %% (needs DLSS)" : L"%d %%", g_sharp); else wcscpy(v, L"off"); break;
        case P_TEX: wcscpy(v, !g_texOk ? L"not available" : g_tex == 0 ? L"as in the game" : g_tex == 1 ? L"finer" : L"finest"); break;
        case P_BRI: case P_CON: case P_SAT: if (g_gdSt >= 0) swprintf(v, 80, L"%d %%", g_col[i - P_BRI]); else wcscpy(v, L"not available"); break;
        case P_EYE: wcscpy(v, !g_gGot ? L"not available" : g_fovEye ? g_gazeOk || !g_hasPl ? L"on" : L"on, no gaze right now" : L"off, centre of the view"); break;
        case P_LIGHT: if (!g_evOk || g_efSt < 0) wcscpy(v, L"not available"); else if (g_eyeLight) swprintf(v, 80, L"%d %%", g_eyeLight); else wcscpy(v, L"off"); break;
        case P_FOCUS: if (g_efSt < 0) wcscpy(v, L"not available"); else if (g_eyeFocus) swprintf(v, 80, g_fovEye ? L"%d %%" : L"%d %% (needs eye tracking)", g_eyeFocus); else wcscpy(v, L"off"); break;
        case P_MIRON: if (!g_mirSwOk) wcscpy(v, L"not available"); else if (g_mirMode) wcscpy(v, g_mirMode == 1 ? L"on" : L"off"); else swprintf(v, 80, L"as in the game%ls", g_mirC.seen < 0 ? L"" : g_mirC.seen ? L" (on)" : L" (off)"); break;
        case P_VON: wcscpy(v, !g_vmOk || g_vm.st < 0 ? L"not available" : g_vmOn ? L"on" : L"off"); break;
        case P_VW + V_W: case P_VW + V_DIST: swprintf(v, 80, L"%d cm", g_vmS[i - P_VW]); break;
        case P_VW + V_UP: swprintf(v, 80, L"%d cm %ls eye level", abs(g_vmS[V_UP]), g_vmS[V_UP] < 0 ? L"below" : L"above"); break;
        case P_VW + V_SIDE: if (!g_vmS[V_SIDE]) wcscpy(v, L"straight ahead"); else swprintf(v, 80, L"%d cm to the %ls", abs(g_vmS[V_SIDE]), g_vmS[V_SIDE] < 0 ? L"left" : L"right"); break;
        case P_VW + V_VIEW: swprintf(v, 80, L"%d°", g_vmS[V_VIEW]); break;
        case P_VW + V_TILT: if (!g_vmS[V_TILT]) wcscpy(v, L"straight back"); else swprintf(v, 80, L"%.1f° %ls", abs(g_vmS[V_TILT]) / 10.f, g_vmS[V_TILT] < 0 ? L"down" : L"up"); break;
        case P_VBACK: swprintf(v, 80, L"%.1f m", g_vmS[V_BACK] / 100.f); break;
        case P_CARV: case P_CARM: { int q = g_carMax[i - P_CARV]; if (!g_carOk) wcscpy(v, L"not available"); else if (q >= CARALL) wcscpy(v, L"all"); else swprintf(v, 80, L"the nearest %d", q); break; }
        case P_HUD: wcscpy(v, g_hd.st < 0 ? L"not available" : !g_hdS[H_MODE] ? L"off" : g_hdS[H_MODE] == 1 ? L"follows the head" : L"fixed in the car"); break;
        case P_HUD + H_SIDE: if (!g_hdS[H_SIDE]) wcscpy(v, L"in the middle"); else swprintf(v, 80, L"%d° %ls", abs(g_hdS[H_SIDE]), g_hdS[H_SIDE] < 0 ? L"left" : L"right"); break;
        case P_HUD + H_UP: if (!g_hdS[H_UP]) wcscpy(v, L"in the middle"); else swprintf(v, 80, L"%d° %ls", abs(g_hdS[H_UP]), g_hdS[H_UP] < 0 ? L"down" : L"up"); break;
        case P_HZ: swprintf(v, 80, L"%d %%", g_hdS[H_SIZE]); break;
        case P_MON: wcscpy(v, !g_monOk ? L"not available" : g_monS[MO_FILL] ? L"fills the window" : L"whole picture"); break;
        case P_MONB: wcscpy(v, !g_monCan ? L"not available" : g_monS[MO_BOTH] ? L"on, wider" : L"off, left eye"); break;
        case P_MOND: if (!g_monCan) wcscpy(v, L"not available"); else if (g_monS[MO_DIST] < 0) wcscpy(v, L"automatic"); else if (!g_monS[MO_DIST]) wcscpy(v, L"far away"); else swprintf(v, 80, L"%.1f m", g_monS[MO_DIST] / 100.f); break;
        case P_MONC: wcscpy(v, !g_monCan ? L"not available" : !g_monS[MO_CALM] ? L"off" : g_monS[MO_CALM] == 1 ? L"a little" : g_monS[MO_CALM] == 2 ? L"medium" : L"strong"); break;
        case P_MONU: if (!g_monS[MO_PART]) wcscpy(v, L"in the middle"); else swprintf(v, 80, L"%d %% %ls", abs(g_monS[MO_PART]), g_monS[MO_PART] < 0 ? L"lower" : L"higher"); break;
        case P_MONS: wcscpy(v, !g_monCan ? L"not available" : g_monS[MO_SHARP] ? L"shown" : L"not shown"); break;
        case P_CENTER: wcscpy(v, g_hmdO ? L"Ctrl + right" : L"not available"); break;
        case P_SEATU: case P_SEATF: case P_SEATR: { int q = g_seat[i - P_SEATU]; static const wchar_t *const w[3][2] = { { L"higher", L"lower" }, { L"forward", L"back" }, { L"to the right", L"to the left" } }; if (!g_setpose) wcscpy(v, L"not available"); else if (!q) wcscpy(v, L"as in the game"); else swprintf(v, 80, L"%d cm %ls", abs(q), w[i - P_SEATU][q < 0]); break; }
        case P_QW: case P_QH: { int q = i == P_QW ? v2s.fw : v2s.fh; swprintf(v, 80, v2_active && q != v2_size(i == P_QH) ? L"%d %% …" : L"%d %%", q); break; }
        case P_QUP: if (!v2s.up) wcscpy(v, L"centred on your gaze"); else swprintf(v, 80, L"%d° %ls", abs(v2s.up), v2s.up > 0 ? L"higher" : L"lower"); break;
        case P_QEDGE: swprintf(v, 80, L"%d %%", v2s.edge); break;
        case P_QDZ: swprintf(v, 80, L"%.1f°", v2s.dz / 10.); break;
        case P_QDEP: wcscpy(v, v2s.conv ? L"on" : L"off"); break;
        case P_QONE: wcscpy(v, v2s.one == 2 ? v2steam ? L"automatic: yes, SteamVR" : L"automatic: no" : v2s.one ? L"yes" : L"no"); break;
        case P_QOUT: wcscpy(v, g_mod[v2s.out == 11 ? 3 : v2s.out == 10 ? 2 : 1].n); break;
        case P_MENUW: swprintf(v, 80, L"%d %%", g_menuW); break;
        case P_HOR: if (!g_mirOk || !g_hmdO) wcscpy(v, L"not available"); else if (!g_hz) wcscpy(v, L"off"); else swprintf(v, 80, L"%d %%", g_hz); break;
        case P_TILT: wcscpy(v, g_tilt > 1 ? L"up/down and sideways" : g_tilt ? L"up/down" : L"off"); break;
        default: wcscpy(v, (i == P_RINGS ? g_rings : i == P_FOLLOW ? g_follow : g_fovTest != 0) ? L"on" : L"off");
        }
        if (i == g_pnSel) { swprintf(t, 160, L"‹  %ls  ›", v); wcscpy(v, t); }
        pn_text(dc, f[1], i == g_pnSel ? hi : dim ? RGB(95, 102, 113) : ink, PW - 44, y + 1, v, 1);
    }
    wchar_t foot[120]; swprintf(foot, 120, L"Ctrl + arrows: change      Ctrl + page up/down: page      Ctrl + %ls: close", g_keyN);
    if (!g_page && !pn_mode()) { static const wchar_t *const w[4] = { L"Foveated rendering", L"One picture per eye, less detail towards the edge. Works at once.", L"Quad views", L"Few pixels for the surroundings, very sharp where you look. Starts after a second." }; for (i = 0; i < 4; i++) pn_text(dc, f[i & 1 ? 2 : 1], i & 1 ? soft : ink, 44, 322 + (i >> 1) * 106 + (i & 1) * 42, w[i], 0); }
    if ((g_page == 6 || g_page == 7) && !g_bad[0]) { static const wchar_t *const w[11] = { L"CPU: all cores together, GPU: load of the graphics card. Orange: fps too low or load too high", L"Small display in the headset with frames per second and load, in any corner", L"Degrees from straight ahead", L"Degrees from straight ahead", L"100 % is about as high as the lines of this panel", L"For streams and videos: without black bars, something at the top and bottom is cut off", L"The left eye, and at the right what only the right eye sees. Close things can show a seam", L"Automatic: near and far things both fit, needs DLSS or DLAA", L"Does not follow every small movement of your head. The edges are cut off a little", L"Which part of the picture is cut off when it fills the window", L"Off: the monitor only shows the coarse surroundings, saves a little work" }; if (g_page == 6 || g_pnSel >= P_MON) pn_text(dc, f[2], hi, 40, PH - 80, w[g_pnSel < P_HUD || g_pnSel > P_MONS ? 0 : g_pnSel - P_HUD + 1], 0); }
    if (g_page == 8 && g_pnSel == P_HOR && !g_bad[0]) pn_text(dc, f[2], hi, 40, PH - 80, L"The world stays level when the car dives or jumps. 100 %: the car moves around you", 0);
    if (g_page == 5) { static const wchar_t *const w[3] = { L"The nearest ones are drawn, the others appear when they get close enough.", L"Closer than 20 m everyone is drawn, so nobody next to you is invisible.", L"They all keep racing, also the ones that are not drawn." }; for (i = 0; i < 3; i++) pn_text(dc, f[2], soft, 44, 380 + i * 42, w[i], 0); }
    int hs = g_pnSel; if (g_page == 0 && !g_bad[0] && (hs < 0 || hs <= P_TEST || (hs >= P_QW && hs <= P_QONE))) {
        static const wchar_t *const h1[7] = { L"Ctrl + left/right: off, foveated rendering or quad views", L"Ready-made zones: Quality is the least visible, Performance saves the most", L"Inside of the inner ring every pixel is calculated", L"Up to the outer ring half of the detail, less outside of it", L"How coarse the picture gets outside of the outer ring", L"Shows the rings all the time, not only on this page", L"Switches it off and on every 5 seconds and compares the time of the graphics card" },
            *const h2[8] = { L"Green: now, orange: new size, a second later. Larger is sharper, but slower", L"Green: now, orange: new size, a second later. Larger is sharper, but slower", L"Lower: the dashboard stays sharp too. Keep the red dot inside of the yellow frame", L"Between the yellow lines the sharp part fades into the surroundings", L"Red: your gaze. The sharp part only moves when it leaves the blue circle", L"Look at the steering wheel: the white cross should be single there, not double", L"F costs least, J and K cost more and can look calmer", L"Yes: if the picture bounces when you move your head. Costs a little speed" };
        pn_text(dc, f[2], hi, 40, PH - (pn_mode() == 2 ? 80 : 90), hs < 0 ? h1[0] : hs <= P_TEST ? h1[hs] : h2[hs - P_QW], 0); }
    else if (g_bad[0]) { swprintf(t, 260, L"Not active in this version of the game: %hs", g_bad); pn_text(dc, f[2], RGB(255, 170, 70), 40, PH - 90, t, 0); }
    else if (g_vmB > 0 && g_vmU > g_vmB) { swprintf(t, 160, L"Video memory is full (%.1f of %.1f GB), that costs a lot of speed", g_vmU, g_vmB); pn_text(dc, f[2], RGB(255, 170, 70), 40, PH - 90, t, 0); }
    pn_text(dc, f[2], soft, 40, PH - 50, foot, 0);
    if (!g_bad[0] && !v2_active && g_pnSel == P_SHARP && g_sharp && g_lastEv >= 2 && g_shSt == 1) pn_text(dc, f[2], hi, 40, PH - 90, L"To compare: left of the thin line without, right of it with sharpening", 0);
    GdiFlush();
    { uint8_t *d = g_pb[b].m; const uint8_t *p = px; int x, y; static uint8_t pm[3][256]; static const uint8_t al[3] = { 255, 26, 190 }; /* normal; transparent; the selected line meanwhile */
      if (!pm[0][255]) for (y = 0; y < 3; y++) for (x = 0; x < 256; x++) { float c = x / 255.f; c = (c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f)) * al[y] / 255.f; pm[y][x] = (uint8_t)(255 * (c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1 / 2.4f) - 0.055f) + 0.5f); }
      for (y = 0; y < PH; y++, d += PW * 4, p += PW * 4) { int k = !gl ? 0 : y >= sy && y < sy + PRH - 3 ? 2 : 1; for (x = 0; x < PW; x++) { int in = k < 2 || (x >= 24 && x < PW - 24); const uint8_t *q = pm[in ? k : 1]; d[4 * x] = q[p[4 * x + 2]]; d[4 * x + 1] = q[p[4 * x + 1]]; d[4 * x + 2] = q[p[4 * x]]; d[4 * x + 3] = al[in ? k : 1]; } } }
    InterlockedExchange(&g_pb[b].full, 1);
}
static void pn_changed(void) { InterlockedIncrement(&g_cfg); g_pnSave = now(); g_ngpu[0] = g_ngpu[1] = 0; g_gt.tOff = 0; }
static void pn_key(int k) { /* 0 up, 1 down, 2 left, 3 right, 5 previous page, 6 next page; the line -1 is the one with the pages */
    if (k < 2) g_glassT = 0;
    float *a = g_fovA + (g_pnFixed ? 2 : 0); int d = k == 3 ? 1 : -1;
    if (k > 4 || (g_pnSel < 0 && k > 1)) { g_page = (g_page + (k == 6 || k == 3 ? 1 : PGS - 1)) % PGS; g_pnSel = -1; g_glassT = 0; return; }
    if (k < 2) { int l[P_N], n = pn_rows(l), i = -1, j; for (j = 0; j < n; j++) if (l[j] == g_pnSel) i = j; i += k ? 1 : -1; g_pnSel = i == -1 ? -1 : i < -1 ? l[n - 1] : i >= n ? -1 : l[i]; return; }
    if (g_pnSel > P_ON && g_pnSel < P_DLSS && (!g_fovOk || v2_active)) return;
    if (g_pnSel >= P_MIR0 && g_pnSel <= P_MIR7) { int l[MIR], m = mir_list(l), g = (g_pnSel - P_MIR0) / 2; if (g >= m) return; short *q = (g_pnSel - P_MIR0) & 1 ? &g_mir[l[g]].side : &g_mir[l[g]].up; if (abs(*q + 5 * d) > 200) return; *q += 5 * d; g_mirSave |= 1 << l[g]; }
    else switch (g_pnSel) {
    case P_DLSS: if (v2_active) { int q = 2; while (q < DL_N - 1 && g_dlOrd[q] != v2s.dlss) q++; q += d; if (!g_dlOk || q < 2 || q >= DL_N) return; v2s.dlss = g_dlOrd[q]; if (v2_four()) { g_dlss_mode = v2s.dlss; g_dlWait = now() + g_freq * 8 / 10; } break; } else { int q = 0; while (g_dlOrd[q] != g_dlss_mode) q++; q += d; if (!g_dlOk || q < 0 || q >= DL_N) return; g_dlss_mode = g_dlOrd[q]; g_dlWait = now() + g_freq * 8 / 10; break; }
    case P_MODEL: { int q = pn_model(); q = q < 0 ? 0 : q + d; if (q < (v2_active ? 1 : 0) || q > 3) return; g_preset = g_mod[q].p; g_dN = 0; if (v2_active) { v2s.in = g_preset; InterlockedOr(&g_preNew, 12); break; } InterlockedExchange(&g_preNew, 3); break; }
    case P_QW: case P_QH: { int *q = g_pnSel == P_QW ? &v2s.fw : &v2s.fh; if (*q + d < 15 || *q + d > 80) return; *q += d; break; }
    case P_QUP: { int q = v2s.up + d; if (q < -20 || q > 20) return; v2s.up = q; break; }
    case P_QEDGE: { int q = v2s.edge + 5 * d; if (q < 5 || q > 40) return; v2s.edge = q; break; }
    case P_QDZ: { int q = v2s.dz + 5 * d; if (q < 0 || q > 100) return; v2s.dz = q; break; }
    case P_QDEP: v2s.conv = !v2s.conv; break;
    case P_QONE: { static const int s[3] = { 2, 0, 1 }; int i = v2s.one == 2 ? 0 : v2s.one + 1; i += d; if (i < 0 || i > 2) return; v2s.one = s[i]; break; }
    case P_QOUT: { int q = v2s.out == 11 ? 3 : v2s.out == 10 ? 2 : 1; q += d; if (q < 1 || q > 3) return; v2s.out = g_mod[q].p; InterlockedExchange(&v2outer, v2s.out); if (v2_active) InterlockedOr(&g_preNew, 3); break; }
    case P_SHARP: { int q = (g_sharp + 5) / 10 * 10 + 10 * d; if (q < 0 || q > 100 || (g_shSt < 0 && !v2_active)) return; g_sharp = q; break; }
    case P_TEX: { int q = g_tex + d; if (!g_texOk || q < 0 || q > 2) return; g_tex = q; break; }
    case P_BRI: case P_CON: case P_SAT: { int j = g_pnSel - P_BRI, q = g_col[j] + 5 * d; if (g_gdSt < 0 || q < (j == 2 ? 0 : 50) || q > (j == 2 ? 200 : 150)) return; g_col[j] = q; break; }
    case P_FOLLOW: g_follow = !g_follow; g_pnPose[3] = 0; break;
    case P_EYE: if (!g_gGot) return; g_fovEye = !g_fovEye; g_pnFixed = !g_fovEye; break;
    case P_LIGHT: { int q = g_eyeLight + 10 * d; if (!g_evOk || g_efSt < 0 || q < 0 || q > 150) return; g_eyeLight = q; break; }
    case P_FOCUS: { int q = g_eyeFocus + 10 * d; if (g_efSt < 0 || q < 0 || q > 200) return; g_eyeFocus = q; break; }
    case P_CARV: case P_CARM: { int *q = &g_carMax[g_pnSel - P_CARV]; if (!g_carOk || *q + d < 1 || *q + d > CARALL) return; *q += d; break; }
    case P_HUD: case P_HUD + 1: case P_HUD + 2: case P_HZ: { int j = g_pnSel - P_HUD, q = g_hdS[j] + g_hdK[j].step * d; if (g_hd.st < 0 || q < g_hdK[j].lo || q > g_hdK[j].hi) return; g_hdS[j] = q; break; }
    case P_MON: case P_MONB: case P_MONS: if (!g_monOk || (g_pnSel != P_MON && !g_monCan)) return; g_monS[g_pnSel - P_MON] ^= 1; break;
    case P_MOND: { static const int s[] = { -1, 50, 60, 70, 80, 100, 130, 160, 200, 300, 500, 1000, 2000, 0 }; int i, n = sizeof s / sizeof *s, q = g_monS[MO_DIST], at = n - 1; if (!g_monCan) return; if (q < 0) at = 0; else if (q) for (i = n - 2; i > 0; i--) if (s[i] >= q) at = i; at += d; if (at < 0 || at >= n) return; g_monS[MO_DIST] = s[at]; break; }
    case P_MONC: { int q = g_monS[MO_CALM] + d; if (!g_monCan || q < 0 || q > 3) return; g_monS[MO_CALM] = q; break; }
    case P_MONU: { int q = g_monS[MO_PART] + 10 * d; if (!g_monOk || q < -100 || q > 100) return; g_monS[MO_PART] = q; break; }
    case P_VON: if (!g_vmOk || g_vm.st < 0) return; g_vmOn = !g_vmOn; break;
    case P_VW: case P_VW + 1: case P_VW + 2: case P_VW + 3: case P_VW + 4: case P_VW + 5: case P_VW + 6: { int j = g_pnSel - P_VW, q = g_vmS[j] + g_vmK[j].step * d; if (q < g_vmK[j].lo || q > g_vmK[j].hi) return; g_vmS[j] = q; break; }
    case P_MIRON: { int q = g_mirMode + d; if (!g_mirSwOk || q < 0 || q > 2) return; mir_mode(q); break; }
    case P_CENTER: if (k != 3 || !g_hmdO) return; g_cGo = 3; return;
    case P_SEATU: case P_SEATF: case P_SEATR: { int *q = g_seat + g_pnSel - P_SEATU; if (!g_setpose || abs(*q + d) > 50) return; *q += d; g_seatGo = 1; break; }
    case P_MENUW: { int q = g_menuW + 2 * d; if (q < 50 || q > 150) return; g_menuW = q; break; }
    case P_HOR: { int q = g_hz + 10 * d; if (!g_mirOk || !g_hmdO || q < 0 || q > 100) return; g_hz = q; break; }
    case P_TILT: { int q = g_tilt + d; if (q < 0 || q > 2) return; g_tilt = q; break; }
    case P_PRESET: { int o = g_pnFixed ? 2 : 0, q = pn_preset(); q = q < 0 ? 1 : q + d; if (q < 0 || q > 2) return; a[0] = (float)g_pre[q][o]; a[1] = (float)g_pre[q][o + 1]; g_fovFar = g_pre[q][4]; break; }
    case P_IN: { float v = a[0] + d; if (v < 5 || v > 60) return; if (a[1] < v) a[1] = v; a[0] = v; break; }
    case P_OUT: { float v = a[1] + d; if (v < 5 || v > 70) return; if (a[0] > v) a[0] = v; a[1] = v; break; }
    case P_RATE: g_fovFar = g_fovFar >= 4 ? 2 : 4; break;
    case P_ON: { int m = pn_mode() + d; if (m == 1 && !g_fovOk) m += d; if (m < 0 || m > (v2_bad ? 1 : 2)) return; v2s.on = m == 2; if (m < 2) g_fovCfg = m; if (!v2_active) g_fovOn = g_fovCfg; g_fovTest = 0; break; }
    case P_RINGS: g_rings = !g_rings; break;
    case P_TEST: if (!g_fovOn) return; g_fovTest = g_fovTest ? 0 : 5; g_phaseT = 0; break;
    }
    if (g_pnSel != P_TEST && (g_pnSel < P_FOLLOW || g_pnSel == P_MENUW || g_pnSel > P_QH)) g_glassT = now(); /* the measurement shows its result in the panel */
    pn_changed();
}
static void pn_input(LONG ev) { /* once per frame; only while the game has the keyboard */
    static int was, rep; static LONG64 t0; static const int vk[7] = { VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, 0, VK_PRIOR, VK_NEXT }; int i, k = -1; LONG64 t = now(); DWORD pid = 0;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) for (i = 0; i < 7; i++) if (GetAsyncKeyState(i == 4 ? g_key : vk[i]) & 0x8000) k = i;
    if (k < 0) { was = -1; return; }
    if (k == was && (k >= 4 || t - t0 < g_freq * (rep ? 80 : 400) / 1000)) return;
    rep = k == was; was = k; t0 = t; GetWindowThreadProcessId(GetForegroundWindow(), &pid); (void)ev; if (pid != GetCurrentProcessId() || !g_hasPl) return;
    if (k == 4) { g_pnFixed = !(g_fovEye && g_gazeOk); g_pn = !g_pn; g_pnPose[3] = 0; g_pnSel = -1; g_glassT = 0; if (g_pn) logf_("panel: opened"); else if (g_fovTest) { g_fovTest = 0; pn_changed(); } }
    else if (g_pn) pn_key(k); else return;
    InterlockedExchange(&g_pnDirty, 1); if (g_evLog) SetEvent(g_evLog);
}
static void vmem_log(void) { /* every 10 s: how much video memory the game uses */
    static IDXGIAdapter3 *ad; static int st; static LONG64 t0; LONG64 t = now(); DXGI_QUERY_VIDEO_MEMORY_INFO v;
    if (!g_drive || !g_queue || t - t0 < 10 * g_freq) return;
    t0 = t;
    if (!st) {
        st = -1; HRESULT (WINAPI *cf)(REFIID, void **) = (void *)GetProcAddress(LoadLibraryW(L"dxgi.dll"), "CreateDXGIFactory1"); IDXGIFactory1 *f = NULL; ID3D12Device *d = NULL; LUID l; IDXGIAdapter1 *a; UINT i;
        if (!cf || FAILED(ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&d)) || !d) return;
        ((LUID *(STDMETHODCALLTYPE *)(ID3D12Device *, LUID *))d->lpVtbl->GetAdapterLuid)(d, &l); /* COM returns structures through a hidden pointer */ ID3D12Device_Release(d);
        if (FAILED(cf(&IID_IDXGIFactory1, (void **)&f)) || !f) return;
        for (i = 0; !ad && IDXGIFactory1_EnumAdapters1(f, i, &a) == S_OK; i++) { DXGI_ADAPTER_DESC1 ds; if (SUCCEEDED(IDXGIAdapter1_GetDesc1(a, &ds)) && !memcmp(&ds.AdapterLuid, &l, sizeof l)) IDXGIAdapter1_QueryInterface(a, &IID_IDXGIAdapter3, (void **)&ad); IDXGIAdapter1_Release(a); }
        IDXGIFactory1_Release(f); if (ad) st = 1;
    }
    if (st == 1 && SUCCEEDED(IDXGIAdapter3_QueryVideoMemoryInfo(ad, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &v))) { g_vmU = v.CurrentUsage / 1073741824.f; g_vmB = v.Budget / 1073741824.f; logf_("   video memory: %.2f of %.1f GB%s", g_vmU, g_vmB, g_vmU > g_vmB ? " - FULL" : ""); }
}
static void pn_work(void) {
    { static LONG was = -2, md = -1; static int n; if ((g_mirC.seen != was || g_mirMode != md) && n++ < 40) { was = g_mirC.seen; md = g_mirMode; logf_("mirrors: the graphics settings of the game allow %ld, switch %ld", was, md); InterlockedExchange(&g_pnDirty, 1); } }
    if (g_vmOn && g_vmOk && !g_vm.st && g_queue && g_hasPl >= 0) vm_init(); vmem_log(); hud_work(); mon_work(); flat_work(); sh_result(); gd_check(); if (!v2_active && col_on() && !g_gdSt && g_queue) gd_init(); if (!v2_active && g_sharp > 0 && !g_shSt && g_queue && g_hasPl >= 0) sh_init(); if ((g_eyeLight || g_eyeFocus) && !g_efSt && g_queue && g_hasPl >= 0) ef_init(); /* log thread */
    static LONG64 last; LONG64 t = now(); int i;
    if (g_pnState == 1 && !g_pn && g_pbShow < 0 && g_pnDirty == 1) { static int once; if (!once++) { InterlockedExchange(&g_pnDirty, 0); pn_draw(); } } /* fonts and memory are ready before the first use */
    if (g_pn && g_pnState == 1 && (t - last > g_freq || glass() != g_glassDrawn)) InterlockedExchange(&g_pnDirty, 1); /* measured values change on their own */
    if (g_pn && g_pnState == 1 && InterlockedExchange(&g_pnDirty, 0)) { last = t; pn_draw(); }
    if (g_pnSave && t - g_pnSave > g_freq / 2) {
        static const wchar_t *const k[26] = { L"FoveatedInner", L"FoveatedOuter", L"FoveatedFixedInner", L"FoveatedFixedOuter", L"FoveatedOuterRate", L"FoveatedRings", L"FoveatedTest", L"Foveated", L"Dlss", L"DlssPreset", L"TiltReset", L"Sharpness", L"TextureDetail", L"Brightness", L"Contrast", L"Saturation", L"PanelFollow", L"MenuWidth", L"EyeLight", L"EyeFocus", L"SeatUp", L"SeatForward", L"SeatRight", L"FoveatedEyeTracking", L"RearMirrors", NULL };
        int v[25] = { (int)g_fovA[0], (int)g_fovA[1], (int)g_fovA[2], (int)g_fovA[3], g_fovFar, g_rings, 0, g_fovCfg, g_dlss_mode, g_preset, g_tilt, g_sharp, g_tex, g_col[0], g_col[1], g_col[2], g_follow, g_menuW, g_eyeLight, g_eyeFocus, g_seat[0], g_seat[1], g_seat[2], g_fovEye, g_mirMode }; wchar_t b[20]; g_pnSave = 0; /* the measurement is never saved */
        for (i = 0; k[i]; i++) if (i != 6 && !((v2_active || v2later) && i >= 8 && i <= 9) && ini_get(k[i], -9) != v[i]) { swprintf(b, 20, L"%d", v[i]); WritePrivateProfileStringW(L"Fix", k[i], b, g_ini); }
        { static const wchar_t *const qk[11] = { L"On", L"FocusWidth", L"FocusHeight", L"SoftEdge", L"DeadZoneTenths", L"DepthFocus", L"Dlss", L"ModelFocus", L"ModelOutside", L"ShiftUp", L"OneLayer" }; int qv[11] = { v2s.on, v2s.fw, v2s.fh, v2s.edge, v2s.dz, v2s.conv, v2s.dlss, v2s.in, v2s.out, v2s.up, v2s.one }, ch = 0;
          for (i = 0; i < 11; i++) if ((int)GetPrivateProfileIntW(L"QuadViews", qk[i], v2q0[i], g_ini) != qv[i]) { swprintf(b, 20, L"%d", qv[i]); WritePrivateProfileStringW(L"QuadViews", qk[i], b, g_ini); ch = 1; }
          if (ch) logf_("panel: quad views %d, sharp part %d x %d %%, %d deg higher, edge %d, dead zone %d, distance %d, DLSS %d, models %d %d, one picture %d", v2s.on, v2s.fw, v2s.fh, v2s.up, v2s.edge, v2s.dz, v2s.conv, v2s.dlss, v2s.in, v2s.out, v2s.one); }
        for (i = 0; i < MIR; i++) if (g_mirSave >> i & 1 && i < g_mirN) mir_write(i); g_mirSave = 0; vm_save(); hud_save(); mon_save(); for (i = 0; i < 2; i++) { static const wchar_t *const w[2] = { L"CarsInView", L"CarsInMirrors" }; int q = g_carMax[i] >= CARALL ? 0 : g_carMax[i]; if (ini_get(w[i], 0) != q) { wchar_t z[12]; swprintf(z, 12, L"%d", q); WritePrivateProfileStringW(L"Fix", w[i], z, g_ini); logf_("panel: %ls=%d", w[i], q); } }
        WIN32_FILE_ATTRIBUTE_DATA a; if (GetFileAttributesExW(g_ini, GetFileExInfoStandard, &a)) g_iniT = a.ftLastWriteTime;
        logf_("panel: zones %.0f/%.0f, fixed %.0f/%.0f deg, outside %dx%d, rings %d, foveated %d, DLSS %d, model %d, tilt %d, sharpness %d, textures %d, brightness %d, contrast %d, saturation %d, menu width %d, eye tracking %d, light %d, focus %d, seat %d %d %d", g_fovA[0], g_fovA[1], g_fovA[2], g_fovA[3], g_fovFar, g_fovFar, g_rings, g_fovOn, g_dlss_mode, g_preset, g_tilt, g_sharp, g_tex, g_col[0], g_col[1], g_col[2], g_menuW, g_fovEye, g_eyeLight, g_eyeFocus, g_seat[0], g_seat[1], g_seat[2]);
    }
}
static int pn_create(XrHandle sess) {
    XF((XrHandle, const void *, XrHandle *), xrCreateSwapchain); XF((XrHandle, uint32_t, uint32_t *, void *), xrEnumerateSwapchainImages); ID3D12Device *dv = NULL; int i;
    if (!p_xrCreateSwapchain || !p_xrEnumerateSwapchainImages || !g_queue) return -1;
    struct { XrHead h; uint64_t create, usage; int64_t fmt; uint32_t smp, w, hh, faces, arr, mips; } ci = { { 9, NULL }, 0, 1 | 0x10, 29, 1, PW, PH, 1, 1, 1 }; XrResult r = p_xrCreateSwapchain(sess, &ci, &g_pnSc); if (r < 0) { logf_("panel: swapchain failed (%d)", r); return -1; }
    struct { XrHead h; ID3D12Resource *t; } im[16] = { 0 }; for (i = 0; i < 16; i++) im[i].h.type = 1000028001;
    if ((r = p_xrEnumerateSwapchainImages(g_pnSc, 16, &g_pnTexN, im)) < 0) { logf_("panel: images failed (%d)", r); return -1; }
    for (i = 0; i < 16; i++) g_pnTex[i] = im[i].t;
    ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&dv); if (!dv) return -1;
    if (!g_pnF) {
        if (FAILED(ID3D12Device_CreateFence(dv, 0, 0, &IID_ID3D12Fence, (void **)&g_pnF))) return -1;
        for (i = 0; i < 3; i++) { void *m = NULL; if (FAILED(ID3D12Device_CreateCommandAllocator(dv, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&g_pb[i].a)) || !(g_pb[i].up = buffer(dv, PW * 4 * PH, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ)) || FAILED(ID3D12Resource_Map(g_pb[i].up, 0, NULL, &m))) return -1; g_pb[i].m = m; }
        if (FAILED(ID3D12Device_CreateCommandList(dv, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_pb[0].a, NULL, &IID_ID3D12GraphicsCommandList, (void **)&g_pnL))) return -1;
        ID3D12GraphicsCommandList_Close(g_pnL);
    }
    ID3D12Device_Release(dv); g_pbShow = -1; InterlockedExchange(&g_pnDirty, 1); if (g_evLog) SetEvent(g_evLog); return 1;
}
static void pn_upload(void) { /* frame thread: copy a finished drawing into the swapchain */
    XF((XrHandle, const void *, uint32_t *), xrAcquireSwapchainImage); XF((XrHandle, const void *), xrWaitSwapchainImage); XF((XrHandle, const void *), xrReleaseSwapchainImage); int i, b = -1; uint32_t ix = 0;
    UINT64 done = ID3D12Fence_GetCompletedValue(g_pnF); for (i = 0; i < 3; i++) { if (g_pb[i].full == 2 && done >= g_pb[i].v) InterlockedExchange(&g_pb[i].full, 0); if (g_pb[i].full == 1) b = i; }
    if (b < 0 || !p_xrAcquireSwapchainImage || !p_xrWaitSwapchainImage || !p_xrReleaseSwapchainImage) return;
    struct { XrHead h; int64_t to; } wi = { { 56, NULL }, 100000000 }; if (p_xrAcquireSwapchainImage(g_pnSc, NULL, &ix) < 0) { g_pnState = -1; return; }
    if (p_xrWaitSwapchainImage(g_pnSc, &wi) != 0 || ix >= g_pnTexN) { g_pnState = -1; return; }
    ID3D12CommandAllocator_Reset(g_pb[b].a); ID3D12GraphicsCommandList_Reset(g_pnL, g_pb[b].a, NULL);
    D3D12_RESOURCE_BARRIER br = { .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, .Transition = { g_pnTex[ix], 0, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_DEST } };
    D3D12_TEXTURE_COPY_LOCATION dst = { .pResource = g_pnTex[ix], .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX }, src = { .pResource = g_pb[b].up, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT };
    src.PlacedFootprint.Footprint = (D3D12_SUBRESOURCE_FOOTPRINT){ DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, PW, PH, 1, PW * 4 };
    ID3D12GraphicsCommandList_ResourceBarrier(g_pnL, 1, &br); ID3D12GraphicsCommandList_CopyTextureRegion(g_pnL, &dst, 0, 0, 0, &src, NULL);
    br.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST; br.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET; ID3D12GraphicsCommandList_ResourceBarrier(g_pnL, 1, &br);
    if (SUCCEEDED(ID3D12GraphicsCommandList_Close(g_pnL))) { ID3D12CommandList *e = (ID3D12CommandList *)g_pnL; ID3D12CommandQueue_ExecuteCommandLists(g_queue, 1, &e); g_pb[b].v = ++g_pnV; ID3D12CommandQueue_Signal(g_queue, g_pnF, g_pnV); InterlockedExchange(&g_pb[b].full, 2); g_pbShow = b; }
    p_xrReleaseSwapchainImage(g_pnSc, NULL);
}
static void pn_place(const uint8_t *v) { /* 1.3 m in front of the head, a little lower and turned up towards the eyes */
    const float *a = (const float *)(v + 0x10), *b = (const float *)(v + 0x70), *p = (const float *)(v + 0x20), *q = (const float *)(v + 0x80); float io[4] = { -a[0], -a[1], -a[2], a[3] }, f[3] = { 0, 0, -1 }, w[3]; rot_inv(io, f, w); (void)b;
    float y = atan2f(-w[0], -w[2]) / 2, x = -0.12f; g_pnPose[0] = cosf(y) * sinf(x); g_pnPose[1] = sinf(y) * cosf(x); g_pnPose[2] = -sinf(y) * sinf(x); g_pnPose[3] = cosf(y) * cosf(x);
    g_pnPose[4] = (p[0] + q[0]) / 2 - sinf(2 * y) * 1.27f; g_pnPose[5] = (p[1] + q[1]) / 2 - 0.26f; g_pnPose[6] = (p[2] + q[2]) / 2 - cosf(2 * y) * 1.27f;
}
static void pn_follow(const uint8_t *v) { /* fixed to the head: its position and direction in this very frame */
    const float *a = (const float *)(v + 0x10), *b = (const float *)(v + 0x70), *p = (const float *)(v + 0x20), *q = (const float *)(v + 0x80); float o[4], f[3] = { 0, g_page == 0 && v2_four() ? -0.36f : -0.05f, -1.3f }, w[3]; int i; /* lower on the page Quad views, so that the lines around your gaze stay visible */
    float s = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0 ? -1.f : 1.f, n = 0; for (i = 0; i < 4; i++) { o[i] = a[i] + s * b[i]; n += o[i] * o[i]; } n = 1 / sqrtf(n); for (i = 0; i < 4; i++) o[i] *= n; /* between the two eyes */
    float io[4] = { -o[0], -o[1], -o[2], o[3] }; rot_inv(io, f, w); memcpy(g_pnPose, o, 16); for (i = 0; i < 3; i++) g_pnPose[4 + i] = (p[i] + q[i]) / 2 + w[i];
}
/* Adds rings and panel to the frame. Returns the changed frame info or the original one. */
static const void *ring_layers(XrHandle sess, const void *info, LONG ev) {
    static uint8_t c[0x28]; static XrQuad q[5]; static const void *ls[40]; const uint8_t *i = info, *pl = NULL; uint32_t n, k, cnt; int e;
    pn_input(ev); if (!i) return info;
    if (!g_hasPl) { /* create panel and rings in the menu, so that opening the panel does not cost frames in the car */
        static XrHandle ses; static LONG64 since; LONG64 t = now(); if (ses != sess) { ses = sess; since = t; }
        if (g_queue && g_menuUp && t - since > 3 * g_freq && !g_drive) {
            if (g_pnState == 0) { g_pnSess = sess; g_pnState = pn_create(sess); logf_("panel: %s", g_pnState > 0 ? "ready" : "NOT possible"); }
            else if (g_hdS[H_MODE] && (g_hd.sess != sess || !g_hd.st)) hud_ready(sess);
            else if (g_rState == 0 && g_fovOk) { g_rscSess = sess; g_rState = ring_create(sess); }
        }
    }
    int rings = ev >= 2 && (g_rings || (g_pn && g_page == 0)) && g_phase && g_fovOk && g_fovOn && g_rState >= 0, pan = g_pn && g_pnState >= 0, vm = g_vmOn && g_vm.st == 1 && ev >= 0 && g_vm.got && g_fn - g_vm.got < 3, hud = g_hdS[H_MODE] && g_queue; static XrQuad vq, hq; if (!rings && !pan && !vm && !hud) return info;
    if (rings) { if (g_rscSess != sess) { g_rscSess = sess; g_rState = 0; } if (!g_rState) g_rState = ring_create(sess); if (g_rState < 0) rings = 0; }
    if (pan) { if (g_pnSess != sess) { g_pnSess = sess; g_pnState = 0; } if (!g_pnState) { g_pnState = pn_create(sess); logf_("panel: %s", g_pnState > 0 ? "ready" : "NOT possible"); } if (g_pnState < 0) pan = 0; }
    const void *const *l = *(const void *const *const *)(i + 0x20); n = *(const uint32_t *)(i + 0x1C); if (!l || n > 30) return info;
    for (k = 0; k < n; k++) { ls[k] = l[k]; if (!pl && l[k] && *(const int *)l[k] == 35 && *(const uint32_t *)((const uint8_t *)l[k] + 0x20) == 2) pl = l[k]; }
    if (!pl) return info;
    cnt = n; if (vm && vm_draw(sess)) { vm_quad(&vq, *(const XrHandle *)(pl + 0x18)); ls[cnt++] = &vq; } if (hud && hud_quad(&hq, sess, *(const XrHandle *)(pl + 0x18))) ls[cnt++] = &hq;
    const uint8_t *v = *(const uint8_t *const *)(pl + 0x28);
    if (pan) { if (g_follow) pn_follow(v); else if (!g_pnPose[3]) pn_place(v); pn_upload(); }
    if (rings) for (e = 0; e < 2; e++, v += 0x60) {
        float d[3], o[4], w[3], a[4]; const float *p = (const float *)(v + 0x20); int fx = g_ring[e].fixed; memcpy(d, g_ring[e].d, sizeof d); memcpy(o, v + 0x10, sizeof o);
        if (d[2] > -0.1f) break;
        /* a = turn from straight ahead (0,0,-1) to d; both have length 1 */
        a[0] = d[1]; a[1] = -d[0]; a[2] = 0; a[3] = 1 - d[2]; float t = 1 / sqrtf(a[0] * a[0] + a[1] * a[1] + a[3] * a[3]); a[0] *= t; a[1] *= t; a[3] *= t;
        float io[4] = { -o[0], -o[1], -o[2], o[3] }; rot_inv(io, d, w);
        memset(&q[e], 0, sizeof q[e]); q[e].h.type = 36; q[e].flags = 2; q[e].space = *(const XrHandle *)(pl + 0x18); q[e].eye = e + 1; q[e].sc = g_rsc; q[e].off[0] = fx ? 3 * RS : RS; q[e].ext[0] = q[e].ext[1] = RS;
        q[e].q[0] = o[3] * a[0] + o[0] * a[3] + o[1] * a[2] - o[2] * a[1]; q[e].q[1] = o[3] * a[1] - o[0] * a[2] + o[1] * a[3] + o[2] * a[0];
        q[e].q[2] = o[3] * a[2] + o[0] * a[1] - o[1] * a[0] + o[2] * a[3]; q[e].q[3] = o[3] * a[3] - o[0] * a[0] - o[1] * a[1] - o[2] * a[2];
        q[e].p[0] = p[0] + 2 * w[0]; q[e].p[1] = p[1] + 2 * w[1]; q[e].p[2] = p[2] + 2 * w[2];
        q[e].size[0] = q[e].size[1] = 4 * 1.05f * tanf(g_fovA[fx ? 3 : 1] / 57.29578f);
        q[e + 2] = q[e]; q[e + 2].off[0] -= RS; q[e + 2].size[0] = q[e + 2].size[1] = 4 * 1.05f * tanf(g_fovA[fx ? 2 : 0] / 57.29578f); ls[cnt++] = &q[e]; ls[cnt++] = &q[e + 2];
    }
    if (pan && g_pbShow >= 0) {
        memset(&q[4], 0, sizeof q[4]); q[4].h.type = 36; q[4].flags = 2; q[4].space = *(const XrHandle *)(pl + 0x18); q[4].sc = g_pnSc; q[4].ext[0] = PW; q[4].ext[1] = PH;
        memcpy(q[4].q, g_pnPose, 16); memcpy(q[4].p, g_pnPose + 4, 12); q[4].size[0] = 0.8f; q[4].size[1] = 0.8f * PH / PW; ls[cnt++] = &q[4];
    }
    if (cnt == n) return info;
    memcpy(c, info, sizeof c); *(uint32_t *)(c + 0x1C) = cnt; *(const void ***)(c + 0x20) = ls; return c;
}
EXPORT XrResult xrCreateInstance(const void *info, XrHandle *inst) {
    XF((const void *, XrHandle *), xrCreateInstance); XF((const char *, uint32_t, uint32_t *, void *), xrEnumerateInstanceExtensionProperties);
    if (!p_xrCreateInstance) return -2;
    static const char want[] = "XR_EXT_eye_gaze_interaction"; g_gExt = 0; g_gSet = 0; g_gReady = 0;
    if (g_fov && info && p_xrEnumerateInstanceExtensionProperties) {
        typedef struct { XrHead h; char name[128]; uint32_t v; } Ext; uint32_t n = 0, i; int have = 0;
        if (p_xrEnumerateInstanceExtensionProperties(NULL, 0, &n, NULL) >= 0 && n && n < 1000) {
            Ext *x = calloc(n, sizeof *x); if (x) { for (i = 0; i < n; i++) x[i].h.type = 2;
                if (p_xrEnumerateInstanceExtensionProperties(NULL, n, &n, x) >= 0) for (i = 0; i < n; i++) if (!strcmp(x[i].name, want)) have = 1; free(x); }
        }
        logf_("eye tracking: OpenXR runtime %s it", have ? "supports" : "does NOT support");
        uint8_t c[0x148]; const char *nm[64]; uint32_t k = *(const uint32_t *)((const uint8_t *)info + 0x138);
        if (have && k < 63) {
            memcpy(c, info, sizeof c); const char *const *o = *(const char *const *const *)(c + 0x140); for (i = 0; i < k; i++) nm[i] = o[i];
            nm[k] = want; *(uint32_t *)(c + 0x138) = k + 1; *(const char ***)(c + 0x140) = nm;
            XrResult r = p_xrCreateInstance(c, inst); if (r >= 0) { g_gExt = 1; g_inst = *inst; return r; }
            logf_("eye tracking: extension refused (%d)", r);
        }
    }
    XrResult r = p_xrCreateInstance(info, inst); if (r >= 0 && inst) g_inst = *inst; return r;
}
EXPORT XrResult xrCreateSession(XrHandle inst, const void *info, XrHandle *sess) {
    XF((XrHandle, const void *, XrHandle *), xrCreateSession); if (!p_xrCreateSession) return -2;
    XrResult r = p_xrCreateSession(inst, info, sess);
    if (r >= 0 && g_fov && info && sess) {
        const XrHead *h = ((const XrHead *)info)->next; int i;
        for (i = 0; h && i < 16; i++, h = h->next) if (h->type == 1000028000) g_queue = *(ID3D12CommandQueue *const *)((const uint8_t *)h + 0x18); /* D3D12 binding: device, queue */
        gaze_setup(*sess, *(const uint64_t *)((const uint8_t *)info + 0x18));
    }
    return r;
}
EXPORT XrResult xrDestroySession(XrHandle sess) {
    XF((XrHandle), xrDestroySession); if (!p_xrDestroySession) return -2;
    if (v2_can) v2_free(1); if (g_monCan) mon_end();
    if (sess == g_vm.sess) { g_vm.sess = 0; g_vm.scSt = 0; }
    if (sess == g_hd.sess) { g_hd.sess = 0; g_hd.st = 0; }
    if (sess == g_pnSess) { g_pnSess = 0; g_pnState = 0; g_pn = 0; }
    if (sess == g_rscSess) { g_rscSess = 0; g_rState = 0; }
    if (sess == g_sess) { g_gReady = 0; g_gazeOk = 0; g_sess = 0; }
    return p_xrDestroySession(sess);
}

/* ---------- Streamline (only via the exe's GetProcAddress import) ----------
 * sl::ViewportHandle: 0x00 next, 0x08 type guid, 0x18 version, 0x20 uint32 id. */
typedef struct { uint8_t b[0x28]; } VP;
typedef int (*PFN_const)(const void *, const void *, const void *);
typedef int (*PFN_tag)(const void *, const void *, const void *, uint32_t, void *);
typedef int (*PFN_eval)(uint32_t, const void *, const void **, uint32_t, void *);
typedef int (*PFN_getf)(uint32_t, const char *, void **);
typedef int (*PFN_free)(uint32_t, const void *);
typedef int (*PFN_opt)(const void *, const void *);
static PFN_const o_const; static PFN_tag o_tag; static PFN_eval o_eval; static PFN_getf o_getf; static PFN_free o_free; static PFN_opt o_opt;
static uint8_t g_guid[16]; static volatile LONG g_haveGuid;

/* Without a running VR session nothing is remapped, so DLSS and frame generation on the monitor are untouched. */
static int vr_active(void) { LONG64 t = g_vrSeen; return t && now() - t < 3 * g_freq; }
static uint32_t eye(void) { LONG e = g_eye; return !vr_active() || e < 0 ? 0 : v2_active ? v2_id((uint32_t)e) : e > 3 ? 3 : (uint32_t)e; }
static const void *vp(const void *h, VP *t, uint32_t e) {
    if (!h || e == 0) return h;
    memcpy(t->b, h, sizeof t->b); *(uint32_t *)(t->b + 0x20) += e; return t;
}
static VP g_lastVp; static uint8_t g_lastOpt[0x58]; static volatile LONG g_optSet; /* bit per eye */
static const void *opt_preset(const void *o, uint8_t *c, uint32_t e) { /* options with the model from the settings */
    uint32_t p = (uint32_t)(v2_active && e < 2 ? v2outer : g_preset), i; if (!o || !p || !vr_active()) return o;
    memcpy(c, o, 0x58); for (i = 0; i < 6; i++) memcpy(c + 0x3c + 4 * i, &p, 4); if (v2_active && p == 6) c[0x54] = 1; return c; /* model F flashed without the exposure: let DLSS measure it */
}
static int h_opt(const void *h, const void *o) {
    if (h && !g_haveGuid) { memcpy(g_guid, (const uint8_t *)h + 8, 16); g_haveGuid = 1; }
    uint8_t c[0x58];
    if (o) {
        const uint32_t *u = o; static LONG once;
        if (!once++) logf_("DLSS options: struct v%u mode %u out %ux%u hdr %u autoexp %u presets %u %u %u %u %u %u", u[6], u[8], u[9], u[10],
                           ((const uint8_t *)o)[0x38], ((const uint8_t *)o)[0x54], u[15], u[16], u[17], u[18], u[19], u[20]);
    }
    VP t; int r = o_opt(vp(h, &t, eye()), opt_preset(o, c, eye()));
    if (h && o && r == 0) {
        memcpy(&g_lastVp, h, sizeof g_lastVp); memcpy(g_lastOpt, o, sizeof g_lastOpt); memset(g_lastOpt, 0, 8);
        InterlockedOr(&g_optSet, 1L << eye());
    }
    if (r) { static LONG n; if (n++ < 10) logf_("slDLSSSetOptions eye %u -> %d", eye(), r); }
    return r;
}
/* sl::DLSSOptimalSettings: 0x20 best width, height, 0x28 sharpness, 0x2c smallest width, height, 0x34 largest width, height. The game renders in the size it is told here
 * and derives everything else from it. Ultra quality = quality mode with a size between quality (67 %) and DLAA (100 %), which DLSS allows (dynamic resolution). */
static PFN_opt o_optimal;
static int h_optimal(const void *o, void *s) {
    int r = o_optimal(o, s); const uint32_t *u = o; uint32_t *q = (uint32_t *)((uint8_t *)s + 0x20);
    if (r == 0 && o && s && g_uq && !g_uqBad && vr_active() && u[8] == 3) {
        uint32_t w = u[9] * g_uqScale / 100 & ~3u, h = u[10] * g_uqScale / 100 & ~3u; static uint32_t lw, lh;
        int ok = w > q[0] && h > q[1] && w <= q[5] && h <= q[6];
        if (w != lw || h != lh) { lw = w; lh = h; logf_("DLSS ultra quality: %ux%u for %ux%u, recommended %ux%u, allowed %ux%u to %ux%u%s", w, h, u[9], u[10], q[0], q[1], q[3], q[4], q[5], q[6], ok ? "" : " - NOT possible"); }
        if (ok) { q[0] = w; q[1] = h; } else g_uqBad = 1;
    }
    return r;
}
static int h_const(const void *c, const void *f, const void *h) {
    VP t;
    if (c) { static float ls; static LONG n; const float *q = (const float *)((const uint8_t *)c + 0x168);
        if (q[0] != ls && q[0] > 0 && q[1] > 0) { ls = q[0]; if (n++ < 30) logf_("motion vectors scaled for %.0fx%.0f", 1 / q[0], 1 / q[1]); } }
    if (c && v2_active && vr_active() && !V2_KNOWN) v2_learn((int)g_eye, (const float *)((const uint8_t *)c + 0x20));
    if (c && eye() < 4) memcpy(g_proj[eye()], (const uint8_t *)c + 0x20, 64);
    if (c && v2_active && !eye()) v2_proj((const float *)((const uint8_t *)c + 0x20));
    if (c && g_fov && !v2_active && g_lastEv >= 2) side_learn(eye(), (const float *)((const uint8_t *)c + 0x20));
    return o_const(c, f, vp(h, &t, eye()));
}
/* Logs the size of the textures DLSS gets, whenever it changes.
 * sl::ResourceTag: 0x20 Resource*, 0x28 type, stride 0x40. sl::Resource: 0x28 native ID3D12Resource*. */
static void tagsizes(const uint8_t *g, uint32_t n) {
    static uint32_t last[4][5][2]; static LONG lines;
    static const char *const nm[5] = { "depth", "motion vectors", NULL, "colour in", "colour out" };
    uint32_t i, e = eye();
    if (!g || e > (v2_active ? 3u : 1u)) return;
    for (i = 0; i < n && i < 8; i++, g += 0x40) {
        uint32_t ty = *(const uint32_t *)(g + 0x28); const uint8_t *res = *(const uint8_t *const *)(g + 0x20);
        if (ty > 4 || !nm[ty] || !res) continue;
        void **obj = *(void ***)(res + 0x28); if (!obj) continue;
        uint64_t d[8] = { 0 };
        ((void *(*)(void *, void *))((void **)*obj)[10])(obj, d); /* ID3D12Resource::GetDesc */
        uint32_t w = (uint32_t)d[2], hh = (uint32_t)d[3];
        if (ty == 4) { g_outRes = (ID3D12Resource *)obj; g_outW = (int)w; g_outH = (int)hh; g_outSt = *(const uint32_t *)(res + 0x40); }
        if (ty == 0) { g_depRes = (ID3D12Resource *)obj; g_depSt = *(const uint32_t *)(res + 0x40); }
        if (ty == 0 && e < 2 && (LONG)e == v2aimE && v2_active) v2_depth_tag(res, w, hh);
        if (ty == 3 && v2_active) v2_clean_tag(e, res, w, hh);
        if (ty == 3 && vr_active()) { g_inW = (LONG)w; g_inH = (LONG)hh; }
        if (w == last[e][ty][0] && hh == last[e][ty][1]) continue;
        last[e][ty][0] = w; last[e][ty][1] = hh;
        if (lines++ < 60) logf_("texture eye %u %s: %ux%u", e, nm[ty], w, hh);
    }
}
static int h_tag(const void *f, const void *h, const void *g, uint32_t n, void *cmd) {
    tagsizes(g, n); VP t; return o_tag(f, vp(h, &t, eye()), g, n, cmd); }
static int h_eval(uint32_t feat, const void *f, const void **in, uint32_t n, void *cmd) {
    if (feat != 0 || !in || n == 0 || n > 8) return o_eval(feat, f, in, n, cmd);
    uint32_t e = eye(), i; const void *loc[8]; VP t[8];
    for (i = 0; i < n; i++)
        loc[i] = (in[i] && g_haveGuid && !memcmp((const uint8_t *)in[i] + 8, g_guid, 16)) ? vp(in[i], &t[i], e) : in[i];
    if (e && g_optSet && !(g_optSet & (1L << e))) { /* the game set its options before VR was running */
        VP o; uint8_t c[0x58]; int q = o_opt(vp(&g_lastVp, &o, e), opt_preset(g_lastOpt, c, e)); InterlockedOr(&g_optSet, 1L << e);
        logf_("options copied to eye %u -> %d", e, q);
    }
    if (e < (v2_active ? 4u : 2u) && (g_preNew & (1L << e)) && g_optSet) { /* another model was selected while the game is running */
        VP o; uint8_t c[0x58]; int q = o_opt(vp(&g_lastVp, &o, e), opt_preset(g_lastOpt, c, e)); InterlockedAnd(&g_preNew, ~(1L << e)); logf_("DLSS model %d for eye %u -> %d", v2_active && e < 2 ? (int)v2outer : g_preset, e, q);
    }
    int ts = g_fov && !v2_active && e < 2 && g_lastEv >= 2;
    if (ts) { EnterCriticalSection(&g_fcs); if (e == 0) eye_learn(t_z, 0); t_z = NULL; ts_mark(cmd, (int)e * 2); LeaveCriticalSection(&g_fcs); }
    if (v2_active) { v2_clean(e, cmd); v2_depth(e, cmd); } if (g_monCan) mon_depth(e, cmd, g_depRes, g_depSt);
    int r = o_eval(feat, f, loc, n, cmd);

    { static int bad_; if (r && g_uq && vr_active()) { if (++bad_ == 10) { g_uqBad = 1; logf_("DLSS ultra quality: refused (%d), back to quality", r); } } else bad_ = 0; }
    if (ts) { EnterCriticalSection(&g_fcs); ts_mark(cmd, (int)e * 2 + 1); LeaveCriticalSection(&g_fcs); }
    if (r == 0 && e < (v2_active ? 4u : 2u) && vr_active()) { static SRWLOCK k = SRWLOCK_INIT; AcquireSRWLockExclusive(&k); if (g_fov) eyes(cmd, (int)e); if (!v2_active) sharpen(cmd, (int)e); ReleaseSRWLockExclusive(&k); }
    g_outRes = NULL; g_depRes = NULL;
    if (e < 32) InterlockedOr(&g_usedIds, 1L << e);
    static LONG c; if (c < 6 || (r && c < 40)) { c++; logf_("slEvaluateFeature(DLSS) viewport %u -> %d", e, r); }
    if (vr_active()) InterlockedIncrement(&g_eye);
    return r;
}
static int h_free(uint32_t feat, const void *h) {
    int r = o_free(feat, h);
    if (feat == 0 && h) { VP t; uint32_t e; LONG u = InterlockedExchange(&g_usedIds, 0); g_optSet &= 1;
        for (e = 1; e < 32; e++) if (u & (1L << e)) o_free(feat, vp(h, &t, e)); }
    return r;
}
static int h_getf(uint32_t feat, const char *name, void **fn) {
    int r = o_getf(feat, name, fn);
    if (r == 0 && fn && *fn && name && !strcmp(name, "slDLSSSetOptions") && *fn != (void *)h_opt) {
        o_opt = (PFN_opt)*fn; *fn = (void *)h_opt; logf_("hooked slDLSSSetOptions");
    }
    if (r == 0 && fn && *fn && name && !strcmp(name, "slDLSSGetOptimalSettings") && *fn != (void *)h_optimal) { o_optimal = (PFN_opt)*fn; *fn = (void *)h_optimal; }
    return r;
}

static void v2_dead(void);
#include "qv/v2.h"
#include "car_code.h"
#include "mon_code.h"
#include "flat_code.h"
static FARPROC(WINAPI *o_gpa)(HMODULE, LPCSTR);
static FARPROC WINAPI h_gpa(HMODULE m, LPCSTR name) {
    FARPROC p = o_gpa(m, name);
    if (!p || !g_dlss || (uintptr_t)name < 0x10000 || name[0] != 's' || name[1] != 'l') return p;
    DWORD le = GetLastError();
#define H(n, o, h, T) if (!strcmp(name, n)) { o = (T)p; p = (FARPROC)h; logf_("hooked %s", n); }
    H("slSetConstants", o_const, h_const, PFN_const)
    else H("slSetTagForFrame", o_tag, h_tag, PFN_tag)
    else H("slEvaluateFeature", o_eval, h_eval, PFN_eval)
    else H("slGetFeatureFunction", o_getf, h_getf, PFN_getf)
    else H("slFreeResources", o_free, h_free, PFN_free)
    SetLastError(le);
    return p;
}

static int patch_iat(void) {
    uint8_t *b = (uint8_t *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS64 *nt = (void *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dd.VirtualAddress) return 0;
    IMAGE_IMPORT_DESCRIPTOR *d = (void *)(b + dd.VirtualAddress);
    for (; d->Name; d++) {
        if (!d->OriginalFirstThunk) continue;
        IMAGE_THUNK_DATA64 *n = (void *)(b + d->OriginalFirstThunk), *a = (void *)(b + d->FirstThunk);
        for (; n->u1.AddressOfData; n++, a++) {
            if (n->u1.Ordinal & IMAGE_ORDINAL_FLAG64) continue;
            if (strcmp((char *)((IMAGE_IMPORT_BY_NAME *)(b + n->u1.AddressOfData))->Name, "GetProcAddress")) continue;
            DWORD old;
            if (!VirtualProtect(&a->u1.Function, 8, PAGE_READWRITE, &old)) return 0;
            o_gpa = (void *)a->u1.Function; a->u1.Function = (ULONGLONG)(uintptr_t)h_gpa;
            VirtualProtect(&a->u1.Function, 8, old, &old);
            return 1;
        }
    }
    return 0;
}

/* The game keeps the size of its "Converted Motion Vector Target" from the 2D view when it switches
 * to VR. Skip the "nothing changed" branch so the size always follows the render resolution:
 *   cmp byte [r14+2C8h], r15b / je skip / mov eax,[r14+238h] / xor edx,edx   -> je becomes nops */
static int patch_mvec(void) {
    static const uint8_t a[] = { 0x45, 0x38, 0xBE, 0xC8, 0x02, 0, 0, 0x0F, 0x84 }, z[] = { 0x41, 0x8B, 0x86, 0x38, 0x02, 0, 0, 0x33, 0xD2 };
    uint8_t *b = (uint8_t *)GetModuleHandleW(NULL), *hit = NULL; int n = 0, i;
    IMAGE_NT_HEADERS64 *nt = (void *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, s++) {
        if (!(s->Characteristics & IMAGE_SCN_MEM_EXECUTE) || s->Misc.VirtualSize < 32) continue;
        uint8_t *p = b + s->VirtualAddress, *e = p + s->Misc.VirtualSize - 24;
        for (; p < e && (p = memchr(p, 0x45, e - p)); p++)
            if (!memcmp(p, a, sizeof a) && !memcmp(p + 13, z, sizeof z)) { hit = p; n++; }
    }
    if (n != 1) return -n - 1;
    DWORD old;
    if (!VirtualProtect(hit + 7, 6, PAGE_EXECUTE_READWRITE, &old)) return 0;
    memset(hit + 7, 0x90, 6);
    VirtualProtect(hit + 7, 6, old, &old); FlushInstructionCache(GetCurrentProcess(), hit + 7, 6);
    return 1;
}

/* Constructor of the game's OpenXR headset class: +0Dh = recentre x/z (on), +0Eh = recentre height (off).
 *   mov word [rcx+0Ch],100h / mov byte [rcx+0Eh],dl  ->  mov dword [rcx+0Ch],10100h / nop
 * (+0Fh is padding.) Runs before the game creates the object, as this DLL is a static import. */
static int patch_height(void) {
    static const uint8_t a[] = { 0x89,0x51,0x08, 0x66,0xC7,0x41,0x0C,0x00,0x01, 0x88,0x51,0x0E, 0x48,0x89,0x51,0x70 };
    static const uint8_t n9[] = { 0xC7,0x41,0x0C,0x00,0x01,0x01,0x00, 0x66,0x90 };
    uint8_t *b = (uint8_t *)GetModuleHandleW(NULL), *hit = NULL; int n = 0, i;
    IMAGE_NT_HEADERS64 *nt = (void *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, s++) {
        if (!(s->Characteristics & IMAGE_SCN_MEM_EXECUTE) || s->Misc.VirtualSize < 32) continue;
        uint8_t *p = b + s->VirtualAddress, *e = p + s->Misc.VirtualSize - sizeof a;
        for (; p < e && (p = memchr(p, 0x89, e - p)); p++)
            if (!memcmp(p, a, sizeof a)) { hit = p; n++; }
    }
    if (n != 1) return -n - 1;
    DWORD old;
    if (!VirtualProtect(hit + 3, sizeof n9, PAGE_EXECUTE_READWRITE, &old)) return 0;
    memcpy(hit + 3, n9, sizeof n9);
    VirtualProtect(hit + 3, sizeof n9, old, &old); FlushInstructionCache(GetCurrentProcess(), hit + 3, sizeof n9);
    return 1;
}
/* Only logs what the game recentres to. XrReferenceSpaceCreateInfo: 10h type (2 = LOCAL), 24h position */
typedef XrResult (*PFN_refs)(XrHandle, const void *, XrHandle *);
EXPORT XrResult xrCreateReferenceSpace(XrHandle s, const void *info, XrHandle *space) {
    static PFN_refs f; if (!f) f = (PFN_refs)orig("xrCreateReferenceSpace");
    if (!f) return -2;
    XrResult r = f(s, info, space);
    if (r >= 0 && info && space && *(const int32_t *)((const uint8_t *)info + 0x10) == 1) find_hmd(s, space);
    if (info && *(const int32_t *)((const uint8_t *)info + 0x10) == 2) {
        const float *p = (const float *)((const uint8_t *)info + 0x24); static LONG n;
        if ((p[0] || p[1] || p[2]) && n++ < 300) logf_("recentred: x %.2f  height %.2f  z %.2f m  direction %.0f deg -> %d", p[0], p[1], p[2], 114.59156 * atan2(p[-3], p[-1]), r);
    }
    return r;
}

/* Called every frame: void f(shaderManager, uint8 all, uint8 async). Starts rewriting the shader archive
 * after 60 s with more than 128 new shaders (or 10 min with any). The writer holds the lock that every
 * shader lookup needs. Skip the check while driving; the counters stay, so it is made up for in a menu. */
typedef void (*PFN_save)(void *, uint8_t, uint8_t);
static PFN_save o_save;
static void h_save(void *m, uint8_t all, uint8_t async) {
    if (vr_active() && g_drive) { static LONG n; if (!n++) logf_("FreezeFix: saving of shaders postponed"); return; }
    o_save(m, all, async);
}
/* ---- LightFix ----
 * The game divides the view into 32 x 32 x 16 cells and notes for each cell which lamps reach it. In VR it does this only once, for a view that covers both eyes, copies
 * the result to both eyes and looks it up there by the position in the picture. But the picture of an eye covers another part of the world (far to the outside, less to the
 * nose), so the cells do not match: the light of a lamp ends at a hard, stepped edge, left in the right eye and right in the left eye. With three monitors the game does
 * it properly, each view gets its own grid. Use that way here too: compute the grid of every view that has its own position, do not overwrite it with the shared one. */
static void (*o_lgCopy)(uint8_t *, uint8_t *); static struct { uint8_t *l; int own; } g_lgL[16];
static int64_t h_light(uint8_t *v) { /* v: data of one view; 1 = compute its own grid */
    uint8_t *base = *(uint8_t **)(v + 0x40), *view = *(uint8_t **)(v + 0x38), *own = *(uint8_t **)(v + 0x20), *all = *(uint8_t **)(v + 0x30); int two = own && all && own != all, r = base[0x411] || (two && g_lgOn), i;
    if (two && g_lgTest) { i = 0; while (i < 15 && g_lgL[i].l && g_lgL[i].l != own) i++; g_lgL[i].l = own; g_lgL[i].own = r; }
    static LONG n; if (r && n < (v2_four() ? 12 : 4)) { n++; const float *p = (const float *)(view + 0x80), *q = (const float *)(base + 0x80), *a = (const float *)(view + 0x394), *b = (const float *)(base + 0x394);
        logf_("LightFix: own light grid, projection %.3f %.3f %+.3f %+.3f instead of %.3f %.3f %+.3f %+.3f, %.0f mm beside the shared view", p[0], p[5], p[8], p[9], q[0], q[5], q[8], q[9], 1000 * sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]))); }
    return r;
}
static void h_lgCopy(uint8_t *own, uint8_t *all) { /* the shared grid would be copied over the own one */
    int i; if (!g_lgTest) return; /* always computed */
    for (i = 0; i < 16 && g_lgL[i].l; i++) if (g_lgL[i].l == own) { if (g_lgL[i].own) return; break; }
    o_lgCopy(own, all);
}
static int patch_lights(void) {
    static const uint8_t p1[] = { 0x48,0x89,0x4F,0x20, 0x80,0xB8,0x11,4,0,0,0, 0x0F,0x84 }, p2[] = { 0x80,0xB8,0x11,4,0,0,0, 0x75,0x3A, 0x48,0x8B,0x41,0x30, 0x48,0x85,0xC0, 0x74,0x31, 0x48,0x8D,0x59,0x20, 0x48,0x8B,0x49,0x20, 0x48,0x3B,0xC1, 0x74,0x28 },
        p3[] = { 0x80,0xB8,0x11,4,0,0,0, 0x75,0x10, 0x48,0x8B,0x43,0x30, 0x48,0x85,0xC0, 0x74,7, 0x48,0x3B,0xF0, 0x48,0x0F,0x45,0xF0 };
    uint8_t *a = code_find(p1, sizeof p1), *b = code_find(p2, sizeof p2), *c = code_find(p3, sizeof p3), *t; DWORD o1, o2; int32_t d; void *f;
    if (!a || !b || !c || memcmp(a + 17, "\x48\x8B\x57\x18\xE8", 5) || memcmp(b + 49, "\x48\x8B\x56\x30\x48\x8B\x0B\xE8", 8)) return 0;
    uint8_t z[] = { 0x48,0x89,0xF9, 0xFF,0x15,0x1F,0,0,0, 0x85,0xC0, 0x74,0x0E, 0x48,0x8B,0x4F,0x20, 0x48,0x8B,0x57,0x18, 0xFF,0x25,0x15,0,0,0, 0xFF,0x25,0x17,0,0,0 }; /* rcx = rdi; call; compute? rcx = its list, rdx = the lamps, back; else behind the part that computes */
    memcpy(&d, b + 57, 4); uint8_t *cp = b + 61 + d; static const uint8_t p4[] = { 0x48,0x89,0x5C,0x24,8, 0x48,0x89,0x74,0x24,0x10, 0x57, 0x48,0x83,0xEC,0x30, 0x48,0x8B,2, 0x48,0x8B,0xFA, 0x48,0x89,1 }; if (memcmp(cp, p4, sizeof p4)) return 0;
    t = VirtualAlloc(NULL, 128, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); if (!t) return 0;
    memcpy(t, z, sizeof z); d = 40 - 9; memcpy(t + 5, &d, 4); d = 48 - 27; memcpy(t + 23, &d, 4); d = 56 - 33; memcpy(t + 29, &d, 4);
    f = (void *)h_light; memcpy(t + 40, &f, 8); f = a + 21; memcpy(t + 48, &f, 8); memcpy(&d, a + 13, 4); f = a + 17 + d; memcpy(t + 56, &f, 8);
    memcpy(t + 64, p4, 15); memcpy(t + 79, "\xFF\x25\0\0\0\0", 6); f = cp + 15; memcpy(t + 85, &f, 8); *(void **)&o_lgCopy = t + 64; /* the copy function: its first 15 bytes, then the rest */
    if (!VirtualProtect(t, 128, PAGE_EXECUTE_READ, &o1) || !VirtualProtect(c + 21, 4, PAGE_EXECUTE_READWRITE, &o2)) return 0;
    int ok = jump_to(cp, (void *)h_lgCopy) && jump_to(a + 4, t); if (ok) memset(c + 21, 0x90, 4); /* the shared grid in the constants */
    VirtualProtect(c + 21, 4, o2, &o2); FlushInstructionCache(GetCurrentProcess(), c, 32); return ok;
}
/* ---- ShadowFix ----
 * In VR the second eye shares most render objects with the first one, so the game stores no picture size for it. In every frame it
 * takes that for a change of the size, throws away the shadow object of this eye (with two textures for cloud shadows) and creates
 * it again, almost 1 ms on the main thread. Keep the object as long as nothing has changed, as the game does for the first eye. */
static int g_shadow = 1; static void (*g_vwReset)(uint8_t *); static struct { uint8_t *v; uint64_t size, out; } g_vw[8];
static int64_t h_view(uint8_t *v, const uint8_t *bp, uint64_t size, uint64_t out) { /* the game wants to create the objects of a view again; 1 = keep them. bp: frame of the caller */
    int i; for (i = 0; i < 7 && g_vw[i].v && g_vw[i].v != v; i++) ;
    int same = g_vw[i].v == v && g_vw[i].size == size && g_vw[i].out == out; g_vw[i].v = v; g_vw[i].size = size; g_vw[i].out = out;
    if (!same || bp[0xB7] || v[0x180] || !*(void **)(v + 0xC8) || *(void **)(v + 0xC0) || *(void **)(v + 0xD8) || *(void **)(v + 0xE0)) return 0; /* own objects, or not created yet */
    if (*(void **)(v + 0x198) != *(void *const *)(bp - 0x59) || *(int *)(v + 0x194) != *(const int *)(bp + 0xA7)) return 0;
    static LONG once; if (!once++) logf_("ShadowFix: shadow objects of the second eye are kept");
    g_vwReset(v); return 1; /* the part of the reset that is still needed */
}
static int patch_shadow(void) {
    static const uint8_t p1[] = { 0x49,0x8B,0x85,0xC0,0,0,0, 0x48,0x89,0x45,0x97, 0x48,0x85,0xC0, 0x74,0x16,0x48,0x8B,0xC8,0xE8 }, p2[] = { 0xBA,0x70,0x43,0,0,0x48,0x8B,0x4D,0x97,0xE8 };
    static const uint8_t c1[] = { 0x0F,0xB6,0x85,0xB7,0,0,0, 0x41,0x38,0x85,0x80,1,0,0, 0x75,0x20, 0x48,0x8B,0x45,0xA7, 0x49,0x39,0x85,0x98,1,0,0, 0x75,0x13, 0x8B,0x85,0xA7,0,0,0, 0x41,0x39,0x85,0x94,1,0,0, 0x0F,0x84 };
    uint8_t *b = (uint8_t *)GetModuleHandleW(NULL), *hit = NULL, *q, *e, *t; DWORD old; int i; int32_t d; void *p;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew); IMAGE_SECTION_HEADER *sc = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, sc++) {
        if (!(sc->Characteristics & IMAGE_SCN_MEM_EXECUTE) || sc->Misc.VirtualSize < 2048) continue;
        for (q = b + sc->VirtualAddress + 0x100, e = b + sc->VirtualAddress + sc->Misc.VirtualSize - 0x300; q < e && (q = memchr(q, 0x49, e - q)); q++)
            if (!memcmp(q, p1, sizeof p1) && !memcmp(q + 24, p2, sizeof p2)) { if (hit) return 0; hit = q; }
    }
    if (!hit || memcmp(hit - 0x30, c1, sizeof c1) || memcmp(hit + 0x8E, "\xBA\xF8\x3A\0", 5) || memcmp(hit + 0x1E7, "\x49\x8B\xCD\xE8", 4)) return 0;
    memcpy(&d, hit + 0x1EB, 4); g_vwReset = (void (*)(uint8_t *))(hit + 0x1EF + d);
    uint8_t code[] = { 0x4C,0x89,0xE9, 0x48,0x89,0xEA, 0x49,0x89,0xD8, 0x49,0x89,0xF1, 0xFF,0x15,0x1C,0,0,0, 0x85,0xC0, 0x75,0x14, /* rcx r13, rdx rbp, r8 rbx, r9 rsi; call; keep? */
        0x49,0x8B,0x85,0xC0,0,0,0, 0x48,0x89,0x45,0x97, 0x48,0x85,0xC0, 0xFF,0x25,0x08,0,0,0, 0xFF,0x25,0x0A,0,0,0, 0,0,0,0 }; /* then the replaced code and back, or behind the part that destroys */
    t = VirtualAlloc(NULL, 128, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); if (!t) return 0;
    memcpy(t, code, 48); p = (void *)h_view; memcpy(t + 64, &p, 8); p = hit + 14; memcpy(t + 72, &p, 8); memcpy(&d, hit - 4, 4); p = hit + d; memcpy(t + 80, &p, 8);
    d = 64 - 18; memcpy(t + 14, &d, 4); d = 72 - 42; memcpy(t + 38, &d, 4); d = 80 - 48; memcpy(t + 44, &d, 4);
    if (!VirtualProtect(t, 128, PAGE_EXECUTE_READ, &old) || !VirtualProtect(hit, 14, PAGE_EXECUTE_READWRITE, &old)) return 0;
    hit[0] = 0xFF; hit[1] = 0x25; memset(hit + 2, 0, 4); memcpy(hit + 6, &t, 8); VirtualProtect(hit, 14, old, &old); FlushInstructionCache(GetCurrentProcess(), hit, 14); return 1;
}
/* ---- LimitFix ----
 * The game limits itself to 60 fps in the menu, too slow for every headset, and to the value of the settings while driving. In VR
 * the headset sets the pace (xrWaitFrame). Raise the limit to 240 fps while VR is running; lower limits than 60 are left alone. */
static int g_limit = 1; static void (*o_limit)(void *, void *, uint8_t, float);
static void h_limit(void *a, void *clock, uint8_t on, float fps) {
    if (on && fps >= 59 && fps < 240 && vr_active()) { static LONG once; if (!once++) logf_("LimitFix: %.0f fps limit raised, the headset sets the pace", fps); fps = 240; }
    o_limit(a, clock, on, fps);
}
static int patch_limit(void) {
    static const uint8_t p1[] = { 0x45,0x84,0xC0,0x0F,0x84 }, p2[] = { 0x53,0x48,0x81,0xEC,0x80,0,0,0, 0x80,0xB9,0x48,0x02,0,0,0, 0x0F,0x57,0xC0, 0x0F,0x29,0x7C,0x24,0x60, 0x48,0x8B,0xDA };
    uint8_t *b = (uint8_t *)GetModuleHandleW(NULL), *hit = NULL, *q, *e; DWORD old; int i; void **sl = NULL;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew); IMAGE_SECTION_HEADER *sc = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (!(sc[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) || sc[i].Misc.VirtualSize < 128) continue;
        for (q = b + sc[i].VirtualAddress, e = q + sc[i].Misc.VirtualSize - 64; q < e && (q = memchr(q, 0x45, e - q)); q++)
            if (!memcmp(q, p1, sizeof p1) && !memcmp(q + 9, p2, sizeof p2)) { if (hit) return 0; hit = q; }
    }
    if (!hit) return 0;
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++) { /* it is only called through a virtual function table */
        if (memcmp(sc[i].Name, ".rdata", 6)) continue;
        void **p = (void **)(b + sc[i].VirtualAddress), **z = p + sc[i].Misc.VirtualSize / 8;
        for (; p < z; p++) if (*p == (void *)hit) { if (sl) return 0; sl = p; }
    }
    if (!sl) return 0;
    o_limit = (void *)hit; if (!VirtualProtect(sl, 8, PAGE_READWRITE, &old)) return 0;
    *sl = (void *)h_limit; VirtualProtect(sl, 8, old, &old); return 1;
}
/* ---- PoolFix ----
 * The engine takes its render targets from a pool of memory blocks. If one single block had to be added in a frame, the
 * next frame throws the whole pool away (about 135 blocks) and builds it again, which takes 100 ms. When effects come and
 * go this repeats, in the worst case every other frame for seconds. The limit is raised from 0 to 32 new blocks per
 * frame; a few additional blocks are simply kept. The pool is still rebuilt when resolution or DLSS mode change. */
static int g_pool = 1;
static int patch_pool(void) {
    static const uint8_t p1[] = { 0x41,0x80,0xBF,0xA8,0,0,0,0,0x75 }, p2[] = { 0x41,0x83,0xBF,0x10,0x02,0,0,0,0x76 }, p3[] = { 0x49,0x8B,0xD6,0x49,0x8B,0xCF,0xE8 };
    uint8_t *b = (uint8_t *)GetModuleHandleW(NULL), *hit = NULL, *q, *e; DWORD old; int i;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew); IMAGE_SECTION_HEADER *sc = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, sc++) {
        if (!(sc->Characteristics & IMAGE_SCN_MEM_EXECUTE) || sc->Misc.VirtualSize < 64) continue;
        for (q = b + sc->VirtualAddress, e = q + sc->Misc.VirtualSize - 32; q < e; q++)
            if (*q == 0x41 && !memcmp(q, p1, 9) && !memcmp(q + 10, p2, 9) && !memcmp(q + 20, p3, 7)) { if (hit) return 0; hit = q + 17; }
    }
    if (!hit) return 0;
    if (!VirtualProtect(hit, 1, PAGE_EXECUTE_READWRITE, &old)) return 0;
    *hit = 32; VirtualProtect(hit, 1, old, &old); FlushInstructionCache(GetCurrentProcess(), hit, 1); return 1;
}
static int patch_freeze(void) {
    static const uint8_t a[] = { 0x40,0x53,0x55,0x56,0x48,0x83,0xEC,0x20,0x48,0x83,0x39,0x00,0x41,0x0F,0xB6,0xF0,0x0F,0xB6,0xEA,0x48,0x8B,0xD9,0x0F,0x84 };
    uint8_t *b = (uint8_t *)GetModuleHandleW(NULL), *hit = NULL; int n = 0, i;
    IMAGE_NT_HEADERS64 *nt = (void *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, s++) {
        if (!(s->Characteristics & IMAGE_SCN_MEM_EXECUTE) || s->Misc.VirtualSize < 32) continue;
        uint8_t *p = b + s->VirtualAddress, *e = p + s->Misc.VirtualSize - sizeof a;
        for (; p < e && (p = memchr(p, a[0], e - p)); p++)
            if (!memcmp(p, a, sizeof a)) { hit = p; n++; }
    }
    if (n != 1) return -n - 1;
    uint8_t *t = VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); DWORD old; void *q;
    if (!t) return 0;
    memcpy(t, hit, 16); t[16] = 0xFF; t[16 + 1] = 0x25; memset(t + 16 + 2, 0, 4); q = hit + 16; memcpy(t + 16 + 6, &q, 8);
    if (!VirtualProtect(t, 64, PAGE_EXECUTE_READ, &old)) return 0;
    o_save = (PFN_save)t;
    if (!VirtualProtect(hit, 16, PAGE_EXECUTE_READWRITE, &old)) return 0;
    hit[0] = 0xFF; hit[1] = 0x25; memset(hit + 2, 0, 4); q = (void *)h_save; memcpy(hit + 6, &q, 8); memset(hit + 14, 0x90, 16 - 14);
    VirtualProtect(hit, 16, old, &old); FlushInstructionCache(GetCurrentProcess(), hit, 16);
    return 1;
}

/* In VR the game shows its 16:9 menu centred in the monitor window (bars left and right on wider
 * windows) but maps the mouse over the whole window. Hook the function that turns window pixels into
 * 0..1 and undo the bars:  bool f(this, window, dx, dy, x, y, float *ox, float *oy)  (oy counts upwards) */
typedef uint8_t (*PFN_mouse)(void *, uint32_t, int, int, int, int, float *, float *);
static PFN_mouse o_mouse;
static uint8_t h_mouse(void *self, uint32_t win, int dx, int dy, int x, int y, float *ox, float *oy) {
    static float W, H; static LONG once;
    uint8_t ok = o_mouse(self, win, dx, dy, x, y, ox, oy);
    if (!ok || !ox || !oy || ((uint8_t *)self)[0x6a]) return ok;       /* 0x6a: relative mode */
    if (x > 0 && *ox > 0) W = x / *ox;
    if (y > 0 && *oy < 1) H = y / (1 - *oy);
    if (W < 1 || H < 1 || !vr_active()) return ok;
    float s = (16.0f / 9.0f) / (W / H);
    if (s >= 0.999f) return ok;
    float v = (*ox - (1 - s) * 0.5f) / s;
    *ox = v < 0 ? 0 : v > 1 ? 1 : v;
    if (!once++) logf_("MouseFix: window %.0fx%.0f, menu width %.1f %%", W, H, s * 100);
    return ok;
}
static int patch_mouse(void) {
    static const uint8_t a[] = { 0x48,0x89,0x5C,0x24,0x08, 0x48,0x89,0x74,0x24,0x10, 0x57, 0x48,0x83,0xEC,0x30,
                                 0x48,0x8B,0xD9, 0x41,0x8B,0xF9, 0x8B,0xCA, 0x41,0x8B,0xF0, 0xE8 }, z[] = { 0x80,0x7B,0x6A,0x00 };
    uint8_t *b = (uint8_t *)GetModuleHandleW(NULL), *hit = NULL; int n = 0, i;
    IMAGE_NT_HEADERS64 *nt = (void *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, s++) {
        if (!(s->Characteristics & IMAGE_SCN_MEM_EXECUTE) || s->Misc.VirtualSize < 128) continue;
        uint8_t *p = b + s->VirtualAddress, *e = p + s->Misc.VirtualSize - 80;
        for (; p < e && (p = memchr(p, 0x48, e - p)); p++)
            if (!memcmp(p, a, sizeof a) && !memcmp(p + 0x3a, z, sizeof z)) { hit = p; n++; }
    }
    if (n != 1) return -n - 1;
    uint8_t *t = VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); DWORD old; void *q;
    if (!t) return 0;
    memcpy(t, hit, 15); t[15] = 0xFF; t[16] = 0x25; memset(t + 17, 0, 4); q = hit + 15; memcpy(t + 21, &q, 8);
    if (!VirtualProtect(t, 64, PAGE_EXECUTE_READ, &old)) return 0;
    o_mouse = (PFN_mouse)t;
    if (!VirtualProtect(hit, 15, PAGE_EXECUTE_READWRITE, &old)) return 0;
    hit[0] = 0xFF; hit[1] = 0x25; memset(hit + 2, 0, 4); q = (void *)h_mouse; memcpy(hit + 6, &q, 8); hit[14] = 0x90;
    VirtualProtect(hit, 15, old, &old); FlushInstructionCache(GetCurrentProcess(), hit, 15);
    return 1;
}

/* ---- MenuFix ----
 * In VR the game draws its menu in 16:9, but the script that arranges it asks for the aspect ratio of the monitor window. On wider
 * monitors everything is squeezed. The game has a special case for three monitors at this place, but none for VR. */
static int g_menu = 1; static float (*o_aspect)(void); static uint8_t *(*g_hmdMgr)(void);
static float h_aspect(void) {
    float v = o_aspect(); const uint8_t *m = v > 1.7778f && g_hmdMgr ? g_hmdMgr() : NULL;
    if (!m || !m[0x49] || !*(void *const *)(m + 0x28)) return v; /* no headset in use */
    static LONG once; if (!once++) logf_("MenuFix: aspect ratio 1.78 instead of %.2f", v);
    return 16.0f / 9.0f;
}
static int patch_menu(void) {
    static const uint8_t z[] = { 0x48,0x8B,0xF8,0x48,0x85,0xC0,0x74,0x7E,0x48,0x8B,0x10,0x48,0x8B,0xC8,0x48,0x89,0x5C,0x24,0x40,0xFF,0x52,0x08,0x48,0x8B,0x17,0x48,0x8B,0xCF,0x8B,0xD8,0xFF,0x52,0x10,0x8B,0xF8,0xE8 };
    uint8_t *h = code_find(z, sizeof z), *t; int32_t d; DWORD old; void *p; if (!h) return 0;
    h -= 0x13; if (memcmp(h, "\x40\x57\x48\x83\xEC\x30\xE8", 7) || memcmp(h + 11, "\x48\x8B\xC8\xE8", 4) || memcmp(h + 0x3B, "\x41\xB8\1\0\0\0\x80\x78\x50", 9)) return 0;
    memcpy(&d, h + 0x37, 4); *(void **)&g_hmdMgr = h + 0x3B + d;
    uint8_t c[] = { 0x40,0x57,0x48,0x83,0xEC,0x30, 0xFF,0x15,0x14,0,0,0, 0x48,0x8B,0xC8, 0xFF,0x25,0x13,0,0,0 }; /* the first 14 bytes, the relative call through a pointer */
    t = VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); if (!t) return 0;
    memcpy(t, c, sizeof c); memcpy(&d, h + 7, 4); p = h + 11 + d; memcpy(t + 32, &p, 8); p = h + 14; memcpy(t + 40, &p, 8);
    if (!VirtualProtect(t, 64, PAGE_EXECUTE_READ, &old)) return 0;
    *(void **)&o_aspect = t; return jump_to(h, (void *)h_aspect);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) {
    (void)r;
    if (why == DLL_PROCESS_DETACH) { if (TryEnterCriticalSection(&g_cs)) { LeaveCriticalSection(&g_cs); log_flush(); } }
    if (why == DLL_PROCESS_ATTACH) {
        g_self = h; DisableThreadLibraryCalls(h); InitializeCriticalSection(&g_cs); InitializeCriticalSection(&g_fcs);
        LARGE_INTEGER f; QueryPerformanceFrequency(&f); g_freq = f.QuadPart;
        GetModuleFileNameW(h, g_dir, MAX_PATH);
        wchar_t *s = wcsrchr(g_dir, L'\\'); if (s) s[1] = 0;
        wchar_t p[MAX_PATH + 40];
        swprintf(p, MAX_PATH + 40, L"%lspmr_vr_fix.ini", g_dir);
        g_srgb = GetPrivateProfileIntW(L"Fix", L"SrgbFix", 1, p);
        g_dlss = GetPrivateProfileIntW(L"Fix", L"DlssPerEye", 1, p);
        g_preset = GetPrivateProfileIntW(L"Fix", L"DlssPreset", 0, p); if (g_preset < 0 || g_preset > 15) g_preset = 0;
        g_height = GetPrivateProfileIntW(L"Fix", L"HeightFix", 1, p);
        g_freeze = GetPrivateProfileIntW(L"Fix", L"FreezeFix", 1, p);
        g_pool = GetPrivateProfileIntW(L"Fix", L"PoolFix", 1, p);
        g_limit = GetPrivateProfileIntW(L"Fix", L"LimitFix", 1, p);
        g_shadow = GetPrivateProfileIntW(L"Fix", L"ShadowFix", 1, p);
        g_lights = GetPrivateProfileIntW(L"Fix", L"LightFix", 1, p);
        g_pump = GetPrivateProfileIntW(L"Fix", L"PumpFix", 1, p); 
        g_yaw = GetPrivateProfileIntW(L"Fix", L"CenterFix", 1, p);
        g_tilt = GetPrivateProfileIntW(L"Fix", L"TiltReset", 0, p);
        g_center = GetPrivateProfileIntW(L"Fix", L"AutoCenter", 1, p);
        g_reFix = GetPrivateProfileIntW(L"Fix", L"RecenterFix", 1, p);
        g_mvec = GetPrivateProfileIntW(L"Fix", L"MvecFix", 1, p);
        g_mouse = GetPrivateProfileIntW(L"Fix", L"MouseFix", 1, p);
        g_fov = GetPrivateProfileIntW(L"Fix", L"FoveatedMenu", 1, p); /* 0 = nothing of this part is installed */
        g_fovOn = g_fovCfg = GetPrivateProfileIntW(L"Fix", L"Foveated", 0, p) != 0;
        g_fovEye = GetPrivateProfileIntW(L"Fix", L"FoveatedEyeTracking", 1, p);
        g_fovDiag = GetPrivateProfileIntW(L"Fix", L"FoveatedDiag", 0, p); wcscpy(g_ini, p); ini_zones();
        g_dlss_mode = GetPrivateProfileIntW(L"Fix", L"Dlss", 0, p); if (g_dlss_mode < 0 || g_dlss_mode >= DL_N) g_dlss_mode = 0;
        v2_live(); v2keepDl = g_dlss_mode; v2keepPre = g_preset; if (v2s.on && g_fov && g_dlss) { v2_active = 1; g_fovOn = 0; g_dlss_mode = DL_OFF; g_preset = v2s.in; } /* DLSS is switched on in the car */
        swprintf(p, MAX_PATH + 40, L"%lspmr_vr_fix.log", g_dir);
        g_log = _wfopen(p, L"w"); key_read(g_ini);
        int ok = g_dlss ? patch_iat() : 0;
        int mv = g_mvec ? patch_mvec() : 0;
        { int hf = g_height ? patch_height() : 0;
          if (g_height && hf != 1) bad("HeightFix");
          logf_("HeightFix: %s", !g_height ? "off" : hf == 1 ? "active" : "NOT applied (code not found, different game version?)"); }
        { int ff = g_freeze ? patch_freeze() : 0;
          if (g_freeze && ff != 1) bad("FreezeFix");
          logf_("FreezeFix: %s", !g_freeze ? "off" : ff == 1 ? "active" : "NOT applied (code not found, different game version?)"); }
        if (g_fov) { g_texOk = patch_tex(); if (!g_texOk) bad("Texture detail"); logf_("Texture detail: %s", g_texOk ? "available" : "NOT available"); }
        if (g_fov) { g_evOk = patch_exposure(); if (!g_evOk) bad("Light adaptation"); logf_("Light adaptation: %s", g_evOk ? "available" : "NOT available"); }
        { g_menu = GetPrivateProfileIntW(L"Fix", L"MenuFix", 1, g_ini); int mf = g_menu ? patch_menu() : 0; if (g_menu && !mf) bad("MenuFix");
          logf_("MenuFix: %s", !g_menu ? "off" : mf ? "active" : "NOT applied (code not found, different game version?)"); }
        { int lf = g_limit ? patch_limit() : 0; if (g_limit && !lf) bad("LimitFix");
          logf_("LimitFix: %s", !g_limit ? "off" : lf ? "active" : "NOT applied (code not found, different game version?)"); }
        { int sf = g_shadow ? patch_shadow() : 0; if (g_shadow && !sf) bad("ShadowFix");
          logf_("ShadowFix: %s", !g_shadow ? "off" : sf ? "active" : "NOT applied (code not found, different game version?)"); }
        { int lf = g_lgOk = g_lights ? patch_lights() : 0; g_lgTest = GetPrivateProfileIntW(L"Fix", L"LightTest", 0, g_ini); if (g_lgTest < 0 || g_lgTest > 20) g_lgTest = 0; if (g_lights && !lf) bad("LightFix");
          logf_("LightFix: %s", !g_lights ? "off" : lf ? "active" : "NOT applied (code not found, different game version?)"); }
        if (g_fov) { g_mirOk = patch_mirrors(); if (!g_mirOk) bad("Mirrors"); logf_("Mirrors: %s", g_mirOk ? "adjustable" : "NOT adjustable (code not found, different game version?)"); g_mirSwOk = patch_mirror_switch(); logf_("Mirrors: switch %s, set to %d", g_mirSwOk ? "available" : "NOT available", g_mirMode); if (g_mirOk && !patch_car()) logf_("Mirrors: the car is NOT known, saved by the shape of the mirror only"); }
        { int pf = g_pool ? patch_pool() : 0; if (g_pool && !pf) bad("PoolFix");
          logf_("PoolFix: %s", !g_pool ? "off" : pf ? "active" : "NOT applied (code not found, different game version?)"); }
        { int pf = g_pump ? patch_import("USER32.dll", "PeekMessageW", (void *)h_peek, (void **)&o_peek) : 0;
          if (g_pump && !pf) bad("PumpFix");
          logf_("PumpFix: %s", !g_pump ? "off" : pf ? "active" : "NOT applied (function not found, different game version?)"); }
        if (g_mvec && mv != 1) bad("MvecFix");
        logf_("MvecFix: %s", !g_mvec ? "off" : mv == 1 ? "active" : "NOT applied (code not found, different game version?)");
        int mo = g_mouse ? patch_mouse() : 0;
        if (g_mouse && mo != 1) bad("MouseFix");
        logf_("MouseFix: %s", !g_mouse ? "off" : mo == 1 ? "active" : "NOT applied (code not found, different game version?)");
        g_dlOk = find_dlss(); if (!g_dlOk) bad("DLSS mode"); logf_("DLSS mode: %s, set to %d", g_dlOk ? "available" : "NOT available (code not found, different game version?)", g_dlss_mode);
        { int fv = g_fov ? patch_fov() : 0; if (g_fov && fv != 1) bad("Foveated rendering"); g_fovOk = fv == 1;
          logf_("Foveated: %s", fv == 1 ? g_fovOn ? "switched on" : "switched off, Ctrl and the panel key open the settings while driving" : fv ? "NOT applied (code not found, different game version?)" : "off"); }
        if (g_fov) { g_carOk = patch_cars(); logf_("Cars: limit %s, set to %d and %d (%d = all)", g_carOk ? "available" : "NOT available (code not found, different game version?)", g_carMax[0], g_carMax[1], CARALL); } /* before the quad views: both use the same place in the game */
        if (g_fov) { g_monOk = patch_monitor(); g_monCan = mon_hook(); logf_("Monitor: %s, own picture %s, fill %d, both eyes %d, distance %d, calm %d, part %d, sharp %d", g_monOk ? "available" : "NOT available (code not found, different game version?)", g_monCan ? "available" : "NOT available", g_monS[0], g_monS[1], g_monS[2], g_monS[3], g_monS[4], g_monS[5]); }
        if (v2_active) { if (g_fovOk && g_dlOk && ok && v2_init()) { v2_can = 1; logf_("Quad views: active, sharp part %d x %d %%", v2s.fw, v2s.fh); }
            else { v2_active = 0; v2_bad = 1; bad("Quad views"); logf_("Quad views: NOT possible, different game version?"); g_fovOn = GetPrivateProfileIntW(L"Fix", L"Foveated", 0, g_ini) != 0; g_dlss_mode = GetPrivateProfileIntW(L"Fix", L"Dlss", 0, g_ini); if (g_dlss_mode < 0 || g_dlss_mode >= DL_N) g_dlss_mode = 0; g_preset = GetPrivateProfileIntW(L"Fix", L"DlssPreset", 0, g_ini); if (g_preset < 0 || g_preset > 15) g_preset = 0; } }
        else { v2_can = g_fov && g_dlss && g_fovOk && g_dlOk && ok && v2_patch((uint8_t *)GetModuleHandleW(NULL), 0); if (!v2_can) v2_bad = 1; logf_("Quad views: off%s", v2_can ? "" : ", not possible here"); } /* nothing is changed in the game before they are switched on */
        if (g_fov) { g_vmOk = patch_vmirror(); logf_("Virtual mirror: %s, set to %d", g_vmOk ? "available" : "NOT available (code not found, different game version?)", g_vmOn); }
        logf_("PMR VR Fix 1.8 | SrgbFix=%d DlssPerEye=%d DlssPreset=%d (GetProcAddress hook %s)", g_srgb, g_dlss, g_preset, ok ? "ok" : "off");
    }
    return TRUE;
}
