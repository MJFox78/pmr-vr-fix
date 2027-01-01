/* ---- Horizon lock ----
 * The game fixes the view to the car: when it dives under braking or jumps over a kerb, the whole world tilts. In a real car the head stays level by itself. So take that tilt out of the
 * view, as much of it as wanted: the world stays calm and the car moves around the driver. All poses of the head and the eyes that the game asks for (in its centred space, headset object
 * +88h) are turned, and turned back before the pictures go to the headset, which must know where the head really was. The tilt comes from the camera of the game: upwards in the world,
 * seen from the eye, and with the pose of the eye seen from the car. That is known once the frame is drawn, so it is carried on by one frame.
 * What the fix itself shows at a place in the car is turned back as well and therefore moves with the car. */
static int g_hz; /* percent */ static struct { float q[4], p0[3]; int on; } g_hzR = { { 0, 0, 0, 1 }, { 0 }, 0 }, g_hzN; /* the turn of this frame and of the next one, the point around which */
static struct { float u[3]; LONG fn; } g_hzU[2]; static float g_hzL[8]; static int g_hzC; /* per log line */
static void hz_mul(const float *a, const float *b, float *o) { float r[4] = { a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0], a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2] }; memcpy(o, r, 16); }
static void hz_turn(float *q, float *p, int back) { /* pose: x y z w, x y z */
    float c[4] = { -g_hzR.q[0], -g_hzR.q[1], -g_hzR.q[2], g_hzR.q[3] }, d[3], r[3]; int i; if (!g_hzR.on) return; hz_mul(back ? c : g_hzR.q, q, q);
    for (i = 0; i < 3; i++) d[i] = p[i] - g_hzR.p0[i]; rot_inv(back ? g_hzR.q : c, d, r); for (i = 0; i < 3; i++) p[i] = g_hzR.p0[i] + r[i];
}
static XrHandle hz_space(void) { return g_hmdO ? *(const XrHandle *)(g_hmdO + 0x88) : 0; }
static void hz_view(const float *V, const float *P, int v) { /* a view is being prepared: is it one of the eyes? */
    const float *t; int e = -1, i; float d = V[0] * (V[5] * V[10] - V[6] * V[9]) - V[4] * (V[1] * V[10] - V[2] * V[9]) + V[8] * (V[1] * V[6] - V[2] * V[5]); if (!(fabsf(d - 1) < 0.01f)) return; /* mirrored */
    for (i = 0; i < 2; i++) { int k = i ? !v : v; t = g_view[k].t; if (e < 0 && g_view[k].ok && t[1] - t[0] > 0.1f && fabsf(P[0] - 2 / (t[1] - t[0])) < 0.02f && fabsf(P[8] - (t[1] + t[0]) / (t[1] - t[0])) < 0.02f) e = k; }
    if (e < 0 || g_hzU[e].fn == g_fn) return; memcpy(g_hzU[e].u, V + 4, 12); g_hzU[e].fn = g_fn;
}
static void hz_frame(const void *info) { /* before xrEndFrame: the poses are still those of the game */
    static float was[3], pred[3], fade; static LONG wasF, predF; uint32_t k, c = info ? *(const uint32_t *)((const uint8_t *)info + 0x1C) : 0; const uint8_t *const *l = info ? *(const uint8_t *const *const *)((const uint8_t *)info + 0x20) : NULL, *v = NULL;
    float u[3] = { 0, 0, 0 }, m[3] = { 0, 0, 0 }, n; int i, e, ok = 0; XrHandle s = hz_space(); g_hzN = g_hzR;
    for (k = 0; l && s && k < c; k++) if (l[k] && *(const int *)l[k] == 35 && *(const uint32_t *)(l[k] + 0x20) == 2 && *(const XrHandle *)(l[k] + 0x18) == s) v = *(const uint8_t *const *)(l[k] + 0x28);
    for (e = 0; v && e < 2; e++) { const float *q = (const float *)(v + 0x60 * e + 0x10); float x[4] = { -q[0], -q[1], -q[2], q[3] }, r[3], tq[4], tp[3]; memcpy(tq, q, 16); memcpy(tp, q + 4, 12); hz_turn(tq, tp, 1); for (i = 0; i < 3; i++) m[i] += tp[i] / 2; if (g_hzU[e].fn != g_fn) continue; rot_inv(x, g_hzU[e].u, r); for (i = 0; i < 3; i++) u[i] += r[i]; ok = 1; }
    n = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]); if (ok && n > 0.5f) for (i = 0; i < 3; i++) u[i] /= n; else ok = 0; if (ok && u[1] < 0.5f) ok = 0; /* on its side or on the roof */
    if (ok) {
        if (predF == g_fn) { float d = 0; for (i = 0; i < 3; i++) d += (pred[i] - u[i]) * (pred[i] - u[i]); d = sqrtf(d) * 57.29578f; if (d > g_hzL[4]) g_hzL[4] = d; g_hzL[5] += d * d; }
        float a = asinf(-u[2]) * 57.29578f, b = asinf(-u[0]) * 57.29578f; if (!g_hzC++) { g_hzL[0] = g_hzL[1] = a; g_hzL[2] = g_hzL[3] = b; } if (a < g_hzL[0]) g_hzL[0] = a; if (a > g_hzL[1]) g_hzL[1] = a; if (b < g_hzL[2]) g_hzL[2] = b; if (b > g_hzL[3]) g_hzL[3] = b;
        for (i = 0; i < 3; i++) { float d = wasF == g_fn - 1 ? u[i] - was[i] : 0; if (d > 0.03f) d = 0.03f; if (d < -0.03f) d = -0.03f; pred[i] = u[i] + d; } n = sqrtf(pred[0] * pred[0] + pred[1] * pred[1] + pred[2] * pred[2]); for (i = 0; i < 3; i++) pred[i] /= n; memcpy(was, u, 12); wasF = g_fn; predF = g_fn + 1;
    }
    fade += ok && g_drive ? 0.02f : -0.04f; if (fade > 1) fade = 1; if (fade < 0) fade = 0; float h = g_hz / 100.f * fade; if (!(h > 0) || !v) { g_hzN.on = 0; if (!(h > 0)) g_hzN.q[0] = g_hzN.q[1] = g_hzN.q[2] = 0, g_hzN.q[3] = 1; if (v) memcpy(g_hzN.p0, m, 12); return; }
    if (!g_hzR.on) memcpy(g_hzN.p0, m, 12); else for (i = 0; i < 3; i++) g_hzN.p0[i] += (m[i] - g_hzN.p0[i]) * 0.01f; /* around the usual place of the head */
    float a = acosf(pred[1] > 1 ? 1 : pred[1]), r = sqrtf(pred[0] * pred[0] + pred[2] * pred[2]), x = a > 0.436f ? (0.785f - a) / 0.349f : 1; if (x < 0) x = 0; h *= a * x; /* less from 25 degrees on, nothing from 45: the car is rolling over */
    g_hzN.q[0] = r > 1e-6f ? pred[2] / r * sinf(h / 2) : 0; g_hzN.q[1] = 0; g_hzN.q[2] = r > 1e-6f ? -pred[0] / r * sinf(h / 2) : 0; g_hzN.q[3] = cosf(h / 2); g_hzN.on = 1;
}
static XrResult hz_end(PFN_end f, XrHandle s, const void *use, const void *info) { /* the headset gets the poses it had given; the memory of the game stays as it was */
    struct { float *p, o[7]; } k[24]; int n = 0, i, j; XrHandle sp = hz_space(); if (!g_hzR.on || !use || !sp) return f(s, use);
    uint32_t c = *(const uint32_t *)((const uint8_t *)use + 0x1C), a, g = info ? *(const uint32_t *)((const uint8_t *)info + 0x1C) : 0, b; uint8_t *const *l = *(uint8_t *const *const *)((const uint8_t *)use + 0x20); uint8_t *const *o = info ? *(uint8_t *const *const *)((const uint8_t *)info + 0x20) : NULL;
    for (a = 0; l && a < c; a++) { float *p[4]; int m = 0, t; if (!l[a] || *(const XrHandle *)(l[a] + 0x18) != sp) continue; t = *(const int *)l[a];
        if (t == 35) { uint8_t *v = *(uint8_t **)(l[a] + 0x28); for (j = 0; v && j < 4 && j < (int)*(const uint32_t *)(l[a] + 0x20); j++) p[m++] = (float *)(v + 0x60 * j + 0x10); }
        else if (t == 36) { for (b = 0; o && b < g && o[b] != l[a]; b++) ; if (b == g) p[m++] = (float *)(l[a] + 0x48); } /* flat pictures of the game itself stay where they are */
        for (j = 0; j < m; j++) { for (i = 0; i < n && k[i].p != p[j]; i++) ; if (i < n || n == 24) continue; k[n].p = p[j]; memcpy(k[n++].o, p[j], 28); hz_turn(p[j], p[j] + 4, 1); } }
    XrResult r = f(s, use); for (i = 0; i < n; i++) memcpy(k[i].p, k[i].o, 28); return r;
}
static void hz_next(void) { g_hzR = g_hzN; }
static void hz_report(void) { int n = g_hzC; if (n) logf_("   car: nose %.1f to %.1f deg, to the right %.1f to %.1f deg, carried on by one frame with %.2f deg error, at most %.2f (%d frames, horizon lock %d %%)", g_hzL[0], g_hzL[1], g_hzL[2], g_hzL[3], sqrtf(g_hzL[5] / n), g_hzL[4], n, g_hz); g_hzC = 0; memset(g_hzL, 0, sizeof g_hzL); }
typedef XrResult (*PFN_views)(XrHandle, const void *, void *, uint32_t, uint32_t *, void *);
EXPORT XrResult xrLocateViews(XrHandle s, const void *info, void *state, uint32_t cap, uint32_t *count, void *views) {
    static PFN_views f; if (!f) f = (PFN_views)orig("xrLocateViews"); if (!f) return -2; XrResult r = f(s, info, state, cap, count, views); uint32_t i;
    if (r >= 0 && g_hzR.on && info && views && count && cap && *(const XrHandle *)((const uint8_t *)info + 0x20) == hz_space()) for (i = 0; i < *count && i < cap; i++) { float *p = (float *)((uint8_t *)views + 0x40 * i + 0x10); hz_turn(p, p + 4, 0); }
    return r;
}
