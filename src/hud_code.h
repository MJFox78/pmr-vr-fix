/* ---- Small display: frames per second, load of processor and graphics card ----
 * A picture of its own, drawn once per second by the log thread and laid over the frame by the headset software. So it costs the game nothing and stays readable whatever the
 * resolution is. The load of the graphics card comes from the NVIDIA driver (nvml.dll); without it, it is calculated from the measured time per frame. */
#define HW 640
#define HH 56
enum { H_MODE, H_SIDE, H_UP, H_SIZE, H_N };
static const struct { const wchar_t *n; int def, lo, hi, step; } g_hdK[H_N] = { { L"FpsDisplay", 0, 0, 2, 1 }, { L"FpsSide", -13, -50, 50, 1 }, { L"FpsUp", 11, -45, 45, 1 }, { L"FpsSize", 70, 50, 250, 10 } }; /* degrees from straight ahead, %. 1 fixed to the head, 2 fixed in the car */
static int g_hdS[H_N]; static struct { XrHandle sess, sc, view; int st, show, w; uint32_t n; ID3D12Resource *im[16]; ID3D12GraphicsCommandList *l; ID3D12Fence *f; UINT64 v; struct { ID3D12Resource *up; uint8_t *m; ID3D12CommandAllocator *a; UINT64 v; int w; volatile LONG full; } b[3]; volatile LONG redraw; } g_hd;
static void hud_ini(void) { int i, v; wchar_t t[16]; for (i = 0; i < H_N; i++) { GetPrivateProfileStringW(L"Fix", g_hdK[i].n, L"", t, 16, g_ini); v = t[0] ? _wtoi(t) : g_hdK[i].def; g_hdS[i] = v < g_hdK[i].lo ? g_hdK[i].lo : v > g_hdK[i].hi ? g_hdK[i].hi : v; } }
static void hud_save(void) { int i; wchar_t t[16], b[16]; for (i = 0; i < H_N; i++) { GetPrivateProfileStringW(L"Fix", g_hdK[i].n, L"", t, 16, g_ini); if ((t[0] ? _wtoi(t) : g_hdK[i].def) != g_hdS[i]) { swprintf(b, 16, L"%d", g_hdS[i]); WritePrivateProfileStringW(L"Fix", g_hdK[i].n, b, g_ini); logf_("panel: %ls=%d", g_hdK[i].n, g_hdS[i]); } } }
static int hud_cpu(void) { /* all cores together since the last call, % */
    static uint64_t was[2]; FILETIME a, b, c; if (!GetSystemTimes(&a, &b, &c)) return -1; uint64_t idle = (uint64_t)a.dwHighDateTime << 32 | a.dwLowDateTime, all = ((uint64_t)b.dwHighDateTime << 32 | b.dwLowDateTime) + ((uint64_t)c.dwHighDateTime << 32 | c.dwLowDateTime), di = idle - was[0], da = all - was[1]; /* kernel time contains idle time */
    int first = !was[1]; was[0] = idle; was[1] = all; return first || !da ? -1 : di > da ? 0 : (int)(100 * (da - di) / da + (200 * (da - di) / da & 1));
}
static int hud_gpu(void) {
    static int st; static void *dev; static int (*util)(void *, unsigned *); unsigned u[2];
    if (!st) { st = -1; HMODULE m = LoadLibraryExW(L"nvml.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32); int (*init)(void) = m ? (void *)GetProcAddress(m, "nvmlInit_v2") : NULL, (*get)(unsigned, void **) = m ? (void *)GetProcAddress(m, "nvmlDeviceGetHandleByIndex_v2") : NULL; util = m ? (void *)GetProcAddress(m, "nvmlDeviceGetUtilizationRates") : NULL;
        if (init && get && util && !init() && !get(0, &dev)) st = 1; logf_("FPS display: load of the graphics card %s", st > 0 ? "from the driver" : "calculated from the time per frame"); }
    if (st > 0 && !util(dev, u) && u[0] <= 100) return (int)u[0];
    float w = whole_ms() * g_pnFps / 10; return w <= 0 ? -1 : w > 100 ? 100 : (int)(w + 0.5f);
}
static void hud_draw(int cpu, int gpu) { /* log thread */
    static HDC dc; static uint8_t *px; static HFONT fo; static uint8_t lin[256]; static float li[256]; int i, b = -1, x, y, x0 = 20, w; SIZE z; wchar_t t[3][20]; static const wchar_t *const wide[3] = { L"888 fps", L"CPU 100 %", L"GPU 100 %" };
    if (!dc) { BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), HW, -HH, 1, 32, BI_RGB } }; HDC d = CreateCompatibleDC(NULL); HBITMAP bm = CreateDIBSection(d, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0); if (!bm) { DeleteDC(d); return; } SelectObject(d, bm); SetBkMode(d, TRANSPARENT); fo = CreateFontW(-36, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI"); dc = d;
        for (i = 0; i < 256; i++) { float c = i / 255.f; li[i] = c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); lin[i] = (uint8_t)(255 * (c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1 / 2.4f) - 0.055f) + 0.5f); } }
    for (i = 0; i < 3; i++) if (i != g_hd.show && !g_hd.b[i].full && g_hd.b[i].m) b = i; if (b < 0) { InterlockedExchange(&g_hd.redraw, 1); return; }
    swprintf(t[0], 20, L"%.0f fps", g_pnFps); if (cpu < 0) wcscpy(t[1], L"CPU –"); else swprintf(t[1], 20, L"CPU %d %%", cpu); if (gpu < 0) wcscpy(t[2], L"GPU –"); else swprintf(t[2], 20, L"GPU %d %%", gpu);
    memset(px, 0, HW * HH * 4); int slow = g_per > 0 && g_pnFps < 0.97f * 1000 / g_per; const COLORREF warn = RGB(255, 170, 70), ok = RGB(100, 255, 150), ink = RGB(255, 255, 255); /* one part of each colour is 255, so the largest part is how much of the pixel is covered */
    for (i = 0; i < 3; i++) { pn_text(dc, fo, !i ? slow ? warn : ok : (i == 1 ? cpu : gpu) >= 95 ? warn : ink, x0, 2, t[i], 0); GetTextExtentPoint32W(dc, wide[i], (int)wcslen(wide[i]), &z); x0 += z.cx + 28; } GdiFlush(); w = x0 - 28 + 20; if (w > HW) w = HW;
    uint8_t *d = g_hd.b[b].m; const uint8_t *p = px; for (y = 0; y < HH; y++, d += HW * 4, p += HW * 4) for (x = 0; x < HW; x++) {
        const uint8_t *q = p + 4 * x; int m = q[0] > q[1] ? q[0] : q[1], k; if (q[2] > m) m = q[2]; float c = m / 255.f, r = 14, dx = x < r ? r - x - .5f : x >= w - r ? x + .5f - (w - r) : 0, dy = y < r ? r - y - .5f : y >= HH - r ? y + .5f - (HH - r) : 0, e = r + .5f - sqrtf(dx * dx + dy * dy), bg = x >= w ? 0 : e <= 0 ? 0 : (e > 1 ? 1 : e) * 0.45f;
        for (k = 0; k < 3; k++) d[4 * x + 2 - k] = m ? lin[(int)(255 * li[q[k] * 255 / m] * c + .5f)] : 0; d[4 * x + 3] = (uint8_t)(255 * (c + (1 - c) * bg) + .5f); }
    g_hd.b[b].w = w; InterlockedExchange(&g_hd.b[b].full, 1);
}
static void hud_work(void) { /* log thread */
    static LONG64 last; static int cpu = -1, gpu = -1; LONG64 t = now(); if (!g_hdS[H_MODE] || g_hd.st != 1 || g_hasPl <= 0) return;
    if (t - last >= g_freq) { if (t - last > 3 * g_freq) hud_cpu(); else cpu = hud_cpu(); last = t; gpu = hud_gpu(); InterlockedExchange(&g_hd.redraw, 1); }
    if (InterlockedExchange(&g_hd.redraw, 0)) hud_draw(cpu, gpu);
}
static int hud_create(XrHandle sess) {
    XF((XrHandle, const void *, XrHandle *), xrCreateSwapchain); XF((XrHandle, uint32_t, uint32_t *, void *), xrEnumerateSwapchainImages); XF((XrHandle, const void *, XrHandle *), xrCreateReferenceSpace); ID3D12Device *dv = NULL; int i; if (!p_xrCreateSwapchain || !p_xrEnumerateSwapchainImages || !p_xrCreateReferenceSpace || !g_queue) return -1;
    struct { XrHead h; int type; float q[4], p[3]; } rs = { { 37, NULL }, 1, { 0, 0, 0, 1 }, { 0 } }; XrResult r = p_xrCreateReferenceSpace(sess, &rs, &g_hd.view); if (r < 0) { logf_("FPS display: space of the head failed (%d)", r); return -1; }
    struct { XrHead h; uint64_t create, usage; int64_t fmt; uint32_t smp, w, hh, faces, arr, mips; } ci = { { 9, NULL }, 0, 1 | 0x10, 29, 1, HW, HH, 1, 1, 1 }; if ((r = p_xrCreateSwapchain(sess, &ci, &g_hd.sc)) < 0) { logf_("FPS display: swapchain failed (%d)", r); return -1; }
    struct { XrHead h; ID3D12Resource *t; } im[16] = { 0 }; for (i = 0; i < 16; i++) im[i].h.type = 1000028001; if ((r = p_xrEnumerateSwapchainImages(g_hd.sc, 16, &g_hd.n, im)) < 0) { logf_("FPS display: images failed (%d)", r); return -1; } for (i = 0; i < 16; i++) g_hd.im[i] = im[i].t;
    if (!g_hd.l) {
        ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&dv); if (!dv) return -1; int ok = SUCCEEDED(ID3D12Device_CreateFence(dv, 0, 0, &IID_ID3D12Fence, (void **)&g_hd.f));
        for (i = 0; ok && i < 3; i++) { void *m = NULL; ok = SUCCEEDED(ID3D12Device_CreateCommandAllocator(dv, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&g_hd.b[i].a)) && (g_hd.b[i].up = buffer(dv, HW * 4 * HH, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ)) && SUCCEEDED(ID3D12Resource_Map(g_hd.b[i].up, 0, NULL, &m)); g_hd.b[i].m = m; }
        if (ok && SUCCEEDED(ID3D12Device_CreateCommandList(dv, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_hd.b[0].a, NULL, &IID_ID3D12GraphicsCommandList, (void **)&g_hd.l))) ID3D12GraphicsCommandList_Close(g_hd.l); ID3D12Device_Release(dv); if (!g_hd.l) return -1;
    }
    g_hd.show = -1; InterlockedExchange(&g_hd.redraw, 1); return 1;
}
static void hud_upload(void) { /* frame thread, once per second */
    XF((XrHandle, const void *, uint32_t *), xrAcquireSwapchainImage); XF((XrHandle, const void *), xrWaitSwapchainImage); XF((XrHandle, const void *), xrReleaseSwapchainImage); int i, b = -1; uint32_t ix = 0;
    UINT64 done = ID3D12Fence_GetCompletedValue(g_hd.f); for (i = 0; i < 3; i++) { if (g_hd.b[i].full == 2 && done >= g_hd.b[i].v) InterlockedExchange(&g_hd.b[i].full, 0); if (g_hd.b[i].full == 1) b = i; } if (b < 0 || !p_xrAcquireSwapchainImage || !p_xrWaitSwapchainImage || !p_xrReleaseSwapchainImage) return;
    struct { XrHead h; int64_t to; } wi = { { 56, NULL }, 100000000 }; if (p_xrAcquireSwapchainImage(g_hd.sc, NULL, &ix) < 0 || p_xrWaitSwapchainImage(g_hd.sc, &wi) != 0 || ix >= g_hd.n || ix >= 16) { g_hd.st = -1; logf_("FPS display: no image, switched off"); return; }
    ID3D12CommandAllocator_Reset(g_hd.b[b].a); ID3D12GraphicsCommandList_Reset(g_hd.l, g_hd.b[b].a, NULL); D3D12_RESOURCE_BARRIER br = { .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, .Transition = { g_hd.im[ix], 0, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_DEST } };
    D3D12_TEXTURE_COPY_LOCATION dst = { .pResource = g_hd.im[ix], .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX }, src = { .pResource = g_hd.b[b].up, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT }; src.PlacedFootprint.Footprint = (D3D12_SUBRESOURCE_FOOTPRINT){ DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, HW, HH, 1, HW * 4 };
    ID3D12GraphicsCommandList_ResourceBarrier(g_hd.l, 1, &br); ID3D12GraphicsCommandList_CopyTextureRegion(g_hd.l, &dst, 0, 0, 0, &src, NULL); br.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST; br.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET; ID3D12GraphicsCommandList_ResourceBarrier(g_hd.l, 1, &br);
    if (SUCCEEDED(ID3D12GraphicsCommandList_Close(g_hd.l))) { ID3D12CommandList *e = (ID3D12CommandList *)g_hd.l; ID3D12CommandQueue_ExecuteCommandLists(g_queue, 1, &e); g_hd.b[b].v = ++g_hd.v; ID3D12CommandQueue_Signal(g_queue, g_hd.f, g_hd.v); InterlockedExchange(&g_hd.b[b].full, 2); g_hd.w = g_hd.b[b].w; g_hd.show = b; }
    p_xrReleaseSwapchainImage(g_hd.sc, NULL);
}
static int hud_ready(XrHandle sess) { if (g_hd.sess != sess) { g_hd.sess = sess; g_hd.st = 0; } if (!g_hd.st) { g_hd.st = hud_create(sess); logf_("FPS display: %s", g_hd.st > 0 ? "ready" : "NOT possible"); } return g_hd.st > 0; }
static int hud_quad(XrQuad *q, XrHandle sess, XrHandle space) { /* 1 = show it */
    if (!hud_ready(sess)) return 0; hud_upload(); if (g_hd.st < 0 || g_hd.show < 0) return 0;
    float a = -g_hdS[H_SIDE] * 0.0174533f / 2, b = g_hdS[H_UP] * 0.0174533f / 2, d = 1.5f; memset(q, 0, sizeof *q); q->h.type = 36; q->flags = 2; q->space = g_hdS[H_MODE] == 1 ? g_hd.view : space; q->sc = g_hd.sc; q->ext[0] = g_hd.w; q->ext[1] = HH;
    q->q[0] = cosf(a) * sinf(b); q->q[1] = sinf(a) * cosf(b); q->q[2] = -sinf(a) * sinf(b); q->q[3] = cosf(a) * cosf(b); q->p[0] = -sinf(2 * a) * cosf(2 * b) * d; q->p[1] = sinf(2 * b) * d; q->p[2] = -cosf(2 * a) * cosf(2 * b) * d;
    q->size[1] = 0.036f * g_hdS[H_SIZE] / 100; q->size[0] = q->size[1] * g_hd.w / HH; return 1;
}
