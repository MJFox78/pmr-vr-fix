/* ---- Virtual mirror ----
 * A wide mirror that floats in the car. The game has such a mirror for the monitor only. It can render reflections with a camera of their own (screens in the car), so give it one more
 * of these: a camera behind the car that looks back. It is rendered once per frame, for both eyes. Before the game gives the picture back to its pool, copy it; at the end of the
 * frame draw it, mirrored and with the right brightness, into a picture of our own, which the headset shows at a fixed place in the car.
 * Reflecting surface: +1Ch/+20h/+24h/+28h left, right, bottom, top of the part that is needed, +30h/+34h what is visible, +38h size, +3Ch/+40h detail, +60h camera.
 * Camera: +B8h matrix (right, up, back, position), +132h must be updated, +160h vertical angle, +164h/+168h nearest and farthest distance, +179h no farthest distance. */
#define VMW 1024
#define VMH 256
#define VRW 1536
#define VRH 384
enum { V_W, V_UP, V_SIDE, V_DIST, V_VIEW, V_TILT, V_BACK, V_N };
static const struct { const wchar_t *k; int lo, hi, step, def; } g_vmK[V_N] = { { L"Width", 16, 120, 2, 44 }, { L"Up", -60, 80, 1, 30 }, { L"Right", -80, 80, 1, 0 }, { L"Distance", 40, 200, 5, 100 }, { L"View", 20, 120, 5, 55 }, { L"LookUpTenths", -200, 200, 5, 0 }, { L"CameraBack", 0, 600, 10, 240 } };
static int g_vmOn, g_vmS[V_N] = { 44, 30, 0, 100, 55, 0, 240 }, g_vmOk; static uint8_t *g_vmCaps; static void (*o_rel)(uint8_t *, void *);
static struct {
    volatile LONG st; /* 0 not tried, 1 ready, -1 not possible */ LONG fn, got; uint8_t *tx; float kx, ky; int flip; UINT w, h; DXGI_FORMAT f; ID3D12Resource *t, *old; LONG oldFn;
    ID3D12RootSignature *rs; ID3D12PipelineState *cs, *ps; ID3D12DescriptorHeap *hs, *hr; UINT is, ir, n; ID3D12Resource *ex; ID3D12Fence *fe; UINT64 v; struct { ID3D12CommandAllocator *a; ID3D12GraphicsCommandList *l; UINT64 v; } c[6];
    uint8_t *dz, *dm; /* our depth buffer, if the game has one as well */ int car; XrHandle sess, sc; ID3D12Resource *im[16]; uint32_t in; int scSt; LONG64 last;
} g_vm = { .kx = 1, .ky = 1, .flip = 1 };
static const char g_vmHlsl[] =
"cbuffer C : register(b0) { float2 px; float up; float mir; float dt; float first; float2 sz; };\n"
"Texture2D<float4> S : register(t0); SamplerState B : register(s0);\n"
"float Y(float3 c) { return dot(max(c, 0.0), float3(0.2126, 0.7152, 0.0722)); }\n"
"#ifdef M\n" /* mean brightness, follows slowly */
"RWByteAddressBuffer O : register(u0); groupshared int A;\n"
"[numthreads(32, 16, 1)] void main(uint3 t : SV_GroupThreadID, uint i : SV_GroupIndex) {\n"
"  if (i == 0) A = 0; GroupMemoryBarrierWithGroupSync();\n"
"  InterlockedAdd(A, (int)(log2(clamp(Y(S.SampleLevel(B, (float2(t.xy) + 0.5) / float2(32.0, 16.0), 0).rgb), 1e-6, 1e4)) * 1024.0)); GroupMemoryBarrierWithGroupSync();\n"
"  if (i == 0) { float n = A / (1024.0 * 512.0), o = asfloat(O.Load(0)); O.Store(4, asuint(n)); O.Store(0, asuint(first > 0.5 ? n : lerp(o, n, 1.0 - exp(-dt / 0.4)))); }\n"
"}\n"
"#else\n"
"ByteAddressBuffer E : register(t1);\n"
"float4 V(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3.0 : -1.0, i == 2 ? -3.0 : 1.0, 0.0, 1.0); }\n"
"float3 T(float2 u) { float3 c = max(S.SampleLevel(B, u, 0).rgb, 0.0); return c; }\n"
"float4 P(float4 p : SV_Position) : SV_Target {\n"
"  float2 u = p.xy / sz, h = 0.5 * px; if (mir > 0.5) u.x = 1.0 - u.x; if (up > 0.5) u.y = 1.0 - u.y;\n"
"  float d = -2.4 - asfloat(E.Load(0)), g = exp2(clamp(abs(d) < 2.0 ? 0.5 * d : sign(d) * (abs(d) - 1.0), -20.0, 20.0)); float3 c = 0; float w = 0; int i;\n" /* the picture is already exposed for the eyes; correct half of a small difference */
"  for (i = 0; i < 4; i++) { float3 q = T(u + h * float2(i & 1 ? 1 : -1, i & 2 ? 1 : -1)) * g; float k = 1.0 / (1.0 + Y(q)); c += q * k; w += k; }\n" /* no sparkling edges */
"  c = c / w * 0.85; c = saturate(c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14));\n"
"  float2 e = abs(p.xy - 0.5 * sz) - (0.5 * sz - 26.0); float r = length(max(e, 0.0)) + min(max(e.x, e.y), 0.0) - 26.0, a = saturate(-r); c = lerp(c, 0.006, saturate(r + 6.0));\n" /* dark frame, round corners */
"  return float4(c * a, a);\n"
"}\n"
"#endif\n";
static int vm_get(int i) { int v = (int)GetPrivateProfileIntW(L"VirtualMirror", g_vmK[i].k, -9999, g_ini); return v < g_vmK[i].lo || v > g_vmK[i].hi ? g_vmS[i] : v; }
static void vm_ini(void) { int i, v = (int)GetPrivateProfileIntW(L"VirtualMirror", L"On", -1, g_ini); if (v == 0 || v == 1) g_vmOn = v; for (i = 0; i < V_N; i++) g_vmS[i] = vm_get(i); }
static void vm_save(void) {
    int i, ch = 0; wchar_t b[20]; if ((int)GetPrivateProfileIntW(L"VirtualMirror", L"On", 0, g_ini) != g_vmOn) { WritePrivateProfileStringW(L"VirtualMirror", L"On", g_vmOn ? L"1" : L"0", g_ini); ch = 1; }
    for (i = 0; i < V_N; i++) if ((int)GetPrivateProfileIntW(L"VirtualMirror", g_vmK[i].k, g_vmK[i].def, g_ini) != g_vmS[i]) { swprintf(b, 20, L"%d", g_vmS[i]); WritePrivateProfileStringW(L"VirtualMirror", g_vmK[i].k, b, g_ini); ch = 1; }
    if (ch) logf_("panel: virtual mirror %d, %d cm wide, %d up, %d right, %d away, view %d deg, looks %.1f up, camera %d cm behind the driver", g_vmOn, g_vmS[0], g_vmS[1], g_vmS[2], g_vmS[3], g_vmS[4], g_vmS[5] / 10.f, g_vmS[6]);
}
static void vm_init(void) { /* log thread: compiling takes a while */
    LONG st = -1; ID3D12Device *dv = NULL; void *sig = NULL, *err = NULL, *co[3] = { 0 }; const char *why = "device"; int i;
    typedef HRESULT (WINAPI *PC)(const void *, SIZE_T, const char *, const void *, void *, const char *, const char *, UINT, UINT, void **, void **); typedef HRESULT (WINAPI *PS)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, void **, void **);
    HMODULE l = LoadLibraryW(L"d3dcompiler_47.dll"); PC dc = l ? (PC)GetProcAddress(l, "D3DCompile") : NULL; HMODULE d12 = GetModuleHandleW(L"d3d12.dll"); PS ds = d12 ? (PS)GetProcAddress(d12, "D3D12SerializeRootSignature") : NULL;
    if (SUCCEEDED(ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&dv)) && dv) do {
        struct { const char *n, *d; } mc[2] = { { "M", "1" }, { NULL, NULL } }; static const char *const en[3] = { "main", "V", "P" }, *const pf[3] = { "cs_5_0", "vs_5_0", "ps_5_0" }; why = "compiler"; if (!dc || !ds) break;
        for (i = 0; i < 3; i++) if (FAILED(dc(g_vmHlsl, sizeof g_vmHlsl - 1, NULL, i ? NULL : mc, NULL, en[i], pf[i], 1 << 15, 0, &co[i], &err)) || !co[i]) { if (err) logf_("Virtual mirror: %.300s", (const char *)ID3D10Blob_GetBufferPointer((ID3D10Blob *)err)); break; }
        if (i < 3) break;
        D3D12_DESCRIPTOR_RANGE rg = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0 }; D3D12_ROOT_PARAMETER rp[4]; memset(rp, 0, sizeof rp); rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[0].DescriptorTable.NumDescriptorRanges = 1; rp[0].DescriptorTable.pDescriptorRanges = &rg;
        rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[1].Constants.Num32BitValues = 8; rp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV; rp[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; rp[3].Descriptor.ShaderRegister = 1;
        D3D12_STATIC_SAMPLER_DESC sm = { .Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT, .AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER, .MaxLOD = 1 };
        D3D12_ROOT_SIGNATURE_DESC rd = { 4, rp, 1, &sm, D3D12_ROOT_SIGNATURE_FLAG_NONE }; why = "root signature"; if (FAILED(ds(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, NULL)) || !sig) break;
        if (FAILED(ID3D12Device_CreateRootSignature(dv, 0, ID3D10Blob_GetBufferPointer((ID3D10Blob *)sig), ID3D10Blob_GetBufferSize((ID3D10Blob *)sig), &IID_ID3D12RootSignature, (void **)&g_vm.rs))) break;
        why = "pipeline"; D3D12_COMPUTE_PIPELINE_STATE_DESC pd = { 0 }; pd.pRootSignature = g_vm.rs; pd.CS.pShaderBytecode = ID3D10Blob_GetBufferPointer((ID3D10Blob *)co[0]); pd.CS.BytecodeLength = ID3D10Blob_GetBufferSize((ID3D10Blob *)co[0]); if (FAILED(ID3D12Device_CreateComputePipelineState(dv, &pd, &IID_ID3D12PipelineState, (void **)&g_vm.cs))) break;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC p; memset(&p, 0, sizeof p); p.pRootSignature = g_vm.rs; p.VS.pShaderBytecode = ID3D10Blob_GetBufferPointer((ID3D10Blob *)co[1]); p.VS.BytecodeLength = ID3D10Blob_GetBufferSize((ID3D10Blob *)co[1]); p.PS.pShaderBytecode = ID3D10Blob_GetBufferPointer((ID3D10Blob *)co[2]); p.PS.BytecodeLength = ID3D10Blob_GetBufferSize((ID3D10Blob *)co[2]);
        p.BlendState.RenderTarget[0].RenderTargetWriteMask = 15; p.SampleMask = ~0u; p.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; p.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; p.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; p.NumRenderTargets = 1; p.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; p.SampleDesc.Count = 1;
        if (FAILED(ID3D12Device_CreateGraphicsPipelineState(dv, &p, &IID_ID3D12PipelineState, (void **)&g_vm.ps))) break;
        why = "memory"; D3D12_DESCRIPTOR_HEAP_DESC hd = { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 16, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 }, hr = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 16, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
        if (FAILED(ID3D12Device_CreateDescriptorHeap(dv, &hd, &IID_ID3D12DescriptorHeap, (void **)&g_vm.hs)) || FAILED(ID3D12Device_CreateDescriptorHeap(dv, &hr, &IID_ID3D12DescriptorHeap, (void **)&g_vm.hr)) || FAILED(ID3D12Device_CreateFence(dv, 0, 0, &IID_ID3D12Fence, (void **)&g_vm.fe))) break;
        g_vm.is = ID3D12Device_GetDescriptorHandleIncrementSize(dv, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); g_vm.ir = ID3D12Device_GetDescriptorHandleIncrementSize(dv, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        D3D12_HEAP_PROPERTIES hp = { .Type = D3D12_HEAP_TYPE_DEFAULT, .CreationNodeMask = 1, .VisibleNodeMask = 1 }; D3D12_RESOURCE_DESC q = { .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, .Width = 256, .Height = 1, .DepthOrArraySize = 1, .MipLevels = 1, .SampleDesc = { 1, 0 }, .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR, .Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS };
        if (FAILED(ID3D12Device_CreateCommittedResource(dv, &hp, D3D12_HEAP_FLAG_NONE, &q, D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource, (void **)&g_vm.ex))) break;
        for (i = 0; i < 6; i++) { if (FAILED(ID3D12Device_CreateCommandAllocator(dv, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&g_vm.c[i].a)) || FAILED(ID3D12Device_CreateCommandList(dv, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_vm.c[i].a, NULL, &IID_ID3D12GraphicsCommandList, (void **)&g_vm.c[i].l))) break; ID3D12GraphicsCommandList_Close(g_vm.c[i].l); }
        if (i == 6) st = 1;
    } while (0);
    for (i = 0; i < 3; i++) if (co[i]) ID3D10Blob_Release((ID3D10Blob *)co[i]);
    if (sig) ID3D10Blob_Release((ID3D10Blob *)sig);
    if (dv) ID3D12Device_Release(dv);
    logf_("Virtual mirror: %s%s%s", st > 0 ? "ready" : "NOT possible (", st > 0 ? "" : why, st > 0 ? "" : ")"); InterlockedExchange(&g_vm.st, st); InterlockedExchange(&g_pnDirty, 1);
}
static int vm_inside(const uint8_t *view) { /* before the start the game shows the car from outside, in 3D as well. The driver's camera differs in what it still draws right in front of it: 4 cm in most cars, 8.5 or 11 in a few, all others 10 */
    static float was = -1; static LONG64 drive; static int seen; static LONG n_; float n = *(const float *)(view + 0x100); int i, in; if (fabsf(n - was) > 0.0001f || drive != g_driveT) { was = n; drive = g_driveT; seen = 0; }
    for (i = 0; i < g_mirN; i++) if (g_mir[i].n >= 60 && g_fn - g_mir[i].fn < 3) seen = 1; /* the mirrors of a car stay at their place near the head */
    in = (n < 0.13f && fabsf(n - 0.1f) > 0.004f) || seen; if (in != g_vm.car) { g_vm.car = in; if (n_++ < 40) logf_("Virtual mirror: %s (camera %.3f)", in ? "in the car" : "outside of the car", n); } return in;
}
static void vm_camera(uint8_t *cam, const uint8_t *view, int v) { /* from the car to the world: g_view = head in the car, view = head in the world */
    const float *V = (const float *)view, *C = (const float *)(view + 0x394), *q = g_view[v].q, *p = g_view[v].p; float s = sinf(g_vmS[V_TILT] * 0.00174533f), c = cosf(g_vmS[V_TILT] * 0.00174533f), k[3], *M = (float *)(cam + 0xB8); int i, j;
    float a[4][3] = { { -1, 0, 0 }, { 0, c, -s }, { 0, -s, -c }, { 0 - p[0], 0.15f - p[1], g_vmS[V_BACK] / 100.f - p[2] } }; /* right, up, back of a camera that looks back, and its place */
    memset(cam, 0, 0x200); for (i = 0; i < 4; i++) { rot_inv(q, a[i], k); for (j = 0; j < 3; j++) M[4 * i + j] = V[4 * j] * k[0] + V[4 * j + 1] * k[1] + V[4 * j + 2] * k[2] + (i == 3 ? C[j] : 0); } M[15] = 1;
    *(float *)(cam + 0x160) = 2 * atanf(tanf(g_vmS[V_VIEW] * 0.00872665f) * VMH / VMW); *(float *)(cam + 0x164) = 0.9f; *(float *)(cam + 0x168) = 1500; *(float *)(cam + 0x174) = 1; cam[0x179] = 1; /* what is closer than 0.9 m belongs to the own car */
}
static void vm_render(uint8_t *t, void *b, void *m, const uint8_t *view, int v) { /* once per frame, after the mirrors of the first eye */
    static uint8_t cam[0x200] __attribute__((aligned(16))), el[0x68] __attribute__((aligned(16))), R[0x4C0] __attribute__((aligned(16))); uint8_t *r = *(uint8_t **)(t + 8), *sv[3], *e, *z; uint64_t a; float *f = (float *)el;
    g_vm.fn = g_fn; g_vm.tx = NULL; if (g_vmCaps) { uint8_t *(*f1)(void), *(*f2)(void *); int32_t d; memcpy(&d, g_vmCaps + 1, 4); *(void **)&f1 = g_vmCaps + 5 + d; memcpy(&d, g_vmCaps + 9, 4); *(void **)&f2 = g_vmCaps + 13 + d; uint8_t *o = f2(f1()); g_vm.flip = ((uint8_t *(*)(void *))(*(void ***)o)[6])(o)[0xAD] != 0; g_vmCaps = NULL; }
    vm_camera(cam, view, v); memset(el, 0, sizeof el); f[1] = 1; memcpy(el + 0x10, cam + 0xE8, 12); f[7] = 0; f[8] = 1; f[9] = 1; f[10] = 0; f[11] = 1; *(uint32_t *)(el + 0x30) = 0x8080; *(uint32_t *)(el + 0x34) = 0xFF; f[14] = 1; f[15] = f[16] = 0.8f; *(void **)(el + 0x60) = cam;
    if (*(int *)(r + 0xBC) < 1) { memcpy(R, r, sizeof R); *(int *)(R + 0xBC) = 1; *(uint8_t **)(t + 8) = R; } /* also without the other mirrors */
    memcpy(sv, t + 0x20, 24); *(uint8_t **)(t + 0x20) = el; *(uint8_t **)(t + 0x28) = *(uint8_t **)(t + 0x30) = el + sizeof el; a = (uint32_t)(VRW * g_vm.kx + 0.5f) | (uint64_t)(uint32_t)(VRH * g_vm.ky + 0.5f) << 32;
    /* The pictures of all cameras of a view share one depth buffer, which has the size of the first one. In some cars the game needs one itself: the mirror inside of the car is a screen with a camera at the back. */
    uint8_t **dp = (uint8_t **)((uint8_t *)m + 0x98), *dz = *dp; *dp = NULL; o_refl(t, a, b, m, NULL); if (dz) { g_vm.dz = *dp; g_vm.dm = m; *dp = dz; }
    memcpy(t + 0x20, sv, 24); *(uint8_t **)(t + 8) = r;
    for (e = *(uint8_t **)(t + 0x48), z = *(uint8_t **)(t + 0x50); e && e + 0x18 <= z; e += 0x18) if (*(uint8_t **)e == cam) { g_vm.tx = *(uint8_t **)(e + 8); memmove(e, e + 0x18, z - e - 0x18); *(uint8_t **)(t + 0x50) = z - 0x18; break; } /* it is ours alone */
    { static LONG n; if (!g_vm.tx && n++ < 3) logf_("Virtual mirror: the game did not render it"); }
}
static void vm_copy(uint8_t *m, uint8_t *x) { /* the frame is finished, the picture still there */
    ID3D12Resource *r = native(x); uint32_t *st = *(uint32_t **)(x + 0x78); void *dev = *(void **)m, *rc; ID3D12GraphicsCommandList *c; D3D12_RESOURCE_DESC d = { 0 }; ID3D12Device *dv = NULL; D3D12_RESOURCE_BARRIER b; static LONG n; if (!r || !st || !dev) return;
    ((void *(STDMETHODCALLTYPE *)(ID3D12Resource *, D3D12_RESOURCE_DESC *))r->lpVtbl->GetDesc)(r, &d); if (n++ < 2) logf_("Virtual mirror: picture of the game %llux%u format %d, state %x, upside down %d", (unsigned long long)d.Width, d.Height, d.Format, *st, g_vm.flip);
    if (d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || d.SampleDesc.Count != 1 || d.MipLevels != 1 || d.Width < 16 || d.Width > 8192) return;
    if (abs((int)d.Width - VRW) > 4 || abs((int)d.Height - VRH) > 4) { g_vm.kx *= (float)VRW / d.Width; g_vm.ky *= (float)VRH / d.Height; g_vm.kx = g_vm.kx < 0.2f ? 0.2f : g_vm.kx > 8 ? 8 : g_vm.kx; g_vm.ky = g_vm.ky < 0.2f ? 0.2f : g_vm.ky > 8 ? 8 : g_vm.ky; } /* the game shrinks it to the size of its own virtual mirror, if there is one */
    rc = (*(void *(***)(void *))dev)[0x27](dev); if (!rc || !(c = (ID3D12GraphicsCommandList *)g_getcl(rc))) return;
    if (g_vm.old && g_fn - g_vm.oldFn > 30) { ID3D12Resource_Release(g_vm.old); g_vm.old = NULL; }
    if (!g_vm.t || g_vm.w != d.Width || g_vm.h != d.Height || g_vm.f != d.Format) {
        D3D12_HEAP_PROPERTIES hp = { .Type = D3D12_HEAP_TYPE_DEFAULT, .CreationNodeMask = 1, .VisibleNodeMask = 1 }; if (g_vm.old || FAILED(ID3D12GraphicsCommandList_GetDevice(c, &IID_ID3D12Device, (void **)&dv)) || !dv) return; g_vm.old = g_vm.t; g_vm.oldFn = g_fn; g_vm.t = NULL; g_vm.w = (UINT)d.Width; g_vm.h = d.Height; g_vm.f = d.Format; D3D12_RESOURCE_DESC q = d; q.Flags = D3D12_RESOURCE_FLAG_NONE; q.Alignment = 0; q.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        HRESULT hr = ID3D12Device_CreateCommittedResource(dv, &hp, D3D12_HEAP_FLAG_NONE, &q, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void **)&g_vm.t); ID3D12Device_Release(dv); if (FAILED(hr)) { g_vm.t = NULL; return; } }
    const D3D12_RESOURCE_STATES s = (D3D12_RESOURCE_STATES)*st, cs = D3D12_RESOURCE_STATE_COPY_SOURCE; if (s != cs) { sh_bar(&b, r, s, cs); ID3D12GraphicsCommandList_ResourceBarrier(c, 1, &b); }
    ID3D12GraphicsCommandList_CopyResource(c, g_vm.t, r); if (s != cs) { sh_bar(&b, r, cs, s); ID3D12GraphicsCommandList_ResourceBarrier(c, 1, &b); }
    g_vm.got = g_fn;
}
static void h_rel(uint8_t *m, void *pool) { /* the game gives the pictures of the mirrors back */
    uint32_t i, n = *(uint32_t *)(m + 0xE8); if (g_vm.tx) for (i = 0; i < n && i < 8; i++) if (*(uint8_t **)(m + 0xA0 + 8 * i) == g_vm.tx) { vm_copy(m, g_vm.tx); g_vm.tx = NULL; break; }
    o_rel(m, pool); if (g_vm.dz && g_vm.dm == m) { *(uint32_t *)(m + 0xE8) = 0; *(uint8_t **)(m + 0x90) = NULL; *(uint8_t **)(m + 0x98) = g_vm.dz; g_vm.dz = NULL; o_rel(m, pool); }
}
static int patch_vmirror(void) {
    static const uint8_t p[] = { 0x48,0x89,0x5C,0x24,0x08, 0x48,0x89,0x6C,0x24,0x10, 0x48,0x89,0x74,0x24,0x18, 0x57, 0x48,0x83,0xEC,0x20, 0x48,0x8B,0xD9, 0x48,0x8B,0xEA, 0x48,0x8B,0x09, 0x48,0x8B,0x01, 0xFF,0x90,0x38,1,0,0, 0x4C,0x8D,0x83,0x90,0,0,0, 0x48,0x8B,0xCD, 0x48,0x8B,0xD0, 0xE8 },
        j[] = { 0x48,0x8B,0x8E,0x80,1,0,0, 0x48,0x8B,0x86,0x88,1,0,0, 0x48,0x3B,0xC8, 0x74,0x76, 0x48,0x2B,0xC1, 0x48,0x89,0x6C,0x24,0x50, 0x48,0xC1,0xF8,0x03, 0x33,0xED, 0x48,0x85,0xC0 }, /* without mirrors in the view the game does not even ask */
        q[] = { 0x48,0x8B,0xC8, 0x48,0x8B,0x10, 0xFF,0x52,0x30, 0x80,0xB8,0xAD,0,0,0,0, 0x0F,0x84 };
    uint8_t *h = code_find(p, sizeof p), *e = code_find(j, sizeof j), *t; DWORD old; void *f; if (!g_mirOk || !g_getcl || !h || !e || !(t = VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE))) return 0;
    memcpy(&f, (uint8_t *)*(void **)&o_refl + 21, 8); uint8_t *g = (uint8_t *)f - 15 + 0x196A; if (g[0] != 0xE8 || g[8] != 0xE8 || memcmp(g + 13, q, sizeof q)) return 0;
    memcpy(t, p, 15); memcpy(t + 15, "\xFF\x25\0\0\0\0", 6); f = h + 15; memcpy(t + 21, &f, 8); *(void **)&o_rel = t; if (!VirtualProtect(t, 64, PAGE_EXECUTE_READ, &old) || !VirtualProtect(e + 17, 2, PAGE_EXECUTE_READWRITE, &old)) return 0;
    if (!jump_to(h, (void *)h_rel)) return 0; memcpy(e + 17, "\x66\x90", 2); VirtualProtect(e + 17, 2, old, &old); FlushInstructionCache(GetCurrentProcess(), e, 32); g_vmCaps = g; return 1;
}
static int vm_swapchain(XrHandle sess) {
    XF((XrHandle, const void *, XrHandle *), xrCreateSwapchain); XF((XrHandle, uint32_t, uint32_t *, void *), xrEnumerateSwapchainImages); int i; if (!p_xrCreateSwapchain || !p_xrEnumerateSwapchainImages) return -1;
    struct { XrHead h; uint64_t create, usage; int64_t fmt; uint32_t smp, w, hh, faces, arr, mips; } ci = { { 9, NULL }, 0, 1 | 8 | 0x20, 29, 1, VMW, VMH, 1, 1, 1 }; XrResult r = p_xrCreateSwapchain(sess, &ci, &g_vm.sc); if (r < 0) { logf_("Virtual mirror: swapchain failed (%d)", r); return -1; }
    struct { XrHead h; ID3D12Resource *t; } im[16] = { 0 }; for (i = 0; i < 16; i++) im[i].h.type = 1000028001;
    if ((r = p_xrEnumerateSwapchainImages(g_vm.sc, 16, &g_vm.in, im)) < 0) { logf_("Virtual mirror: images failed (%d)", r); return -1; }
    for (i = 0; i < 16; i++) g_vm.im[i] = im[i].t; return 1;
}
static int vm_draw(XrHandle sess) { /* before xrEndFrame: everything of the game is submitted. 1 = there is a picture */
    XF((XrHandle, const void *, uint32_t *), xrAcquireSwapchainImage); XF((XrHandle, const void *), xrWaitSwapchainImage); XF((XrHandle, const void *), xrReleaseSwapchainImage); int i, ok = 0; uint32_t ix = 0; LONG64 t = now(); ID3D12Device *dv = NULL; D3D12_RESOURCE_BARRIER b[2];
    if (g_vm.sess != sess) { g_vm.sess = sess; g_vm.scSt = 0; } if (!g_vm.scSt) g_vm.scSt = vm_swapchain(sess); if (g_vm.scSt < 0 || !g_vm.t || !p_xrAcquireSwapchainImage || !p_xrWaitSwapchainImage || !p_xrReleaseSwapchainImage) return 0;
    UINT64 done = ID3D12Fence_GetCompletedValue(g_vm.fe); for (i = 0; i < 6 && g_vm.c[i].v > done; i++) ; if (i == 6) return g_vm.last != 0;
    struct { XrHead h; int64_t to; } wi = { { 56, NULL }, 100000000 }; if (p_xrAcquireSwapchainImage(g_vm.sc, NULL, &ix) < 0) { g_vm.scSt = -1; return 0; } if (p_xrWaitSwapchainImage(g_vm.sc, &wi) != 0 || ix >= g_vm.in || ix >= 16) { g_vm.scSt = -1; return 0; }
    ID3D12GraphicsCommandList *l = g_vm.c[i].l; ID3D12Resource *o = g_vm.im[ix]; UINT s = g_vm.n++ % 16; D3D12_CPU_DESCRIPTOR_HANDLE hc, hr; D3D12_GPU_DESCRIPTOR_HANDLE hg;
    if (SUCCEEDED(ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&dv)) && dv && SUCCEEDED(ID3D12CommandAllocator_Reset(g_vm.c[i].a)) && SUCCEEDED(ID3D12GraphicsCommandList_Reset(l, g_vm.c[i].a, g_vm.cs))) {
        const D3D12_RESOURCE_STATES cd = D3D12_RESOURCE_STATE_COPY_DEST, rd = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, ua = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        ((void *(STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_CPU_DESCRIPTOR_HANDLE *))g_vm.hs->lpVtbl->GetCPUDescriptorHandleForHeapStart)(g_vm.hs, &hc); ((void *(STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_GPU_DESCRIPTOR_HANDLE *))g_vm.hs->lpVtbl->GetGPUDescriptorHandleForHeapStart)(g_vm.hs, &hg); ((void *(STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_CPU_DESCRIPTOR_HANDLE *))g_vm.hr->lpVtbl->GetCPUDescriptorHandleForHeapStart)(g_vm.hr, &hr);
        hc.ptr += s * g_vm.is; hg.ptr += s * g_vm.is; hr.ptr += s * g_vm.ir; DXGI_FORMAT f = g_vm.f == DXGI_FORMAT_R16G16B16A16_TYPELESS ? DXGI_FORMAT_R16G16B16A16_FLOAT : g_vm.f == DXGI_FORMAT_R8G8B8A8_TYPELESS ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : g_vm.f;
        D3D12_SHADER_RESOURCE_VIEW_DESC sv = { 0 }; sv.Format = f; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1; ID3D12Device_CreateShaderResourceView(dv, g_vm.t, &sv, hc);
        D3D12_RENDER_TARGET_VIEW_DESC rv = { 0 }; rv.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; rv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D; ID3D12Device_CreateRenderTargetView(dv, o, &rv, hr);
        float dt = g_vm.last ? (float)((t - g_vm.last) / (double)g_freq) : 9, cb[8] = { 1.f / g_vm.w, 1.f / g_vm.h, (float)g_vm.flip, (float)!g_vm.flip, dt > 0.1f ? 0.1f : dt, dt > 1, VMW, VMH }; D3D12_GPU_VIRTUAL_ADDRESS va = ID3D12Resource_GetGPUVirtualAddress(g_vm.ex);
        sh_bar(b, g_vm.t, cd, rd); sh_bar(b + 1, g_vm.ex, D3D12_RESOURCE_STATE_COMMON, ua); ID3D12GraphicsCommandList_ResourceBarrier(l, 2, b); ID3D12GraphicsCommandList_SetDescriptorHeaps(l, 1, &g_vm.hs);
        ID3D12GraphicsCommandList_SetComputeRootSignature(l, g_vm.rs); ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(l, 0, hg); ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(l, 1, 8, cb, 0); ID3D12GraphicsCommandList_SetComputeRootUnorderedAccessView(l, 2, va); ID3D12GraphicsCommandList_Dispatch(l, 1, 1, 1);
        sh_bar(b, g_vm.ex, ua, rd); ID3D12GraphicsCommandList_ResourceBarrier(l, 1, b);
        D3D12_VIEWPORT vp_ = { 0, 0, VMW, VMH, 0, 1 }; D3D12_RECT rc = { 0, 0, VMW, VMH }; ID3D12GraphicsCommandList_SetPipelineState(l, g_vm.ps); ID3D12GraphicsCommandList_SetGraphicsRootSignature(l, g_vm.rs); ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(l, 0, hg); ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(l, 1, 8, cb, 0); ID3D12GraphicsCommandList_SetGraphicsRootShaderResourceView(l, 3, va);
        ID3D12GraphicsCommandList_RSSetViewports(l, 1, &vp_); ID3D12GraphicsCommandList_RSSetScissorRects(l, 1, &rc); ID3D12GraphicsCommandList_IASetPrimitiveTopology(l, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ID3D12GraphicsCommandList_OMSetRenderTargets(l, 1, &hr, FALSE, NULL); ID3D12GraphicsCommandList_DrawInstanced(l, 3, 1, 0, 0);
        sh_bar(b, g_vm.t, rd, cd); sh_bar(b + 1, g_vm.ex, rd, D3D12_RESOURCE_STATE_COMMON); ID3D12GraphicsCommandList_ResourceBarrier(l, 2, b);
        if (SUCCEEDED(ID3D12GraphicsCommandList_Close(l))) { ID3D12CommandList *e = (ID3D12CommandList *)l; ID3D12CommandQueue_ExecuteCommandLists(g_queue, 1, &e); g_vm.c[i].v = ++g_vm.v; ID3D12CommandQueue_Signal(g_queue, g_vm.fe, g_vm.v); g_vm.last = t; ok = 1; }
    }
    if (dv) ID3D12Device_Release(dv);
    p_xrReleaseSwapchainImage(g_vm.sc, NULL); return ok;
}
static void vm_quad(XrQuad *q, XrHandle space) { /* at its place in the car, turned towards the driver */
    float x = g_vmS[V_SIDE] / 100.f, y = g_vmS[V_UP] / 100.f, z = -g_vmS[V_DIST] / 100.f, a = atan2f(-x, -z) / 2, b = atan2f(y, sqrtf(x * x + z * z)) / 2; memset(q, 0, sizeof *q); q->h.type = 36; q->flags = 2; q->space = space; q->sc = g_vm.sc; q->ext[0] = VMW; q->ext[1] = VMH;
    q->q[0] = cosf(a) * sinf(b); q->q[1] = sinf(a) * cosf(b); q->q[2] = -sinf(a) * sinf(b); q->q[3] = cosf(a) * cosf(b); q->p[0] = x; q->p[1] = y; q->p[2] = z; q->size[0] = g_vmS[V_W] / 100.f; q->size[1] = q->size[0] * VMH / VMW;
}
