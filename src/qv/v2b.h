/* Stufe 2: Eye-Tracking mit Ruhezone, weicher Rand, Zeitmesser des Spiels, Einstellungen zur Laufzeit */
static int v2pics; static volatile LONG v2eyeOff; static volatile LONG v2round; static wchar_t v2ini[MAX_PATH + 40];
static int v2_get(const wchar_t *k, int d, int lo, int hi) { int v = GetPrivateProfileIntW(L"QuadViews", k, d, g_ini); return v < lo ? lo : v > hi ? hi : v; }
static int v2_grade(ID3D12Resource **foc, ID3D12Resource **per);
static void v2_live(void) { /* at the start and whenever the ini file was changed */
    static const int md[7] = { DL_DLAA, DL_DLAA, DL_PERF, DL_BAL, DL_QUAL, DL_DLAA, DL_UQ }; int a = v2s.dlss, b = v2s.in, c = v2s.out, d = v2s.meas, m;
    v2s.on = v2_get(L"On", v2q0[0], 0, 1); v2s.fw = v2_get(L"FocusWidth", v2q0[1], 15, 80); v2s.fh = v2_get(L"FocusHeight", v2q0[2], 15, 80); v2s.edge = v2_get(L"SoftEdge", v2q0[3], 0, 40); v2s.dz = v2_get(L"DeadZoneTenths", v2q0[4], 0, 150); v2s.conv = v2_get(L"DepthFocus", v2q0[5], 0, 1);
    v2s.dlss = md[v2_get(L"Dlss", v2q0[6], 0, 6)]; m = v2_get(L"ModelFocus", v2q0[7], 0, 15); v2s.in = m == 6 || m == 10 ? m : 11; m = v2_get(L"ModelOutside", v2q0[8], 0, 15); v2s.out = m == 10 || m == 11 ? m : 6;
    v2s.up = v2_get(L"ShiftUp", v2q0[9], -20, 20); v2s.one = v2_get(L"OneLayer", v2q0[10], 0, 2); v2s.eye = v2_get(L"EyeTracking", 1, 0, 1); v2s.snd = v2_get(L"FrozenSound", 0, 0, 1); v2s.meas = v2_get(L"Measure", 0, 0, 1);
    if (a != v2s.dlss || b != v2s.in || c != v2s.out || d != v2s.meas) InterlockedExchange(&v2sNew, 1); /* the frame thread takes it over */
}
static void v2_ini(void) { V.fw = v2s.fw; V.fh = v2s.fh; wcscpy(v2ini, g_ini); }

/* Blick: der Ausschnitt bleibt liegen, solange der Blick innerhalb der Ruhezone bleibt, und springt sonst zur neuen Stelle. */
static float v2c[3] = { 0, 0, -1 }; static int v2moves, v2gazeN, v2gazeLost, v2gazeFroz, v2frozen; static volatile LONG v2frozBeep;
static int v2_froz(const float *g, LONG64 t) { /* Pimax liefert nach einem Aussetzer manchmal gueltige, aber stehende Blickdaten. Ein echtes Auge zittert immer: 3 s ohne 0,006 Grad Bewegung = steht */
    static float r[3]; static LONG64 t0, tb; if (!t0 || fabsf(g[0] - r[0]) > 1e-4f || fabsf(g[1] - r[1]) > 1e-4f || fabsf(g[2] - r[2]) > 1e-4f) { memcpy(r, g, sizeof r); t0 = t; if (v2frozen) logf_("V2: eye tracking moves again"); return v2frozen = 0; }
    if (t - t0 < 3 * g_freq) return v2frozen; if (!v2frozen || t - tb > 30 * g_freq) { if (!v2frozen) logf_("V2: eye tracking stands still, focus in the middle"); tb = t; InterlockedExchange(&v2frozBeep, 1); } return v2frozen = 1;
}
static LONG64 v2jump; /* letzter grosser Blicksprung */
static void v2_gaze(float *out) {
    static const float mid[3] = { 0, 0, -1 }; int ok = V.eye && !v2eyeOff && g_gazeOk; float g[3], l; if (ok && v2_froz(g_gaze, now())) { ok = 0; v2gazeFroz++; }
    if (V.eye && !v2eyeOff) { v2gazeN++; if (!ok) v2gazeLost++; }
    memcpy(g, ok ? g_gaze : mid, sizeof g); l = sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
    if (l > .5f && g[2] < -.2f) { int i; for (i = 0; i < 3; i++) g[i] /= l; float d = g[0] * v2c[0] + g[1] * v2c[1] + g[2] * v2c[2]; if (d < cosf((ok ? v2s.dz : 0) / 10.f / 57.29578f)) { if (d < .99756f) v2jump = now(); memcpy(v2c, g, sizeof g); v2moves++; } }
    memcpy(out, v2c, sizeof v2c);
}

