/* ---- The picture on the monitor ----
 * In VR the game shows the picture of the left eye in its window, as a whole, with black bars beside it (OpenXRDisplay, 141255BD0). For most headsets that is nearly a square: not nice
 * for streams and videos. Offered instead: fill the window, the picture loses something at the top and at the bottom. The game takes the shape from the size of the picture in pixels;
 * with quad views that is wrong and shows the surroundings only, so the shape is taken from the field of view, and the sharp part is put in before the game copies the picture. */
static uint8_t *(*g_monMgr)(void); static volatile LONG g_monSeen; /* frame in which the game last filled its window */
static void mon_fit(float *cb, void *src, void *dst, const uint8_t *o) { /* place of the picture in the window: left, top, width, height; 0..1 */
    float sw = (float)V2M(src, 0x20, V2Fu)(src), sh = (float)V2M(src, 0x28, V2Fu)(src), dw = (float)V2M(dst, 8, V2Fu)(dst), dh = (float)V2M(dst, 0x10, V2Fu)(dst), a, x = 1, y = 1, u = 0.5f; (void)o; if (sw < 1) sw = 1; if (sh < 1) sh = 1; if (dw < 1) dw = 1; if (dh < 1) dh = 1; a = sw / sh;
    int menu = g_monMgr()[0x4A]; if (!menu && g_view[0].ok) { const float *t = g_view[0].t; float w = t[1] - t[0], h = t[2] - t[3]; if (w > 0.1f && h > 0.1f && w / h > 0.3f && w / h < 4) a = w / h; }
    float r = a * dh / dw; if (r < 1) x = r; else y = 1 / r; /* the whole picture */
    if (!menu && g_monS[0]) { if (r < 1) { x = 1; y = 1 / r; u = 0.5f - g_monS[1] / 200.f; } else { x = r; y = 1; } }
    cb[0] = (1 - x) / 2; cb[1] = (1 - y) * u; cb[2] = x; cb[3] = y;
    { static float was; static LONG n; if (!menu && fabsf(was - x * 10 - y) > 0.01f && n++ < 20) { was = x * 10 + y; logf_("Monitor: window %.0fx%.0f, picture %.0fx%.0f, field of view %.2f : 1, shown with %.2f x %.2f of the window", dw, dh, sw, sh, a, x, y); } }
}
static int patch_monitor(void) {
    static const uint8_t p[] = { 0xF3,0x0F,0x11,0x13, 0x41,0x8B,0xD4, 0xF3,0x0F,0x11,0x43,0x04, 0x48,0x8B,0xCD, 0xF3,0x0F,0x11,0x73,0x08, 0xF3,0x0F,0x11,0x4B,0x0C, 0x48,0x8B,0x45,0x00, 0x4D,0x8B,0x87,0x10,1,0,0, 0xFF,0x90,0xA8,0,0,0 }, m[] = { 0x48,0x83,0xEC,0x28, 0xE8 };
    uint8_t *base = (uint8_t *)GetModuleHandleW(NULL), *c = code_find(p, sizeof p), *t = NULL, *a, q[25] = { 0x48,0x89,0xD9, 0x48,0x89,0xF2, 0x4D,0x89,0xF0, 0x4D,0x89,0xF9, 0xE8,0,0,0,0, 0x41,0x8B,0xD4, 0x48,0x8B,0xCD, 0x66,0x90 }; /* mon_fit(rbx, rsi, r14, r15); then edx, rcx as before */
    void *f = (void *)mon_fit; DWORD old; int32_t d; int i; if (!c || memcmp(base + 0x12565C0, m, sizeof m)) return 0; memcpy(&d, base + 0x12565C5, 4); *(void **)&g_monMgr = base + 0x12565C9 + d;
    for (a = (uint8_t *)((uintptr_t)base & ~0xFFFFull) - 0x100000; !t && base - a < 0x60000000 && a > (uint8_t *)0x100000; a -= 0x100000) t = VirtualAlloc(a, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!t) return 0; memcpy(t, "\xFF\x25\0\0\0\0", 6); memcpy(t + 6, &f, 8); if (!VirtualProtect(t, 4096, PAGE_EXECUTE_READ, &old) || !VirtualProtect(c, sizeof q, PAGE_EXECUTE_READWRITE, &old)) return 0;
    d = (int32_t)(t - (c + 17)); memcpy(q + 13, &d, 4); for (i = 0; i < (int)sizeof q; i++) c[i] = q[i]; VirtualProtect(c, sizeof q, old, &old); FlushInstructionCache(GetCurrentProcess(), c, sizeof q); return 1;
}
/* ---- Quad views: surroundings and sharp part in one picture ---- */
static const char g_monHlsl[] =
"Texture2D<float4> P:register(t0),F:register(t1);SamplerState L:register(s0);cbuffer C:register(b0){float4 r;float4 e;};" /* r: place of the sharp part; e: width of its edge, outermost points */
"void V(uint i:SV_VertexID,out float4 p:SV_Position,out float2 u:U){u=float2((i<<1)&2,i&2);p=float4(u*float2(2,-2)+float2(-1,1),0,1);}"
"float3 S(Texture2D<float4> t,float2 u,float2 x,float2 y){return .25*(t.SampleLevel(L,u+.25*x+.25*y,0).rgb+t.SampleLevel(L,u-.25*x+.25*y,0).rgb+t.SampleLevel(L,u+.25*x-.25*y,0).rgb+t.SampleLevel(L,u-.25*x-.25*y,0).rgb);}"
"float4 M(float4 p:SV_Position,float2 u:U):SV_Target{float2 f=(u-r.xy)/r.zw,x=ddx(u),y=ddy(u);float3 c=S(P,u,x,y);float2 d=saturate((min(f,1-f)-e.zw)/e.xy);float a=d.x*d.y;a=a*a*(3-2*a);if(a>0)c=lerp(c,S(F,f,x/r.zw,y/r.zw),a);return float4(c,1);}";
static struct { volatile LONG st; void *sc; XrHandle sess; uint32_t w, h; LONG fn; ID3D12Device *dv; ID3D12RootSignature *rs; ID3D12PipelineState *ps; ID3D12DescriptorHeap *rtv, *srv; UINT ir, is; ID3D12Fence *fe; uint64_t v; struct { ID3D12CommandAllocator *a; ID3D12GraphicsCommandList *l; uint64_t v; } c[V2_F]; } M9;
static void mon_init(void) { /* log thread */
    LONG st = -1; void *sig = NULL, *err = NULL, *co[2] = { 0 }; const char *why = "device"; int i; typedef HRESULT (WINAPI *PC)(const void *, SIZE_T, const char *, const void *, void *, const char *, const char *, UINT, UINT, void **, void **); typedef HRESULT (WINAPI *PS)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, void **, void **);
    HMODULE l = LoadLibraryW(L"d3dcompiler_47.dll"), d12 = GetModuleHandleW(L"d3d12.dll"); PC dc = l ? (PC)GetProcAddress(l, "D3DCompile") : NULL; PS ds = d12 ? (PS)GetProcAddress(d12, "D3D12SerializeRootSignature") : NULL;
    if (g_queue && SUCCEEDED(ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&M9.dv)) && M9.dv) do {
        why = "compiler"; if (!dc || !ds) break; for (i = 0; i < 2; i++) if (FAILED(dc(g_monHlsl, sizeof g_monHlsl - 1, NULL, NULL, NULL, i ? "M" : "V", i ? "ps_5_0" : "vs_5_0", 1 << 15, 0, &co[i], &err)) || !co[i]) { if (err) logf_("Monitor: %.300s", (const char *)ID3D10Blob_GetBufferPointer((ID3D10Blob *)err)); break; } if (i < 2) break;
        D3D12_DESCRIPTOR_RANGE rg = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 0, 0, 0 }; D3D12_ROOT_PARAMETER rp[2]; memset(rp, 0, sizeof rp); rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[0].DescriptorTable.NumDescriptorRanges = 1; rp[0].DescriptorTable.pDescriptorRanges = &rg; rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[1].Constants.Num32BitValues = 8;
        D3D12_STATIC_SAMPLER_DESC sm = { .Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT, .AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER, .MaxLOD = 1 }; D3D12_ROOT_SIGNATURE_DESC rd = { 2, rp, 1, &sm, D3D12_ROOT_SIGNATURE_FLAG_NONE };
        why = "root signature"; if (FAILED(ds(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, NULL)) || !sig || FAILED(ID3D12Device_CreateRootSignature(M9.dv, 0, ID3D10Blob_GetBufferPointer((ID3D10Blob *)sig), ID3D10Blob_GetBufferSize((ID3D10Blob *)sig), &IID_ID3D12RootSignature, (void **)&M9.rs))) break;
        why = "pipeline"; D3D12_GRAPHICS_PIPELINE_STATE_DESC p; memset(&p, 0, sizeof p); p.pRootSignature = M9.rs; p.VS.pShaderBytecode = ID3D10Blob_GetBufferPointer((ID3D10Blob *)co[0]); p.VS.BytecodeLength = ID3D10Blob_GetBufferSize((ID3D10Blob *)co[0]); p.PS.pShaderBytecode = ID3D10Blob_GetBufferPointer((ID3D10Blob *)co[1]); p.PS.BytecodeLength = ID3D10Blob_GetBufferSize((ID3D10Blob *)co[1]);
        p.BlendState.RenderTarget[0].RenderTargetWriteMask = 15; p.SampleMask = ~0u; p.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; p.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; p.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; p.NumRenderTargets = 1; p.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; p.SampleDesc.Count = 1; if (FAILED(ID3D12Device_CreateGraphicsPipelineState(M9.dv, &p, &IID_ID3D12PipelineState, (void **)&M9.ps))) break;
        why = "memory"; D3D12_DESCRIPTOR_HEAP_DESC hd = { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2 * V2_F, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 }, hr = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, V2_F, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
        if (FAILED(ID3D12Device_CreateDescriptorHeap(M9.dv, &hd, &IID_ID3D12DescriptorHeap, (void **)&M9.srv)) || FAILED(ID3D12Device_CreateDescriptorHeap(M9.dv, &hr, &IID_ID3D12DescriptorHeap, (void **)&M9.rtv)) || FAILED(ID3D12Device_CreateFence(M9.dv, 0, 0, &IID_ID3D12Fence, (void **)&M9.fe))) break;
        M9.is = ID3D12Device_GetDescriptorHandleIncrementSize(M9.dv, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); M9.ir = ID3D12Device_GetDescriptorHandleIncrementSize(M9.dv, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        for (i = 0; i < V2_F; i++) { if (FAILED(ID3D12Device_CreateCommandAllocator(M9.dv, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&M9.c[i].a)) || FAILED(ID3D12Device_CreateCommandList(M9.dv, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, M9.c[i].a, NULL, &IID_ID3D12GraphicsCommandList, (void **)&M9.c[i].l))) break; ID3D12GraphicsCommandList_Close(M9.c[i].l); }
        if (i == V2_F) st = 1;
    } while (0);
    for (i = 0; i < 2; i++) if (co[i]) ID3D10Blob_Release((ID3D10Blob *)co[i]); if (sig) ID3D10Blob_Release((ID3D10Blob *)sig); if (err) ID3D10Blob_Release((ID3D10Blob *)err);
    if (st > 0) logf_("Monitor: sharp part ready"); else logf_("Monitor: sharp part NOT possible (%s)", why); InterlockedExchange(&M9.st, st);
}
static int mon_wanted(void) { return g_monOk && g_monS[2] && g_fn - g_monSeen < 10; }
static void mon_ensure(uint8_t *o) { /* start of a frame with quad views: the picture for the monitor, made with the class of the game like all the others */
    int k; void *e = *(void **)(o + 0xF0), *s; XrHandle ses = *(XrHandle *)(*(uint8_t **)(o + 0x10) + 0x80), hd = V2M(e, 0x28, XrHandle (*)(void *))(e); if (M9.st <= 0 || !mon_wanted()) return;
    float a = (tanf(V.eyeFov[0][1]) - tanf(V.eyeFov[0][0])) / (tanf(V.eyeFov[0][2]) - tanf(V.eyeFov[0][3])); if (!(a > 0.3f && a < 4)) return; uint32_t w = (uint32_t)(sqrtf(3.6e6f * a) / 4) * 4, h = (uint32_t)(w / a / 4 + 0.5f) * 4;
    if (M9.sc && M9.sess == ses && M9.w == w && M9.h == h) return; for (k = 0; k < v2nfmt; k++) if (v2fmt[k].sc == hd) break; if (k == v2nfmt || v2fmt[k].fmt != 29) { M9.st = -1; logf_("Monitor: sharp part NOT possible (format)"); return; }
    if (M9.sc) { v2_retire(M9.sc); M9.sc = NULL; } if (!(s = ((void *(*)(size_t))(V.base + 0x1B124D4))(0x68))) return; ((void *(*)(void *, void *))(V.base + 0x1345520))(s, *(void **)((uint8_t *)e + 8));
    if (!V2M(s, 8, V2Fcreate)(s, ses, 29, w, h, 1, "xrMonitor")) { v2_kill(s); M9.st = -1; logf_("Monitor: sharp part NOT possible (picture)"); return; }
    M9.sc = s; M9.sess = ses; M9.w = w; M9.h = h; M9.fn = g_fn - 100; logf_("Monitor: own picture %ux%u for the window", w, h);
}
static void mon_free(void) { if (M9.sc) { void *s = M9.sc; M9.sc = NULL; v2_retire(s); } }
/* The class of the game only hands out a picture between acquire and release, so ours stays acquired until the next one is due. The window is filled before the game gives back the
 * pictures of the eyes, that is before the new one is put together: the monitor is one frame behind. The state is tracked by the game, and after the window it is not a render target. */
