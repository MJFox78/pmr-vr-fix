/* One picture per eye for the headset.
 * Quad views hand in two projection layers: the surroundings and, on top, the sharp part. Pimax moves both in the same way when the head turns. SteamVR shows only the first one as the
 * scene and treats the second one like an overlay, so it does not stay in its place while the head moves. For SteamVR both are therefore put together here, in full size, and the
 * headset gets a single layer as with two pictures. The size is chosen so that every point of the sharp part lands on exactly one point: nothing gets blurred.
 * [QuadViews] OneLayer: 0 = never, 1 = always, 2 = only with SteamVR. */
static const char g_flatHlsl[] =
"Texture2D<float4> P:register(t0),F:register(t1);SamplerState L:register(s0);"
"cbuffer C:register(b0){float4 o,p,e;};" /* o: place of the sharp part, 1 / its size; p: point -> place in the surroundings; e: width of the soft edge, outermost points */
"void V(uint i:SV_VertexID,out float4 q:SV_Position){float2 u=float2((i<<1)&2,i&2);q=float4(u*float2(2,-2)+float2(-1,1),0,1);}"
"float4 M(float4 x:SV_Position):SV_Target{float3 c=P.SampleLevel(L,x.xy*p.xy+p.zw,0).rgb;float2 f=(x.xy-o.xy)*o.zw,k=saturate((min(f,1-f)-e.zw)/e.xy);float a=k.x*k.y;a=a*a*(3-2*a);if(a>0)c=lerp(c,F.SampleLevel(L,f,0).rgb,a);return float4(c,1);}";
static struct { volatile LONG st; void *sc[2]; XrHandle sess; uint32_t w, h; LONG fn; float fov[2][4]; ID3D12Device *dv; ID3D12RootSignature *rs; ID3D12PipelineState *ps; ID3D12DescriptorHeap *srv, *rtv; UINT is, ir; ID3D12Fence *fe; uint64_t v; struct { ID3D12CommandAllocator *a; ID3D12GraphicsCommandList *l; uint64_t v; } c[V2_F]; } F9;
static int flat_want(void) { return v2s.one == 1 || (v2s.one == 2 && v2steam); }
static void flat_init(void) { /* log thread, compiling takes a moment */
    typedef HRESULT (WINAPI *PC)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **); typedef PFN_D3D12_SERIALIZE_ROOT_SIGNATURE PS; const char *why = "shader compiler"; int i; ID3DBlob *vs = NULL, *ps = NULL, *er = NULL, *sg = NULL;
    HMODULE l = LoadLibraryW(L"d3dcompiler_47.dll"), d12 = GetModuleHandleW(L"d3d12.dll"); PC dc = l ? (PC)GetProcAddress(l, "D3DCompile") : NULL; PS ds = d12 ? (PS)GetProcAddress(d12, "D3D12SerializeRootSignature") : NULL;
    if (!dc || !ds || FAILED(dc(g_flatHlsl, sizeof g_flatHlsl - 1, NULL, NULL, NULL, "V", "vs_5_0", 1 << 15, 0, &vs, &er)) || FAILED(dc(g_flatHlsl, sizeof g_flatHlsl - 1, NULL, NULL, NULL, "M", "ps_5_0", 1 << 15, 0, &ps, &er))) goto bad;
    why = "device"; if (FAILED(ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&F9.dv))) goto bad;
    { why = "pipeline"; D3D12_DESCRIPTOR_RANGE rg = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 0, 0, 0 }; D3D12_ROOT_PARAMETER rp[2]; memset(rp, 0, sizeof rp); rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[0].DescriptorTable.NumDescriptorRanges = 1; rp[0].DescriptorTable.pDescriptorRanges = &rg; rp[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
      rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[1].Constants.Num32BitValues = 12; rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL; D3D12_STATIC_SAMPLER_DESC sm = { .Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR, .AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS, .MaxLOD = 1e9f, .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL };
      D3D12_ROOT_SIGNATURE_DESC rd = { 2, rp, 1, &sm, 0 }; if (FAILED(ds(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sg, &er)) || FAILED(ID3D12Device_CreateRootSignature(F9.dv, 0, ID3D10Blob_GetBufferPointer(sg), ID3D10Blob_GetBufferSize(sg), &IID_ID3D12RootSignature, (void **)&F9.rs))) goto bad;
      D3D12_GRAPHICS_PIPELINE_STATE_DESC g; memset(&g, 0, sizeof g); g.pRootSignature = F9.rs; g.VS.pShaderBytecode = ID3D10Blob_GetBufferPointer(vs); g.VS.BytecodeLength = ID3D10Blob_GetBufferSize(vs); g.PS.pShaderBytecode = ID3D10Blob_GetBufferPointer(ps); g.PS.BytecodeLength = ID3D10Blob_GetBufferSize(ps);
      g.BlendState.RenderTarget[0].RenderTargetWriteMask = 15; g.SampleMask = ~0u; g.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; g.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; g.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; g.NumRenderTargets = 1; g.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; g.SampleDesc.Count = 1;
      if (FAILED(ID3D12Device_CreateGraphicsPipelineState(F9.dv, &g, &IID_ID3D12PipelineState, (void **)&F9.ps))) goto bad;
      why = "memory"; D3D12_DESCRIPTOR_HEAP_DESC hd = { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 4 * V2_F, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 }, hr = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 2 * V2_F, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
      if (FAILED(ID3D12Device_CreateDescriptorHeap(F9.dv, &hd, &IID_ID3D12DescriptorHeap, (void **)&F9.srv)) || FAILED(ID3D12Device_CreateDescriptorHeap(F9.dv, &hr, &IID_ID3D12DescriptorHeap, (void **)&F9.rtv)) || FAILED(ID3D12Device_CreateFence(F9.dv, 0, 0, &IID_ID3D12Fence, (void **)&F9.fe))) goto bad;
      F9.is = ID3D12Device_GetDescriptorHandleIncrementSize(F9.dv, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); F9.ir = ID3D12Device_GetDescriptorHandleIncrementSize(F9.dv, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
      for (i = 0; i < V2_F; i++) if (FAILED(ID3D12Device_CreateCommandAllocator(F9.dv, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&F9.c[i].a)) || FAILED(ID3D12Device_CreateCommandList(F9.dv, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, F9.c[i].a, F9.ps, &IID_ID3D12GraphicsCommandList, (void **)&F9.c[i].l)) || FAILED(ID3D12GraphicsCommandList_Close(F9.c[i].l))) goto bad; }
    logf_("Quad views: one picture per eye is ready"); InterlockedExchange(&F9.st, 1); return;
bad: InterlockedExchange(&F9.st, -1); logf_("Quad views: one picture per eye NOT possible (%s%s%s)", why, er ? ": " : "", er ? (const char *)ID3D10Blob_GetBufferPointer(er) : "");
}
static void flat_work(void) { if (!F9.st && g_queue && v2_active && V.four && flat_want()) flat_init(); } /* log thread */
static void flat_free(void) { int i; for (i = 0; i < 2; i++) if (F9.sc[i]) { void *s = F9.sc[i]; F9.sc[i] = NULL; v2_retire(s); } F9.w = F9.h = 0; }
static void flat_begin(uint8_t *o) { /* beginning of a frame with four pictures: full size pictures with the class of the game */
    if (!flat_want() || !V.fade) { if (F9.sc[0]) { flat_free(); logf_("Quad views: two layers again"); } return; } if (F9.st <= 0 || V.fw < 1 || V.fh < 1) return;
    XrHandle ses = *(XrHandle *)(*(uint8_t **)(o + 0x10) + 0x80); uint32_t w = (V.w * 100 + V.fw - 1) / V.fw, h = (V.h * 100 + V.fh - 1) / V.fh; int i; if (F9.sc[0] && F9.sc[1] && F9.sess == ses && F9.w == w && F9.h == h) return; flat_free();
    for (i = 0; i < 2; i++) { void *s = ((void *(*)(size_t))(V.base + 0x1B124D4))(0x68); if (!s) break; ((void *(*)(void *, void *))(V.base + 0x1345520))(s, *(void **)((uint8_t *)V.eye0 + 8));
        if (!V2M(s, 8, V2Fcreate)(s, ses, 29, w, h, 1, i ? "xrWholeRight" : "xrWholeLeft")) { v2_kill(s); break; } F9.sc[i] = s; }
    if (i < 2) { flat_free(); F9.st = -1; logf_("Quad views: one picture per eye NOT possible (%ux%u)", w, h); return; }
    F9.sess = ses; F9.w = w; F9.h = h; logf_("Quad views: one picture per eye for the headset, %ux%u", w, h);
}
static void flat_eye(int e, float *q) { /* constants of the shader and the field of view of the picture */
    float t[4], f[4], sx, sy, ox, oy, top, ed = (v2s.edge < 3 ? 3 : v2s.edge) / 100.f; int i; for (i = 0; i < 4; i++) { t[i] = tanf(V.eyeFov[e][i]); f[i] = tanf(V.view[e].fov[i]); }
    sx = (f[1] - f[0]) / V.w; sy = (f[2] - f[3]) / V.h; top = t[3] + F9.h * sy; ox = (f[0] - t[0]) / sx; oy = (top - f[2]) / sy; if (fabsf(ox - roundf(ox)) < .06f) ox = roundf(ox); if (fabsf(oy - roundf(oy)) < .06f) oy = roundf(oy);
    q[0] = ox; q[1] = oy; q[2] = 1.f / V.w; q[3] = 1.f / V.h; q[4] = sx / (t[1] - t[0]); q[5] = sy / (t[2] - t[3]); q[6] = 0; q[7] = (t[2] - top) / (t[2] - t[3]); q[8] = q[9] = ed; q[10] = (float)V2_INSET / V.w; q[11] = (float)V2_INSET / V.h;
    F9.fov[e][0] = V.eyeFov[e][0]; F9.fov[e][1] = atanf(t[0] + F9.w * sx); F9.fov[e][2] = atanf(top); F9.fov[e][3] = V.eyeFov[e][3];
}
static int flat_compose(ID3D12Resource **f, ID3D12Resource **p) { /* f: sharp parts, p: surroundings, complete and in the state RENDER_TARGET, before and after */
    int k, i, n = 0, ok = 0; uint32_t *state[2] = { NULL, NULL }; ID3D12Resource *t[2] = { NULL, NULL }; if (F9.st <= 0 || !F9.sc[0] || !F9.sc[1] || !flat_want()) return 0; uint64_t done = ID3D12Fence_GetCompletedValue(F9.fe); for (k = 0; k < V2_F && F9.c[k].v > done; k++) ; if (k == V2_F) return 0;
    for (n = 0; n < 2; n++) if (!V2M(F9.sc[n], 0x10, uint8_t (*)(void *))(F9.sc[n]) || !V2M(F9.sc[n], 0x18, uint8_t (*)(void *))(F9.sc[n])) break; else t[n] = mon_image(F9.sc[n], &state[n]);
    if (n == 2 && t[0] && t[1] && SUCCEEDED(ID3D12CommandAllocator_Reset(F9.c[k].a)) && SUCCEEDED(ID3D12GraphicsCommandList_Reset(F9.c[k].l, F9.c[k].a, F9.ps))) {
        ID3D12GraphicsCommandList *c = F9.c[k].l; D3D12_RESOURCE_BARRIER b[6]; int m = 0; for (i = 0; i < 2; i++) { v2_barrier(b + m++, p[i], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); v2_barrier(b + m++, f[i], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); if (*state[i] != D3D12_RESOURCE_STATE_RENDER_TARGET) v2_barrier(b + m++, t[i], *state[i], D3D12_RESOURCE_STATE_RENDER_TARGET); }
        ID3D12GraphicsCommandList_ResourceBarrier(c, m, b); D3D12_VIEWPORT vp_ = { 0, 0, (float)F9.w, (float)F9.h, 0, 1 }; D3D12_RECT sr = { 0, 0, (LONG)F9.w, (LONG)F9.h }; ID3D12GraphicsCommandList_SetDescriptorHeaps(c, 1, &F9.srv); ID3D12GraphicsCommandList_SetGraphicsRootSignature(c, F9.rs); ID3D12GraphicsCommandList_RSSetViewports(c, 1, &vp_); ID3D12GraphicsCommandList_RSSetScissorRects(c, 1, &sr); ID3D12GraphicsCommandList_IASetPrimitiveTopology(c, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        for (i = 0; i < 2; i++) { float q[12]; D3D12_SHADER_RESOURCE_VIEW_DESC v = { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, D3D12_SRV_DIMENSION_TEXTURE2D, D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING }; v.Texture2D.MipLevels = 1; ID3D12Device_CreateShaderResourceView(F9.dv, p[i], &v, v2_cpu(F9.srv, 4 * k + 2 * i, F9.is)); ID3D12Device_CreateShaderResourceView(F9.dv, f[i], &v, v2_cpu(F9.srv, 4 * k + 2 * i + 1, F9.is));
            D3D12_CPU_DESCRIPTOR_HANDLE rt = v2_cpu(F9.rtv, 2 * k + i, F9.ir); D3D12_RENDER_TARGET_VIEW_DESC vd = { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, D3D12_RTV_DIMENSION_TEXTURE2D }; ID3D12Device_CreateRenderTargetView(F9.dv, t[i], &vd, rt); D3D12_GPU_DESCRIPTOR_HANDLE g; ((void (STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_GPU_DESCRIPTOR_HANDLE *))F9.srv->lpVtbl->GetGPUDescriptorHandleForHeapStart)(F9.srv, &g); g.ptr += (UINT64)(4 * k + 2 * i) * F9.is;
            flat_eye(i, q); ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(c, 0, g); ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(c, 1, 12, q, 0); ID3D12GraphicsCommandList_OMSetRenderTargets(c, 1, &rt, FALSE, NULL); ID3D12GraphicsCommandList_DrawInstanced(c, 3, 1, 0, 0); }
        for (m = i = 0; i < 2; i++) { v2_barrier(b + m++, p[i], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET); v2_barrier(b + m++, f[i], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET); } ID3D12GraphicsCommandList_ResourceBarrier(c, m, b);
        if (SUCCEEDED(ID3D12GraphicsCommandList_Close(c))) { ID3D12CommandList *l = (ID3D12CommandList *)c; ID3D12CommandQueue_ExecuteCommandLists(g_queue, 1, &l); F9.c[k].v = ++F9.v; ID3D12CommandQueue_Signal(g_queue, F9.fe, F9.v); *state[0] = *state[1] = D3D12_RESOURCE_STATE_RENDER_TARGET; ok = 1; F9.fn = g_fn; }
    }
    for (i = 0; i < 2; i++) if (((uint8_t *)F9.sc[i])[0x2D]) V2M(F9.sc[i], 0x20, void (*)(void *))(F9.sc[i]);
    if (!ok) { static LONG e; if (n < 2 || ++e > 30) { F9.st = -1; logf_("Quad views: one picture per eye did not work, two layers again"); } } return ok;
}
static int flat_layer(const V2Proj *g, V2Proj *pr, V2PView *pv) { /* the layer of the game with our pictures: same place, same moment */
    int i; if (F9.fn != g_fn || !F9.sc[0] || !F9.sc[1]) return 0; *pr = *g; pr->v = pv;
    for (i = 0; i < 2; i++) { pv[i] = g->v[i]; pv[i].next = NULL; memcpy(pv[i].fov, F9.fov[i], 16); pv[i].sc = V2M(F9.sc[i], 0x28, XrHandle (*)(void *))(F9.sc[i]); pv[i].rc[0] = pv[i].rc[1] = 0; pv[i].rc[2] = (int)F9.w; pv[i].rc[3] = (int)F9.h; pv[i].arr = 0; } return 1;
}
