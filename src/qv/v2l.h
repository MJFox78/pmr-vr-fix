/* ---------- Taking over the size, and quad views on or off, while the game is running ----------
 * The game asks for the size of the pictures anew for every frame and adjusts everything behind it, DLSS included. So it is enough to give the display object other pictures for the
 * eyes, made with the class of the game, exactly as it does at the start (141253E90). This happens in xrWaitFrame: the frame before is handed in, nothing of the next one has begun.
 * New pictures first, then the exchange: if something goes wrong the old ones simply stay. The old ones are given back a few frames later, when nobody uses them any more. */
#define V2_SCVT 0x2522818u
static struct { void *o; LONG fn; } v2old[16]; static struct { IUnknown *r; LONG fn; } v2oldR[32];
static void v2_report(void); static uint32_t v2rec[2][2]; /* what the headset software recommends for each eye */ static int v2keepDl, v2keepPre; static volatile LONG v2later; /* the DLSS mode comes back in so many frames */
static void v2_kill(void *s) { V2M(s, 0, void *(*)(void *, uint32_t))(s, 1); }
static void v2_retire(void *s) { int i, k = 0; if (!s) return; for (i = 0; i < 16; i++) { if (!v2old[i].o) { k = i; break; } if (v2old[i].fn - v2old[k].fn < 0) k = i; } if (v2old[k].o) v2_kill(v2old[k].o); v2old[k].o = s; v2old[k].fn = g_fn; }
static void v2_retireR(void *r) { int i; if (!r) return; for (i = 0; i < 32; i++) if (!v2oldR[i].r) { v2oldR[i].r = r; v2oldR[i].fn = g_fn; return; } } /* no place: rather keep it than take it away from the graphics card */
static void v2_sweep(int all) {
    int i; for (i = 0; i < 16; i++) if (v2old[i].o && (all || g_fn - v2old[i].fn > 12)) { void *s = v2old[i].o; v2old[i].o = NULL; v2_kill(s); }
    for (i = 0; i < 32; i++) if (v2oldR[i].r && g_fn - v2oldR[i].fn > 12) { IUnknown *r = v2oldR[i].r; v2oldR[i].r = NULL; IUnknown_Release(r); }
}
static uint32_t v2_pc(uint32_t v, int p) { return p == 100 ? v : (v * p + 50) / 100; }
static uint32_t v2_px4(uint32_t v, float s) { uint32_t r = ((uint32_t)ceilf(v * s) + 3) & ~3u; return r < 4 ? 4 : r; } /* as in the game */
static int v2_resize(uint8_t *base, uint8_t *o, int fw, int fh) {
    uint8_t *x = *(uint8_t **)(o + 0x10), *c = x ? *(uint8_t **)(x + 0xB0) : NULL, *z = x ? *(uint8_t **)(x + 0xB8) : NULL; void *n[2] = { NULL, NULL }, *e; uint32_t w[2], h[2]; int i, k; static const char *const nm[2] = { "OpenXR_Eye_0", "OpenXR_Eye_1" };
    if (!c || z - c < 0x50 || *(int *)c != 41 || *(int *)(c + 0x28) != 41 || !v2rec[0][0] || !v2rec[1][0]) { logf_("V2: sizes of the headset are not known"); return 0; }
    for (i = 0; i < 2; i++) {
        XrHandle hd; e = *(void **)(o + 0xF0 + 8 * i); if (!e || *(uint8_t **)e != base + V2_SCVT) break; hd = V2M(e, 0x28, XrHandle (*)(void *))(e);
        for (k = 0; k < v2nfmt; k++) if (v2fmt[k].sc == hd) break;
        if (k == v2nfmt) break;
        w[i] = v2_px4(v2_pc(v2rec[i][0], fw), *(float *)(o + 0x34)); h[i] = v2_px4(v2_pc(v2rec[i][1], fh), *(float *)(o + 0x34));
        int64_t f = v2fmt[k].fmt; uint32_t sm = v2fmt[k].samples; if (!(n[i] = ((void *(*)(size_t))(base + 0x1B124D4))(0x68))) break;
        ((void *(*)(void *, void *))(base + 0x1345520))(n[i], *(void **)((uint8_t *)e + 8));
        if (!V2M(n[i], 8, V2Fcreate)(n[i], *(XrHandle *)(x + 0x80), f, w[i], h[i], sm, nm[i])) break;
    }
    if (i < 2) { for (i = 0; i < 2; i++) if (n[i]) v2_kill(n[i]); logf_("V2: new pictures could not be made, everything stays as it was"); return 0; }
    for (i = 0; i < 2; i++) { v2_retire(*(void **)(o + 0xF0 + 8 * i)); *(void **)(o + 0xF0 + 8 * i) = n[i]; *(uint32_t *)(c + 0x28 * i + 0x10) = v2_pc(v2rec[i][0], fw); *(uint32_t *)(c + 0x28 * i + 0x18) = v2_pc(v2rec[i][1], fh); }
    logf_("V2: pictures of the eyes now %ux%u", w[0], h[0]); return 1;
}
static void v2_off(void) { /* everything the measuring plan switched on, back to what the game does */
    InterlockedExchange(&v2vrs, 0); InterlockedExchange(&v2lut, 0); InterlockedExchange(&v2pre, 0); InterlockedExchange(&v2lod, 0); InterlockedExchange(&v2far, 100); InterlockedExchange(&v2round, 0); InterlockedExchange(&v2hidden, 0);
    InterlockedExchange(&v2dLod, 100); InterlockedExchange(&v2dView, 100); InterlockedExchange(&v2cull, 0); InterlockedExchange(&v2small, 0); InterlockedExchange(&v2clean, 0);
}
static void v2_drop(void) { /* pictures of my own in the old size */
    int i; for (i = 0; i < 8; i++) if (F3.t[i].t) { v2_retireR(F3.t[i].t); F3.t[i].t = NULL; }
    if (I5.st > 0) { for (i = 0; i < 3; i++) { v2_retireR(I5.t[i]); I5.t[i] = NULL; } v2_retireR(I5.al); v2_retireR(I5.cl); I5.al = NULL; I5.cl = NULL; I5.st = 0; I5.redo = 0; }
}
static void v2_tick(void *st) { /* xrWaitFrame: st lies in the display object at 48h */
    static int a = -1, b, c; static LONG64 t0; int on = v2s.on && !v2_bad, fw = v2s.fw, fh = v2s.fh; LONG64 t; uint8_t *o, *base;
    if (!v2_can) return;
    v2_sweep(0);
    if (v2later && !--v2later) { g_dlss_mode = v2keepDl; g_dlWait = 0; }
    if (on == v2_active && (!on || (fw == V.fw && fh == V.fh))) { a = -1; return; }
    t = now(); if (a != on || b != fw || c != fh) { a = on; b = fw; c = fh; t0 = t; return; } /* wait until the user has finished choosing */
    if (t - t0 < g_freq * 9 / 10) return;
    a = -1; o = (uint8_t *)st - 0x48; base = (uint8_t *)GetModuleHandleW(NULL);
    if (*(uint8_t **)o != base + V2_VT || o[0x3C] || !*(void **)(o + 0xF0) || !*(void **)(o + 0xF8)) return; /* no picture for the headset at the moment */
    if (on && !V.ok && !v2_init()) { v2_bad = 1; v2s.on = 0; logf_("Quad views: NOT possible, different game version?"); return; }
    if (!v2_resize(base, o, on ? fw : 100, on ? fh : 100)) { v2s.on = v2_active; if (v2_active) { v2s.fw = V.fw; v2s.fh = V.fh; } return; }
    int was = v2_active; if (V.tEnter && v2s.meas) v2_report(); v2_free(0); v2_drop(); v2mirN = v2mirS = 0;
    V.want = V.dead = V.acq = 0; V.phase = -1; V.tEnter = V.last = 0; V.stereo = g_hasPl > 0; V.t0 = t - 3 * g_freq; /* the same way as at the start: two pictures without DLSS, shortly after that four with it */
    if (!was) { if (!v2later) v2keepDl = g_dlss_mode; v2keepPre = g_preset; }
        if (on) { V.fw = fw; V.fh = fh; g_fovOn = 0; g_fovTest = 0; v2_active = 1; v2later = 0; g_preset = v2s.in; g_dlss_mode = DL_OFF; } /* in this order: the other thread must not save these two as the choice of the user */
    else { v2_off(); V.stereo = 0; v2later = 8; g_preset = v2keepPre; g_dlss_mode = DL_OFF; v2_active = 0; g_fovOn = g_fovCfg; }
    g_dlWait = 0;
    InterlockedExchange(&g_pnDirty, 1);
    logf_(on ? was ? "Quad views: sharp part now %d x %d %%" : "Quad views: switched on, sharp part %d x %d %%" : "Quad views: switched off", fw, fh);
}
