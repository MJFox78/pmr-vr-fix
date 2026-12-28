/* ---- How many cars are drawn ----
 * The game has no such setting. Every object knows what it belongs to (+238h: "non_player_vehicle", "non_player_driver", ...) and every view what it is for (+488h: "mainView",
 * "rearViewMirror", "shadow", ...); the game uses that for the level of detail. In the loop that hands the objects to a view, leave out the parts of the cars that are too far down
 * the list, sorted by distance. The sounds, the physics and everything the drivers do stay as they are. */
#define CARN 240
enum { CK_NONE, CK_MAIN, CK_MIRROR, CK_REST };
static const uint8_t *g_carLod; static float g_carCam[3]; static volatile LONG g_carCamFn; static volatile LONG g_carOn;
static struct { void *volatile root; float d[3]; volatile LONG pos, seen[2]; volatile uint8_t hide[2], drv; short mate; void *mateR; } g_car_[CARN]; /* the driver hangs in a branch of its own: mate = 1 + number of the car he sits in */ static float g_carCut[2] = { 1e9f, 1e9f };
static volatile LONG64 g_carMap[16384]; /* object -> car: number of the car, time and address in one value, so no lock is needed */
static uint32_t g_carTy, g_carKind, g_carDrv = 99, g_carDef = 99; static volatile LONG g_carAsk, g_carCnt[4], g_carCut_[4]; /* bit per class: opponent; two bits per kind of view */
static void car_ini(void) { int i, v; for (i = 0; i < 2; i++) { v = (int)GetPrivateProfileIntW(L"Fix", i ? L"CarsInMirrors" : L"CarsInView", 0, g_ini); g_carMax[i] = v < 1 || v >= CARALL ? CARALL : v; } }
static void car_names(void) { /* the numbers depend on the order in which the game registers the names */
    uint32_t i, n = *(const uint32_t *)(g_carLod + 8), k = *(const uint32_t *)(g_carLod + 12), ty = 0, vk = 0; static LONG said;
    for (i = 0; i < n && i < 32; i++) { const uint8_t *s = g_carLod + 0x18 + 0x20 * i; const char *c = *(const uint64_t *)(s + 0x18) > 15 ? *(const char *const *)s : (const char *)s; if (!strcmp(c, "non_player_vehicle") || !strcmp(c, "non_player_driver")) ty |= 1u << i; if (!strcmp(c, "non_player_driver")) g_carDrv = i; if (!strcmp(c, "default")) g_carDef = i; }
    for (i = 0; i < k && i < 8; i++) { const uint8_t *s = g_carLod + 0x418 + 0x20 * i; const char *c = *(const uint64_t *)(s + 0x18) > 15 ? *(const char *const *)s : (const char *)s; vk |= (uint32_t)(!strcmp(c, "mainView") ? CK_MAIN : !strcmp(c, "rearViewMirror") || !strcmp(c, "standardReflection") ? CK_MIRROR : CK_REST) << 2 * i; }
    if ((ty != g_carTy || vk != g_carKind) && said++ < 4) logf_("Cars: %u classes, opponents %x, %u kinds of views %x", n, ty, k, vk);
    g_carTy = ty; g_carKind = vk;
}
static void *car_root(uint8_t *o) { /* the highest object that still has the place of the car. Groups that only hold cars together lie at 0, 0, 0 */
    const float *c = (const float *)(o + 0x24C); uint8_t *p = *(uint8_t **)(o + 0x28), *r = NULL; int i; for (i = 1; p && i < 24; i++, p = *(uint8_t **)(p + 0x28)) {
        const float *w = (const float *)(p + 0xE8); float x = w[0] - c[0], y = w[1] - c[1], z = w[2] - c[2]; if ((w[0] || w[1] || w[2]) && x * x + y * y + z * z < 49) r = p; } return r;
}
static struct { void *volatile s; volatile LONG fn; volatile uint32_t k; } g_carSc[64]; static volatile LONG g_carAo[3];
static uint32_t car_kind(uint8_t *s, uint8_t *q) { /* what the view is for. The drawn view (q +68h) belongs to one that selects the objects (+70h), and that one knows */
    static __thread uint8_t *ls; static __thread LONG lf; static __thread uint32_t lk; int i; void *w; uint8_t *p = *(uint8_t **)(q + 0x70); if (s == ls && lf == g_fn) return lk;
    uint32_t k = *(uint32_t *)((p ? p : s) + 0x488); k = k < 8 ? g_carKind >> 2 * k & 3 : 0; ls = s; lf = g_fn; lk = k;
    for (i = 0; i < 64; i++) { w = g_carSc[i].s; if (w == s || (!w && ((w = InterlockedCompareExchangePointer(&g_carSc[i].s, s, NULL)) == NULL || w == s))) { g_carSc[i].k = k; g_carSc[i].fn = lf; break; } } return k;
}
static int car_gone(int c, uint32_t k) { /* 1 = not drawn in this kind of view */
    const LONG f = g_fn; int x, y, a, b; if (g_car_[c].mate && g_car_[g_car_[c].mate - 1].root == g_car_[c].mateR) c = g_car_[c].mate - 1; a = g_car_[c].hide[0]; b = g_car_[c].hide[1]; if (k != CK_REST) return k == CK_MAIN ? a : b;
    x = f - g_car_[c].seen[0] < 120; y = f - g_car_[c].seen[1] < 120; return (a || !x) && (b || !y) && (a || b); /* shadows and reflections: as long as the car is visible somewhere */
}
static uint32_t car_ao(uint8_t *n, uint8_t *s) { /* the dark spot on the ground below a car is drawn separately, from a list of its own. Returns what the game would have read: bit 0 = visible */
    uint32_t v = *(uint32_t *)(n + 0x48) >> 1, k = CK_REST; int i, j, c = -1; uint8_t *p = n; LONG f = g_fn; if (!g_carOn || !(v & 1)) return v;
    for (i = 0; i < 64 && g_carSc[i].s; i++) if (g_carSc[i].s == s) { if (f - g_carSc[i].fn < 4) k = g_carSc[i].k; break; } if (!k) return v;
    for (j = 0; p && c < 0 && j < 16; j++, p = *(uint8_t **)(p + 0x28)) for (i = 0; i < CARN; i++) if (g_car_[i].root == p) { c = i; break; }
    if (c < 0) { const float *w = (const float *)(n + 0xE8); float m = 2.5f * 2.5f; for (i = 0; i < CARN; i++) if (g_car_[i].root && f - g_car_[i].pos < 3) { float x = w[0] - g_carCam[0] - g_car_[i].d[0], y = w[1] - g_carCam[1] - g_car_[i].d[1], z = w[2] - g_carCam[2] - g_car_[i].d[2], e = x * x + y * y + z * z; if (e < m) { m = e; c = i; } } }
    InterlockedIncrement(&g_carAo[0]); if (c < 0) { InterlockedIncrement(&g_carAo[1]); return v; } if (!car_gone(c, k)) return v; InterlockedIncrement(&g_carAo[2]); return 0;
}
static int car_of(uint8_t *o) { /* number of the car, -1 not known */
    uintptr_t a = (uintptr_t)o >> 4, h = a ^ a >> 14 ^ a >> 25; LONG fn = g_fn; volatile LONG64 *m = &g_carMap[h & 16383]; LONG64 v = *m; uint32_t t = (uint32_t)(fn >> 4) & 0xFFF; int i, car = (int)(v >> 44 & 0xFF), at; void *r;
    if ((v & 0xFFFFFFFFFFFull) == (LONG64)(a & 0xFFFFFFFFFFFull) && ((t - (uint32_t)(v >> 52 & 0xFFF)) & 0xFFF) < 4 && car < CARN && g_car_[car].pos == fn) return car;
    if (!(r = car_root(o))) return -1;
    for (i = 0, at = -1; i < CARN; i++) if (g_car_[i].root == r) { at = i; break; }
    if (at < 0) { static volatile LONG lock; while (InterlockedExchange(&lock, 1)) YieldProcessor(); /* two threads can meet the same new car */
      for (i = 0; i < CARN; i++) if (g_car_[i].root == r) { at = i; break; }
      if (at < 0) for (i = 0; i < CARN; i++) { void *w = g_car_[i].root; if (!w || fn - g_car_[i].pos > 600) { at = i; g_car_[i].hide[0] = g_car_[i].hide[1] = 0; g_car_[i].seen[0] = g_car_[i].seen[1] = fn - 100000; g_car_[i].pos = fn - 1; g_car_[i].mate = 0; g_car_[i].drv = *(uint32_t *)(o + 0x238) == g_carDrv; MemoryBarrier(); g_car_[i].root = r; break; } }
      InterlockedExchange(&lock, 0); }
    if (at < 0) return -1;
    if (g_car_[at].pos != fn) { const float *w = (const float *)((uint8_t *)r + 0xE8); int k; for (i = 0; i < 3; i++) g_car_[at].d[i] = w[i] - g_carCam[i]; float d = sqrtf(g_car_[at].d[0] * g_car_[at].d[0] + g_car_[at].d[1] * g_car_[at].d[1] + g_car_[at].d[2] * g_car_[at].d[2]); for (k = 0; k < 2; k++) if (fn - g_car_[at].seen[k] > 120) g_car_[at].hide[k] = d > g_carCut[k]; g_car_[at].pos = fn; }
    *m = (LONG64)((uint64_t)t << 52 | (uint64_t)at << 44 | ((uint64_t)a & 0xFFFFFFFFFFFull)); return at;
}
static volatile LONG64 g_carMap2[16384]; static const void *g_carPs; static volatile LONG g_carFx[4];
static int car_near(const float *w, float m) { /* the nearest opponent to a place */
    int i, c = -1; LONG f = g_fn; float r[3] = { w[0] - g_carCam[0], w[1] - g_carCam[1], w[2] - g_carCam[2] }, own = r[0] * r[0] + r[1] * r[1] + r[2] * r[2]; m *= m; if (own < m) m = own; /* closer to the own car: it is mine */ for (i = 0; i < CARN; i++) if (g_car_[i].root && !g_car_[i].drv && f - g_car_[i].pos < 3) { float x = w[0] - g_carCam[0] - g_car_[i].d[0], y = w[1] - g_carCam[1] - g_car_[i].d[1], z = w[2] - g_carCam[2] - g_car_[i].d[2], e = x * x + y * y + z * z; if (e < m) { m = e; c = i; } } return c;
}
static int car_under(uint8_t *o, int ps) { /* what else hangs on a car: flames, haze, smoke (ps = particles). -1 = nothing to do with an opponent */
    uintptr_t a = (uintptr_t)o >> 4, h = a ^ a >> 14 ^ a >> 25; volatile LONG64 *m = &g_carMap2[h & 16383]; LONG64 v = *m; uint32_t t = (uint32_t)(g_fn >> 4) & 0xFFF; int i, c = (int)(v >> 44 & 0xFF), hit = -1; uint8_t *p = o, *q;
    if (!ps && (v & 0xFFFFFFFFFFFull) == (LONG64)(a & 0xFFFFFFFFFFFull) && ((t - (uint32_t)(v >> 52 & 0xFFF)) & 0xFFF) < 4) return c < CARN && g_car_[c].root && g_fn - g_car_[c].pos < 120 ? c : -1;
    for (i = 0; i < 32 && (q = *(uint8_t **)(p + 0x28)) && *(uint8_t **)(q + 0x28); i++) p = q; /* the branch below the root of the scene */
    for (i = 0; i < CARN; i++) if (g_car_[i].root == p && g_fn - g_car_[i].pos < 120) { hit = i; break; }
    if (!ps) { *m = (LONG64)((uint64_t)t << 52 | (uint64_t)(hit < 0 ? 255 : hit) << 44 | ((uint64_t)a & 0xFFFFFFFFFFFull)); return hit; }
    const float *pw = (const float *)(p + 0xE8); if (hit < 0 && (p == o || !(pw[0] || pw[1] || pw[2]))) { /* hangs on nothing that has a place, so not on the own car either */ const float *w = (const float *)(o + 0xE8), *b = (const float *)(o + 0x24C); if (w[0] || w[1] || w[2]) { hit = car_near(w, 5); } if (hit < 0) { hit = car_near(b, b[3] < 30 ? b[3] + 4 : 34); } }
    return hit;
}
static void *car_obj(uint8_t *o, uint8_t *q) { /* o: object, q: queue of a view (+68h); runs on several threads */
    void *shape = v2_cullobj(o, q); uint8_t *s = *(uint8_t **)(q + 0x68); uint32_t ty, k; int c; if (!shape || !g_carOn || !s || (ty = *(uint32_t *)(o + 0x238)) > 31) return shape;
    if (!(g_carTy >> ty & 1)) { int ps = *(const void **)shape == g_carPs; if (!ps && (ty != g_carDef || !(*(float *)(o + 0x258) < 8))) return shape; if (!(k = car_kind(s, q))) return shape; c = car_under(o, ps); InterlockedIncrement(&g_carFx[ps]); if (c < 0 || !car_gone(c, k)) return shape; InterlockedIncrement(&g_carFx[2 + ps]); return NULL; }
    if (!(k = car_kind(s, q))) return shape;
    if (k == CK_MAIN && g_carCamFn != g_fn) { g_carCamFn = g_fn; memcpy(g_carCam, s + 0x394, 12); }
    const float *b = (const float *)(o + 0x24C); if (!(b[3] > 0 && b[3] < 50) || (c = car_of(o)) < 0) return shape; InterlockedIncrement(&g_carCnt[k]);
    if (k != CK_REST && !v2_outside((const float *)(s + 0x228), b, b[3])) g_car_[c].seen[k - 1] = g_fn; if (!car_gone(c, k)) return shape;
    InterlockedIncrement(&g_carCut_[k]); return NULL;
}
static void car_frame(void) { /* once per frame, before the game draws the next one: who is hidden */
    int k, i, j, n; static LONG64 t0; g_carOn = g_carOk && (g_carMax[0] < CARALL || g_carMax[1] < CARALL) && g_hasPl > 0; if (!g_carOn) { g_carNear[0] = g_carNear[1] = 0; g_carCut[0] = g_carCut[1] = 1e9f; return; }
    if (!(g_fn & 63) || !g_carTy) car_names();
    for (i = 0; i < CARN; i++) if (g_car_[i].root && g_car_[i].drv) { /* which driver belongs to which car */
        j = g_car_[i].mate - 1; if (j < 0 || g_car_[j].root != g_car_[i].mateR) { g_car_[i].mate = 0; if (g_fn - g_car_[i].pos > 1) continue; for (j = 0; j < CARN; j++) if (g_car_[j].root && !g_car_[j].drv && g_car_[j].pos == g_car_[i].pos) { const float *a = g_car_[i].d, *b = g_car_[j].d; float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; if (x * x + y * y + z * z < 2.25f) { g_car_[i].mateR = g_car_[j].root; g_car_[i].mate = (short)(j + 1); break; } } if (!g_car_[i].mate) continue; }
        for (k = 0; k < 2; k++) if (g_car_[i].seen[k] > g_car_[j].seen[k]) g_car_[j].seen[k] = g_car_[i].seen[k]; }
    for (k = 0; k < 2; k++) {
        struct { float d; int c; } l[CARN]; for (n = i = 0; i < CARN; i++) if (g_car_[i].root && !g_car_[i].mate && g_fn - g_car_[i].seen[k] < 120) { const float *d = g_car_[i].d; float x = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); if (!g_car_[i].hide[k]) x -= x > 60 ? 10 : 6; for (j = n++; j > 0 && l[j - 1].d > x; j--) l[j] = l[j - 1]; l[j].d = x; l[j].c = i; } /* who is visible keeps a small advantage, so two cars do not take turns */
        int mx = g_carMax[k] >= CARALL ? CARN : g_carMax[k], sh = 0; for (i = 0; i < n; i++) { int h = i >= mx && l[i].d > 20; g_car_[l[i].c].hide[k] = (uint8_t)h; sh += !h; } /* never hide what is close */
        g_carCut[k] = n > mx ? l[mx].d > 20 ? l[mx].d : 20 : 1e9f; g_carNear[k] = n; g_carShown[k] = sh;
    }
    if (now() - t0 > 60 * g_freq) { t0 = now(); logf_("Cars: view %d of %d, mirrors %d of %d | parts main %ld (left out %ld), mirrors %ld (%ld), shadows and others %ld (%ld) | on the ground %ld (%ld), unknown %ld | parts of the car %ld (%ld), particles %ld (%ld)", g_carShown[0], g_carNear[0], g_carShown[1], g_carNear[1], g_carCnt[1], g_carCut_[1], g_carCnt[2], g_carCut_[2], g_carCnt[3], g_carCut_[3], g_carAo[0], g_carAo[2], g_carAo[1], g_carFx[0], g_carFx[2], g_carFx[1], g_carFx[3]); for (i = 0; i < 4; i++) g_carFx[i] = 0; g_carAo[0] = g_carAo[1] = g_carAo[2] = 0; for (i = 0; i < 4; i++) g_carCnt[i] = g_carCut_[i] = 0; }
}
static int patch_carao(uint8_t *base) {
    static const uint8_t p[] = { 0x48,0x83,0xB8,0x60,1,0,0,0, 0x0F,0x84,0x0E,3,0,0, 0x8B,0x40,0x48, 0x90, 0xD1,0xE8, 0xA8,1, 0x0F,0x84,0,3,0,0 }, j[] = { 0x48,0x83,0xEC,0x28, 0x48,0x89,0xC1, 0x4C,0x89,0xEA, 0xFF,0x15,0x10,0,0,0, 0x48,0x83,0xC4,0x28, 0xC3 }; /* car_ao(rax = entry, r13 = view); eax = result */
    uint8_t *c = code_find(p, sizeof p), *t = NULL, *a; void *f = (void *)car_ao; DWORD old; int32_t d; if (!c) return 0; c += 14; for (a = (uint8_t *)((uintptr_t)base & ~0xFFFFull) - 0x100000; !t && base - a < 0x60000000 && a > (uint8_t *)0x100000; a -= 0x100000) t = VirtualAlloc(a, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!t) return 0; memcpy(t, j, sizeof j); memcpy(t + 32, &f, 8); if (!VirtualProtect(t, 4096, PAGE_EXECUTE_READ, &old) || !VirtualProtect(c, 6, PAGE_EXECUTE_READWRITE, &old)) return 0;
    d = (int32_t)(t - (c + 5)); c[0] = 0xE8; memcpy(c + 1, &d, 4); c[5] = 0x90; VirtualProtect(c, 6, old, &old); FlushInstructionCache(GetCurrentProcess(), c, 6); return 1;
}
static int patch_cars(void) {
    static const uint8_t p[] = { 0x4C,0x8B,0xBD,0xB8,1,0,0, 0x4C,0x8B,0xE0, 0xF3,0x0F,0x10,0x73,0x08, 0x4D,0x85,0xFF, 0x0F,0x84,0x8F,0,0,0 }, m[] = { 0x48,0x8B,0x04,0xC8, 0x8B,0x04,0x02, 0x39,0x05 };
    uint8_t *base = (uint8_t *)GetModuleHandleW(NULL), *c = code_find(p, sizeof p), *f = base + 0x14A7200; int32_t d; if (!c || c != base + 0x168DEF2 || IsBadReadPtr(f, 64) || memcmp(f + 0x1E, m, sizeof m) || memcmp(f + 0x2D, "\x48\x8D\x05", 3)) return 0;
    memcpy(&d, f + 0x30, 4); g_carLod = f + 0x34 + d; g_carPs = base + 0x256CCB8; g_carHook = 1; if (!v2_cullhook(base)) { g_carHook = 0; return 0; } if (!patch_carao(base)) logf_("Cars: the spots on the ground stay, code not found"); return 1;
}