static ID3D12Resource *mon_image(uint8_t *s, uint32_t **state) {
    uint8_t *im = *(uint8_t **)(s + 0x38), *tx = V2M(s, 0x30, uint8_t *(*)(void *))(s); uint32_t ix = *(uint32_t *)(s + 0x30); size_t n = im ? (size_t)(*(uint8_t **)(s + 0x40) - im) / 0x18 : 0; if (!tx || ix >= n || *(uint8_t **)tx != V.base + 0x251B3B0) return NULL;
    *state = *(uint32_t **)(tx + 0x78); return *state ? *(ID3D12Resource **)(im + ix * 0x18 + 0x10) : NULL;
}
static void mon_compose(ID3D12Resource *f, ID3D12Resource *p) { /* f: sharp part, p: surroundings, both of the left eye, complete and still in the state RENDER_TARGET, the edge not softened yet */
    int k; if (M9.st <= 0 || !M9.sc || !mon_wanted()) return; uint64_t done = ID3D12Fence_GetCompletedValue(M9.fe); for (k = 0; k < V2_F && M9.c[k].v > done; k++) ; if (k == V2_F) return;
    if (((uint8_t *)M9.sc)[0x2D]) V2M(M9.sc, 0x20, void (*)(void *))(M9.sc); /* the one before */
    if (!V2M(M9.sc, 0x10, uint8_t (*)(void *))(M9.sc) || !V2M(M9.sc, 0x18, uint8_t (*)(void *))(M9.sc)) { M9.st = -1; mon_free(); logf_("Monitor: no picture, sharp part switched off"); return; }
    uint32_t *state = NULL; ID3D12Resource *t = mon_image(M9.sc, &state), *r[2] = { p, f }; ID3D12GraphicsCommandList *c = M9.c[k].l; int i, ok = 0;
    if (t && SUCCEEDED(ID3D12CommandAllocator_Reset(M9.c[k].a)) && SUCCEEDED(ID3D12GraphicsCommandList_Reset(c, M9.c[k].a, M9.ps))) {
        D3D12_RESOURCE_BARRIER b[2]; D3D12_CPU_DESCRIPTOR_HANDLE rt = v2_cpu(M9.rtv, k, M9.ir); D3D12_GPU_DESCRIPTOR_HANDLE g; ((void (STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_GPU_DESCRIPTOR_HANDLE *))M9.srv->lpVtbl->GetGPUDescriptorHandleForHeapStart)(M9.srv, &g); g.ptr += (UINT64)(2 * k) * M9.is;
        for (i = 0; i < 2; i++) { D3D12_SHADER_RESOURCE_VIEW_DESC v = { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, D3D12_SRV_DIMENSION_TEXTURE2D, D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING }; v.Texture2D.MipLevels = 1; ID3D12Device_CreateShaderResourceView(M9.dv, r[i], &v, v2_cpu(M9.srv, 2 * k + i, M9.is)); v2_barrier(b + i, r[i], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); }
        D3D12_RENDER_TARGET_VIEW_DESC vd = { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, D3D12_RTV_DIMENSION_TEXTURE2D }; ID3D12Device_CreateRenderTargetView(M9.dv, t, &vd, rt); ID3D12GraphicsCommandList_ResourceBarrier(c, 2, b); if (*state != D3D12_RESOURCE_STATE_RENDER_TARGET) { v2_barrier(b, t, *state, D3D12_RESOURCE_STATE_RENDER_TARGET); ID3D12GraphicsCommandList_ResourceBarrier(c, 1, b); }
        float ed = (v2s.edge < 3 ? 3 : v2s.edge) / 100.f, q[8]; v2_place(V.eyeFov[0], V.view[0].fov, q); q[4] = q[5] = ed; q[6] = (float)V2_INSET / V.w; q[7] = (float)V2_INSET / V.h; D3D12_VIEWPORT vp_ = { 0, 0, (float)M9.w, (float)M9.h, 0, 1 }; D3D12_RECT sr = { 0, 0, (LONG)M9.w, (LONG)M9.h };
        ID3D12GraphicsCommandList_SetDescriptorHeaps(c, 1, &M9.srv); ID3D12GraphicsCommandList_SetGraphicsRootSignature(c, M9.rs); ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(c, 0, g); ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(c, 1, 8, q, 0); ID3D12GraphicsCommandList_RSSetViewports(c, 1, &vp_); ID3D12GraphicsCommandList_RSSetScissorRects(c, 1, &sr);
        ID3D12GraphicsCommandList_IASetPrimitiveTopology(c, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ID3D12GraphicsCommandList_OMSetRenderTargets(c, 1, &rt, FALSE, NULL); ID3D12GraphicsCommandList_DrawInstanced(c, 3, 1, 0, 0);
        for (i = 0; i < 2; i++) v2_barrier(b + i, r[i], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET); ID3D12GraphicsCommandList_ResourceBarrier(c, 2, b);
        if (SUCCEEDED(ID3D12GraphicsCommandList_Close(c))) { ID3D12CommandList *l = (ID3D12CommandList *)c; ID3D12CommandQueue_ExecuteCommandLists(g_queue, 1, &l); M9.c[k].v = ++M9.v; ID3D12CommandQueue_Signal(g_queue, M9.fe, M9.v); *state = D3D12_RESOURCE_STATE_RENDER_TARGET; ok = 1; } else M9.st = -1;
    }
    if (ok) M9.fn = g_fn; { static LONG n; if (!ok && n++ < 5) logf_("Monitor: sharp part left out, picture %p, state %x", (void *)t, state ? *state : 0); }
}
static void v2_monitor(void *obj, void *rd) { /* the game copies the picture of the left eye into its window */
    uint8_t *o = obj; void *was = *(void **)(o + 0xF0); int own = o != v2sh && V.four && M9.sc && g_fn - M9.fn <= 2 && V2M(M9.sc, 0x30, void *(*)(void *))(M9.sc); g_monSeen = g_fn; if (own) *(void **)(o + 0xF0) = M9.sc; ((void (*)(void *, void *))v2o[0x40 / 8])(obj, rd); if (own) *(void **)(o + 0xF0) = was;
}
static void mon_work(void) { if (!M9.st && g_queue && V.four && mon_wanted()) mon_init(); } /* log thread */