/* ---------- weicher Rand: das Fokusbild wird zum Rand hin durchsichtig, die Brillensoftware blendet es ueber die Umgebung.
 * Pimax mischt sRGB-Zahlenwerte und beachtet UNPREMULTIPLIED nicht (Befund aus Sim-QVFR, focus_layer_alpha 7; bestaetigt durch die Laeufe 9 und 10: heller Rahmen). ---------- */
#include "v2vs.h"
#include "v2ps.h"
#define V2_INSET 4
#define V2_F 6
static struct { int st; ID3D12Device *dv; ID3D12RootSignature *rs; ID3D12PipelineState *ps[2]; ID3D12DescriptorHeap *rtv; UINT inc; ID3D12CommandAllocator *al[V2_F]; ID3D12GraphicsCommandList *cl[V2_F]; ID3D12Fence *fe; uint64_t v, need[V2_F]; } F2;
static int v2_mix_init(void) {
    int i; if (!g_queue || FAILED(ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&F2.dv))) return -1;
    HMODULE d3 = GetModuleHandleW(L"d3d12.dll"); if (!d3) d3 = LoadLibraryW(L"d3d12.dll");
    PFN_D3D12_SERIALIZE_ROOT_SIGNATURE ser = (PFN_D3D12_SERIALIZE_ROOT_SIGNATURE)GetProcAddress(d3, "D3D12SerializeRootSignature"); if (!ser) return -1;
    D3D12_ROOT_PARAMETER p = { .ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, .Constants = { 0, 0, 5 }, .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL }; D3D12_ROOT_SIGNATURE_DESC rd = { 1, &p };
    ID3DBlob *b = NULL, *e = NULL; if (FAILED(ser(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &b, &e))) return -1;
    HRESULT r = ID3D12Device_CreateRootSignature(F2.dv, 0, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), &IID_ID3D12RootSignature, (void **)&F2.rs); ID3D10Blob_Release(b); if (FAILED(r)) return -1;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC g = { 0 }; g.pRootSignature = F2.rs; g.VS.pShaderBytecode = v2vs; g.VS.BytecodeLength = sizeof v2vs; g.PS.pShaderBytecode = v2ps; g.PS.BytecodeLength = sizeof v2ps;
    D3D12_RENDER_TARGET_BLEND_DESC bl = { TRUE, FALSE, D3D12_BLEND_ZERO, D3D12_BLEND_SRC_COLOR, D3D12_BLEND_OP_ADD, D3D12_BLEND_ONE, D3D12_BLEND_ZERO, D3D12_BLEND_OP_ADD, D3D12_LOGIC_OP_NOOP, D3D12_COLOR_WRITE_ENABLE_ALL }; g.BlendState.RenderTarget[0] = bl; g.SampleMask = ~0u;
    g.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; g.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; g.RasterizerState.DepthClipEnable = TRUE; g.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; g.NumRenderTargets = 1; g.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; g.SampleDesc.Count = 1;
    for (i = 0; i < 2; i++) { g.RTVFormats[0] = i ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM; if (FAILED(ID3D12Device_CreateGraphicsPipelineState(F2.dv, &g, &IID_ID3D12PipelineState, (void **)&F2.ps[i]))) return -1; }
    D3D12_DESCRIPTOR_HEAP_DESC h = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, V2_F * 2, 0, 0 };
    if (FAILED(ID3D12Device_CreateDescriptorHeap(F2.dv, &h, &IID_ID3D12DescriptorHeap, (void **)&F2.rtv)) || FAILED(ID3D12Device_CreateFence(F2.dv, 0, 0, &IID_ID3D12Fence, (void **)&F2.fe))) return -1;
    F2.inc = ID3D12Device_GetDescriptorHandleIncrementSize(F2.dv, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    for (i = 0; i < V2_F; i++) { if (FAILED(ID3D12Device_CreateCommandAllocator(F2.dv, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&F2.al[i])) || FAILED(ID3D12Device_CreateCommandList(F2.dv, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, F2.al[i], F2.ps[0], &IID_ID3D12GraphicsCommandList, (void **)&F2.cl[i])) || FAILED(ID3D12GraphicsCommandList_Close(F2.cl[i]))) return -1; }
    return 1;
}
static void v2_fade_images(int i) { int k; for (k = 0; k < v2nfmt; k++) if (v2fmt[k].sc == V2M(V.sc[i], 0x28, XrHandle (*)(void *))(V.sc[i])) V.fade = v2fmt[k].fmt == 29 && v2fmt[k].samples == 1; }
static D3D12_CPU_DESCRIPTOR_HANDLE v2_cpu(ID3D12DescriptorHeap *h, UINT i, UINT inc) { D3D12_CPU_DESCRIPTOR_HANDLE r; ((void (STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_CPU_DESCRIPTOR_HANDLE *))h->lpVtbl->GetCPUDescriptorHandleForHeapStart)(h, &r); r.ptr += (SIZE_T)i * inc; return r; }
static int v2pimax = -1; /* 1: Laufzeit mischt sRGB-Zahlenwerte (Pimax), 0: lineares Licht wie im OpenXR-Standard */
static int v2_is_pimax(const char *n) { char l[128]; int i; for (i = 0; i < 127 && n[i]; i++) l[i] = (char)tolower((unsigned char)n[i]); l[i] = 0; return strstr(l, "pimax") != NULL; }
static void v2_runtime(void) {
    struct { int32_t type; void *next; uint64_t ver; char name[128]; } p = { 32 }; if (v2pimax >= 0) return; v2pimax = 1; XF((XrHandle, void *), xrGetInstanceProperties);
    if (!p_xrGetInstanceProperties || !g_inst || p_xrGetInstanceProperties(g_inst, &p) < 0) { logf_("V2: headset software unknown, blending as for Pimax"); return; }
    p.name[127] = 0; v2pimax = v2_is_pimax(p.name); { char l[128]; int i; for (i = 0; i < 128; i++) l[i] = (char)tolower((unsigned char)p.name[i]); v2steam = strstr(l, "steamvr") != NULL; } logf_("V2: headset software \"%s\", blending %s", p.name, v2pimax ? "for Pimax" : "as in the OpenXR standard");
}
static int v2_shot_copy(ID3D12GraphicsCommandList *c, ID3D12Resource **foc, ID3D12Resource **per, uint32_t w, uint32_t h); static void v2_shot_go(uint64_t need);
static void v2_blink_copy(ID3D12GraphicsCommandList *c, ID3D12Resource **foc, ID3D12Resource **per, uint32_t w, uint32_t h, DXGI_FORMAT vf); static void v2_blink_go(uint64_t need);
/* While the page Quad views of the panel is open: show the areas as coloured lines in the picture. Clearing small rectangles is all it takes. */
static struct { D3D12_RECT r[80]; int n; float t[4]; int w, h; } v2ln; /* t: tangents left, right, up, down of the picture */
static void v2_box(float x0, float y0, float x1, float y1) { /* in points of the picture */
    D3D12_RECT r = { (LONG)x0, (LONG)y0, (LONG)x1, (LONG)y1 }; if (r.left < 0) r.left = 0; if (r.top < 0) r.top = 0; if (r.right > v2ln.w) r.right = v2ln.w; if (r.bottom > v2ln.h) r.bottom = v2ln.h; if (r.left < r.right && r.top < r.bottom && v2ln.n < 80) v2ln.r[v2ln.n++] = r;
}
static float v2_px(float x) { return (x - v2ln.t[0]) / (v2ln.t[1] - v2ln.t[0]) * v2ln.w; }
static float v2_py(float y) { return (v2ln.t[2] - y) / (v2ln.t[2] - v2ln.t[3]) * v2ln.h; }
static void v2_frame(float l, float r, float u, float d, float th) { float a = v2_px(l), b = v2_px(r), e = v2_py(u), f = v2_py(d); v2_box(a, e, b, e + th); v2_box(a, f - th, b, f); v2_box(a, e, a + th, f); v2_box(b - th, e, b, f); }
static void v2_paint(ID3D12GraphicsCommandList *c, D3D12_CPU_DESCRIPTOR_HANDLE h, float r, float g, float b) { float q[4] = { r, g, b, 1 }; int i; for (i = 0; i < v2ln.n; i++) ID3D12GraphicsCommandList_ClearRenderTargetView(c, h, q, 1, v2ln.r + i); v2ln.n = 0; } /* one at a time: the NVIDIA driver crashes with 64 in one call (stack overrun in nvwgf2umx.dll) */
static void v2_lines(ID3D12GraphicsCommandList *c, int k, ID3D12Resource **foc, ID3D12Resource **per, int w, int h, int srgb) {
    static ID3D12DescriptorHeap *hp; int e, i, j, s = g_pnSel, all = s < P_QW || s > P_QDEP; if (s == P_QOUT) return;
    if (!hp) { D3D12_DESCRIPTOR_HEAP_DESC q = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, V2_F * 4, 0, 0 }; if (FAILED(ID3D12Device_CreateDescriptorHeap(F2.dv, &q, &IID_ID3D12DescriptorHeap, (void **)&hp))) { hp = NULL; return; } }
    for (e = 0; e < 2; e++) {
        float full[4], cur[4], nw[4], cx, cy; for (j = 0; j < 4; j++) { full[j] = tanf(V.eyeFov[e][j]); cur[j] = tanf(V.view[e].fov[j]); } cx = (cur[0] + cur[1]) / 2; cy = (cur[2] + cur[3]) / 2;
        { float zx = (full[1] - full[0]) * v2s.fw / 100, zy = (full[2] - full[3]) * v2s.fh / 100; nw[0] = cx - zx / 2; nw[3] = cy - zy / 2; if (nw[0] > full[1] - zx) nw[0] = full[1] - zx; if (nw[0] < full[0]) nw[0] = full[0]; if (nw[3] > full[2] - zy) nw[3] = full[2] - zy; if (nw[3] < full[3]) nw[3] = full[3]; nw[1] = nw[0] + zx; nw[2] = nw[3] + zy; }
        for (i = 0; i < 2; i++) { /* 0: the sharp picture, 1: the surroundings */
            D3D12_CPU_DESCRIPTOR_HANDLE rt = v2_cpu(hp, k * 4 + e * 2 + i, F2.inc); D3D12_RENDER_TARGET_VIEW_DESC vd = { srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RTV_DIMENSION_TEXTURE2D }; ID3D12Device_CreateRenderTargetView(F2.dv, (i ? per : foc)[e], &vd, rt);
            memcpy(v2ln.t, i ? full : cur, sizeof cur); v2ln.w = w; v2ln.h = h; v2ln.n = 0; float th = i ? 2 : 3, m = i ? 0 : (float)(V2_INSET + 1), px = (v2ln.t[1] - v2ln.t[0]) / w, py = (v2ln.t[2] - v2ln.t[3]) / h;
            if (s == P_QW || s == P_QH || all) if (v2s.fw != V.fw || v2s.fh != V.fh) { v2_frame(nw[0], nw[1], nw[2], nw[3], th); v2_paint(c, rt, 1, .5f, 0); }
            if (i) continue;
            if (s != P_QEDGE) { v2_frame(cur[0] + m * px, cur[1] - m * px, cur[2] - m * py, cur[3] + m * py, th); v2_paint(c, rt, .15f, 1, .35f); }
            if (s == P_QEDGE || s == P_QUP || all) { float ed = (v2s.edge < 3 ? 3 : v2s.edge) / 100.f, ax = ed * w + 4, ay = ed * h + 4; if (s == P_QEDGE) v2_frame(cur[0] + m * px, cur[1] - m * px, cur[2] - m * py, cur[3] + m * py, th); v2_frame(cur[0] + ax * px, cur[1] - ax * px, cur[2] - ay * py, cur[3] + ay * py, th); v2_paint(c, rt, 1, .85f, .1f); }
            if (s == P_QDZ || s == P_QUP || all) {
                float gy = cy - tanf(v2s.up / 57.29578f), r = tanf(v2s.dz / 573.f); /* the gaze, without the shift */ for (j = 0; j < 64 && r > 0 && s != P_QUP && g_fovEye; j++) { float a = j * .0981748f, x = v2_px(cx + r * cosf(a)), y = v2_py(gy + r * sinf(a)); v2_box(x - 2, y - 2, x + 2, y + 2); } v2_paint(c, rt, .2f, .6f, 1);
                if ((g_gazeOk || !g_fovEye) && g_gaze[2] < -.2f && v2c[2] < -.2f) { float x = v2_px(cx + g_gaze[0] / -g_gaze[2] - v2c[0] / -v2c[2]), y = v2_py(gy + g_gaze[1] / -g_gaze[2] - v2c[1] / -v2c[2]); v2_box(x - 5, y - 5, x + 5, y + 5); v2_paint(c, rt, 1, .1f, .05f); }
            }
            if (s == P_QDEP) { float x = v2_px(cx), y = v2_py(cy - tanf(v2s.up / 57.29578f)); v2_box(x - 40, y - 2, x + 40, y + 2); v2_box(x - 2, y - 40, x + 2, y + 40); v2_paint(c, rt, 1, 1, 1); }
        }
    }
}
static int v2_mix(ID3D12Resource **foc, ID3D12Resource **per, uint32_t w, uint32_t h, float edge, int fade) { /* foc: Fokusbilder, per: Umgebungsbilder (nur fuer Bilder zum Nachsehen). Alle im Zustand RENDER_TARGET und danach wieder. */
    int k, i; if (!F2.st) { F2.st = v2_mix_init(); logf_("V2: soft edge %s", F2.st > 0 ? "ready" : "NOT possible"); } if (F2.st < 0) return 0;
    uint64_t done = ID3D12Fence_GetCompletedValue(F2.fe); for (k = 0; k < V2_F; k++) if (F2.need[k] <= done) break; if (k == V2_F) return 0;
    D3D12_RESOURCE_DESC rd; ((D3D12_RESOURCE_DESC *(STDMETHODCALLTYPE *)(ID3D12Resource *, D3D12_RESOURCE_DESC *))foc[0]->lpVtbl->GetDesc)(foc[0], &rd); v2_runtime(); int srgb = !v2pimax || rd.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; { static LONG o; if (!o++) logf_("V2: soft edge on image format %u", rd.Format); }
    ID3D12GraphicsCommandList *c = F2.cl[k]; if (FAILED(ID3D12CommandAllocator_Reset(F2.al[k])) || FAILED(ID3D12GraphicsCommandList_Reset(c, F2.al[k], F2.ps[srgb]))) return 0;
    v2_blink_copy(c, foc, per, w, h, srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM); ID3D12GraphicsCommandList_SetPipelineState(c, F2.ps[srgb]);
    D3D12_VIEWPORT vp_ = { 0, 0, (float)w, (float)h, 0, 1 }; D3D12_RECT sr = { 0, 0, (LONG)w, (LONG)h }; float q[5] = { (float)w, (float)h, edge, srgb && v2pimax ? 2.2f : 1.f, v2round ? 1.f : 0.f };
    ID3D12GraphicsCommandList_SetGraphicsRootSignature(c, F2.rs); ID3D12GraphicsCommandList_RSSetViewports(c, 1, &vp_); ID3D12GraphicsCommandList_RSSetScissorRects(c, 1, &sr); ID3D12GraphicsCommandList_IASetPrimitiveTopology(c, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(c, 0, 5, q, 0);
    for (i = 0; fade && i < 2; i++) {
        D3D12_CPU_DESCRIPTOR_HANDLE r = v2_cpu(F2.rtv, k * 2 + i, F2.inc); D3D12_RENDER_TARGET_VIEW_DESC vd = { srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RTV_DIMENSION_TEXTURE2D };
        ID3D12Device_CreateRenderTargetView(F2.dv, foc[i], &vd, r); ID3D12GraphicsCommandList_OMSetRenderTargets(c, 1, &r, FALSE, NULL); ID3D12GraphicsCommandList_DrawInstanced(c, 3, 1, 0, 0);
    }
    if (g_pn && g_page == 0) v2_lines(c, k, foc, per, (int)w, (int)h, srgb);
    int shot = v2_shot_copy(c, foc, per, w, h);
    if (FAILED(ID3D12GraphicsCommandList_Close(c))) { F2.st = -1; return 0; }
    ID3D12CommandList *l = (ID3D12CommandList *)c; ID3D12CommandQueue_ExecuteCommandLists(g_queue, 1, &l); F2.need[k] = ++F2.v; ID3D12CommandQueue_Signal(g_queue, F2.fe, F2.v); v2_blink_go(F2.v); if (shot) v2_shot_go(F2.v); return 1;
}
static ID3D12Resource *v2_image(uint8_t *s) { /* aktuelles Bild, nur wenn Klasse und Zustand stimmen */
    uint8_t *im = *(uint8_t **)(s + 0x38), *tx = V2M(s, 0x30, uint8_t *(*)(void *))(s); uint32_t ix = *(uint32_t *)(s + 0x30); size_t n = im ? (size_t)(*(uint8_t **)(s + 0x40) - im) / 0x18 : 0;
    if (!tx || ix >= n || *(uint8_t **)tx != V.base + 0x251B3B0) return NULL; const uint32_t *state = *(uint32_t **)(tx + 0x78); ID3D12Resource *t = *(ID3D12Resource **)(im + ix * 0x18 + 0x10);
    if (!t || !state || *state != D3D12_RESOURCE_STATE_RENDER_TARGET) { static LONG c; if (c++ < 5) logf_("V2: soft edge skipped, image state %u", state ? *state : ~0u); return NULL; }
    D3D12_RESOURCE_DESC d; ((D3D12_RESOURCE_DESC *(STDMETHODCALLTYPE *)(ID3D12Resource *, D3D12_RESOURCE_DESC *))t->lpVtbl->GetDesc)(t, &d); if (d.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) { static LONG c; if (c++ < 2) logf_("V2: soft edge not possible, images cannot be read"); return NULL; }
    return t;
}
#include "v2j.h"
static void v2_place(const float *a, const float *f, float *m) { /* Winkel links, rechts, oben, unten */
    float l = tanf(a[0]), r = tanf(a[1]), u = tanf(a[2]), d = tanf(a[3]); m[0] = (tanf(f[0]) - l) / (r - l); m[1] = (u - tanf(f[2])) / (u - d); m[2] = (tanf(f[1]) - tanf(f[0])) / (r - l); m[3] = (tanf(f[2]) - tanf(f[3])) / (u - d);
}
static int v2_soft(void) { /* alle Bilder sind fertig beauftragt und noch nicht freigegeben */
    ID3D12Resource *f[2], *p[2]; int i; if (!V.fade || !v2sh[0x40] || !v2sh[0x41]) return 0;
    for (i = 0; i < 2; i++) { if (!V.eyeW[i] || !(f[i] = v2_image(V.sc[i])) || !(p[i] = v2_image(V.eyeW[i]))) return 0; }
    v2_grade(f, p); mon_compose(f, p);
    if (flat_want()) { if (g_pn && g_page == 0) v2_mix(f, p, V.w, V.h, 0, 0); if (flat_compose(f, p)) return 0; } /* only the lines, the edge gets soft when the two are put together */
    return v2_mix(f, p, V.w, V.h, (v2s.edge < 3 ? 3 : v2s.edge) / 100.f, 1);
}
static void v2_releasing(XrHandle sc) { /* before the first picture of the surroundings is given back: soften the edge of the sharp ones */
    if (V.ok && V.acq && !V.mixed && V.eyeW[0] && V.eyeW[1] && (sc == V2M(V.eyeW[0], 0x28, XrHandle (*)(void *))(V.eyeW[0]) || sc == V2M(V.eyeW[1], 0x28, XrHandle (*)(void *))(V.eyeW[1]))) { V.mixed = 1; V.alpha = v2_soft() ? 2 : 0; }
}

/* ---------- Zeitmesser des Spiels: 66 Arbeitsschritte, je 278h Bytes, Verlauf der letzten 128 Bilder ab +10h ---------- */
#define V2_PROF 0x2CD3240u
static int v2profOn;
static void v2_prof(int on) { v2profOn = on; }
static void v2_prof_tick(void) { /* das Spiel misst, solange jemand liest; hoechstens 256 Marken je Bild, daher ohne die vielen MDI-Schritte */
    static int thin, seen; uint8_t *p = V.base ? V.base + V2_PROF : NULL; int i; uint32_t s, n = 0; if (!p || !v2profOn || !*(void **)(p + 0x278)) return;
    if (!thin) { for (i = 0; i < 66 && (i < 61 || !*(uint32_t *)(p + i * 0x278 + 0x21C)); i++) ; if (i == 66) { thin = 1; for (i = 61; i < 66; i++) *(void **)(p + i * 0x278) = NULL; } }
    s = *(uint32_t *)(p + 0xAEB8); if (thin && s < 3 && ++seen == 200) { for (i = 0; i < 66; i++) n += *(uint32_t *)(p + i * 0x278 + 0x268 + 4 * s); logf_("V2 game timer: %u marks per frame (limit 256)", n * 2); }
    *(uint32_t *)(p + 0xAEC0) = *(uint32_t *)(p + 0xAEBC);
}
static void v2_prof_report(void) {
    uint8_t *p = V.base ? V.base + V2_PROF : NULL; if (!p || !*(void **)(p + 0x278) || !*(uint32_t *)(p + 0xAEBC)) return;
    uint32_t cur = *(uint32_t *)(p + 0xAEBC) & 127; double m[66], sum = 0, unit; int i, k, n; char line[900]; int len = 0;
    for (i = 0; i < 66; i++) { const uint32_t *r = (uint32_t *)(p + i * 0x278 + 0x10); double s = 0; n = 0; for (k = 0; k < 128; k++) { uint32_t age = (cur - k) & 127; if (age >= 8 && age < 108 && r[k] < 0x7FFFFFFF) { s += r[k]; n++; } } m[i] = n ? s / n : 0; if (*(void **)(p + i * 0x278) && *(uint32_t *)(p + i * 0x278 + 0x214) == 1) sum += m[i]; }
    unit = 1e3;
    logf_("V2 game timer (phase %d): sum of top level %.2f ms, outside model %d", V.phase, sum / unit, (int)v2outer);
    for (k = 0; k < 66; k++) {
        int b = 0; for (i = 1; i < 66; i++) if (m[i] > m[b]) b = i; if (m[b] / unit < 0.02 || m[b] <= 0) break;
        const char *nm = *(const char **)(p + b * 0x278); if (nm) { len += snprintf(line + len, sizeof line - len, "%s%s %.2f(d%u #%d x%u)", len ? " | " : "   ", nm, m[b] / unit, *(uint32_t *)(p + b * 0x278 + 0x214), b, *(uint32_t *)(p + b * 0x278 + 0x268 + 4 * (*(uint32_t *)(p + 0xAEB8) & 1))); if (len > 700) { logf_("%s", line); len = 0; } } m[b] = -1;
    }
    if (len) logf_("%s", line);
}
/* Takt und Auslastung der Grafikkarte, nur lesend ueber die NVIDIA-Bibliothek */
static void v2_nvml(void) {
    typedef struct { unsigned gpu, mem; } Ut; static int st; static void *dev; static int (*clk)(void *, int, unsigned *), (*ut)(void *, Ut *), (*pw)(void *, unsigned *); static LONG64 last; LONG64 t = now(); unsigned c = 0, w = 0; Ut u = { 0 };
    if (st < 0 || t - last < 5 * g_freq) return; last = t;
    if (!st) { HMODULE h = LoadLibraryExW(L"nvml.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32); int (*in)(void) = h ? (int (*)(void))GetProcAddress(h, "nvmlInit_v2") : NULL, (*gd)(unsigned, void **) = h ? (int (*)(unsigned, void **))GetProcAddress(h, "nvmlDeviceGetHandleByIndex_v2") : NULL;
        if (h) { *(void **)&clk = (void *)GetProcAddress(h, "nvmlDeviceGetClockInfo"); *(void **)&ut = (void *)GetProcAddress(h, "nvmlDeviceGetUtilizationRates"); *(void **)&pw = (void *)GetProcAddress(h, "nvmlDeviceGetPowerUsage"); }
        st = in && gd && clk && ut && pw && !in() && !gd(0, &dev) ? 1 : -1; if (st < 0) return; }
    clk(dev, 0, &c); ut(dev, &u); pw(dev, &w); if (V.stereo > 0) logf_("V2 graphics card: %u MHz, %u %% busy, %u W | gaze lost %d, frozen %d of %d, focus moved %d times, looking at %.1f m", c, u.gpu, w / 1000, v2gazeLost, v2gazeFroz, v2gazeN, v2moves, v2dpt > .01f ? 1 / v2dpt : 99.9f);
}
