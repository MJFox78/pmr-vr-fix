/* ---- The picture on the monitor ----
 * In VR the game shows the picture of the left eye in its window, as a whole, with black bars beside it (OpenXRDisplay, 141255BD0). For most headsets that is nearly a square: not nice
 * for streams and videos. Offered instead: fill the window, the picture loses something at the top and at the bottom. The game takes the shape from the size of the picture in pixels;
 * with quad views that is wrong and shows the surroundings only, so the shape is taken from the field of view, and the sharp part is put in before the game copies the picture.
 * On request both eyes are joined: the left one, and at the right what only the right one can see. That is about as wide as a monitor.
 * The picture can also be calmed: it does not follow every small movement of the head. It is a part of the picture of the left eye, a little smaller than what the eye sees, so that there is
 * something left at the edges to move in, and looks in a direction of its own that follows the head smoothly. Only one eye and always moved as a whole: calculating every point for a calm
 * place with its distance was tried, but glass and hands have no useful distance and fell apart. */
static float g_monWin; /* shape of the window */ static int g_monOwn; /* the game is just copying our picture */ static uint8_t *(*g_monMgr)(void); static volatile LONG g_monSeen; /* frame in which the game last filled its window */
static void mon_fit(float *cb, void *src, void *dst, const uint8_t *o) { /* place of the picture in the window: left, top, width, height; 0..1 */
    float sw = (float)V2M(src, 0x20, V2Fu)(src), sh = (float)V2M(src, 0x28, V2Fu)(src), dw = (float)V2M(dst, 8, V2Fu)(dst), dh = (float)V2M(dst, 0x10, V2Fu)(dst), a, x = 1, y = 1, u = 0.5f; (void)o; if (sw < 1) sw = 1; if (sh < 1) sh = 1; if (dw < 1) dw = 1; if (dh < 1) dh = 1; a = sw / sh;
    int menu = g_monMgr()[0x4A]; g_monWin = dw / dh; if (!menu && !g_monOwn && g_view[0].ok) { const float *t = g_view[0].t; float w = t[1] - t[0], h = t[2] - t[3]; if (w > 0.1f && h > 0.1f && w / h > 0.3f && w / h < 4) a = w / h; }
    float r = a * dh / dw; if (r < 1) x = r; else y = 1 / r; /* the whole picture */
    if (!menu && g_monS[MO_FILL]) { if (r < 1) { x = 1; y = 1 / r; u = 0.5f - g_monS[MO_PART] / 200.f; } else { x = r; y = 1; } }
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
/* ---- A picture of our own: both eyes, and with quad views the sharp parts ---- */
static const char g_monHlsl[] =
"Texture2D<float4> T[4]:register(t0);Texture2D<float> Z:register(t4);SamplerState L:register(s0);" /* left, right, sharp left, sharp right; depth of the right eye */
"cbuffer C:register(b0){float4 o,t[2],r[2],e,m[6],g,z;};" /* o: tangents left, right, up, down of the picture; t: of the eyes; r: place of the sharp parts in the eyes; e: width of their edge, outermost points; m: picture -> eye, w = offset; g: both eyes, sharp parts, begin and width of the seam; z: depth value = x + y / distance, y = 0: not known; places in the left eye between which the place we look from moves from the left eye to the right one */
"void V(uint i:SV_VertexID,out float4 p:SV_Position,out float2 u:U){u=float2((i<<1)&2,i&2);p=float4(u*float2(2,-2)+float2(-1,1),0,1);}"
"float3 S(Texture2D<float4> t,float2 u,float2 d){d*=.25;return .25*(t.SampleLevel(L,u+d,0).rgb+t.SampleLevel(L,u-d,0).rgb+t.SampleLevel(L,u+float2(d.x,-d.y),0).rgb+t.SampleLevel(L,u-float2(d.x,-d.y),0).rgb);}"
"float2 A(float4 t,float4 x,float4 y,float4 z,float3 d){float4 q=float4(d,1);float3 v=float3(dot(x,q),dot(y,q),dot(z,q));float2 a=v.xy/max(-v.z,.01);return float2((a.x-t.x)/(t.y-t.x),(t.z-a.y)/(t.z-t.w));}"
"float3 E(Texture2D<float4> p,Texture2D<float4> s,float4 r,float2 u,float2 d){float3 c=S(p,u,d);if(g.y>0){float2 f=(u-r.xy)/r.zw,k=saturate((min(f,1-f)-e.zw)/e.xy);float a=k.x*k.y;a=a*a*(3-2*a);if(a>0)c=lerp(c,S(s,f,d/r.zw),a);}return c;}"
"float3 B(float3 d,float s,float w){float4 q=float4(d,s*w);float3 v=float3(dot(m[3],q),dot(m[4],q),dot(m[5],q));float n=max(-v.z,.01);float2 a=v.xy/n;return float3((a.x-t[1].x)/(t[1].y-t[1].x),(t[1].z-a.y)/(t[1].z-t[1].w),w/n);}" /* the point in direction d at 1/distance w: where the right eye has it, and its 1/distance there */
"float I(float2 u){uint a,b;Z.GetDimensions(a,b);return max((Z.Load(int3(clamp(u,0,.99999)*float2(a,b),0))-z.x)/z.y,0);}"
"float2 F(float3 d,float x_){float s=1-smoothstep(z.z,z.w,x_),h=2.5,a=h;float3 p=B(d,s,h);float2 r=B(d,s,0).xy;bool e=false,c=I(p.xy)<p.z;if(!c){r=p.xy;e=true;}" /* from near to far along the line of sight until something is there */
"[loop]for(int i=1;i<=72;i++){float b=h*(1-i/72.);p=B(d,s,b);float k=I(p.xy);if(k>=p.z){if(c){float x=a,y=b;[loop]for(int j=0;j<5;j++){float n=.5*(x+y);float3 o_=B(d,s,n);if(I(o_.xy)>=o_.z)y=n;else x=n;}p=B(d,s,y);k=I(p.xy);float2 v=p.xy-B(d,s,h).xy;v/=max(length(v),1e-5);if(k-p.z<.006+.01*k)return I(p.xy+v*.002)>1.3*k+.1?p.xy-v*.002:p.xy;if(!e){e=true;v=B(d,s,x).xy-v*.004;float n=I(v);r=2*v-B(d,s,n).xy;if(I(r)>1.3*n+.1)r=v;}}c=false;}else c=true;a=b;}return r;}" /* passes behind something the right eye sees in front: go on, and if nothing comes, what is beside it, mirrored, a little away from the edge */
"float4 M(float4 p:SV_Position,float2 u:U):SV_Target{float2 a=float2(lerp(o.x,o.y,u.x),lerp(o.z,o.w,u.y)),w=float2(ddx(u.x)*(o.y-o.x),ddy(u.y)*(o.z-o.w));float3 d=float3(a,-1);"
"float2 l=A(t[0],m[0],m[1],m[2],d);float3 c=E(T[0],T[2],r[0],l,w/float2(t[0].y-t[0].x,t[0].z-t[0].w));"
"if(g.x>0){float k=saturate((l.x-g.z)/g.w);k=k*k*(3-2*k);if(k>0){float2 q;if(z.y!=0)q=F(d,l.x);else q=A(t[1],m[3],m[4],m[5],d);c=lerp(c,E(T[1],T[3],r[1],q,w/float2(t[1].y-t[1].x,t[1].z-t[1].w)),k);}}return float4(c,1);}";
static struct { volatile LONG st; uint8_t *o; LONG oFn, done; void *sc; XrHandle sess; uint32_t w, h; LONG fn; ID3D12Device *dv; ID3D12RootSignature *rs; ID3D12PipelineState *ps; ID3D12DescriptorHeap *rtv, *srv; UINT ir, is; ID3D12Fence *fe; uint64_t v; ID3D12Resource *z, *zo[4]; LONG zoFn[4], zFn; uint32_t zf; float zp[2]; /* depth of the right eye */ struct { ID3D12CommandAllocator *a; ID3D12GraphicsCommandList *l; uint64_t v; } c[V2_F]; } M9;
static void mon_init(void) { /* log thread */
    LONG st = -1; void *sig = NULL, *err = NULL, *co[2] = { 0 }; const char *why = "device"; int i; typedef HRESULT (WINAPI *PC)(const void *, SIZE_T, const char *, const void *, void *, const char *, const char *, UINT, UINT, void **, void **); typedef HRESULT (WINAPI *PS)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, void **, void **);
    HMODULE l = LoadLibraryW(L"d3dcompiler_47.dll"), d12 = GetModuleHandleW(L"d3d12.dll"); PC dc = l ? (PC)GetProcAddress(l, "D3DCompile") : NULL; PS ds = d12 ? (PS)GetProcAddress(d12, "D3D12SerializeRootSignature") : NULL;
    if (g_queue && SUCCEEDED(ID3D12CommandQueue_GetDevice(g_queue, &IID_ID3D12Device, (void **)&M9.dv)) && M9.dv) do {
        why = "compiler"; if (!dc || !ds) break; for (i = 0; i < 2; i++) if (FAILED(dc(g_monHlsl, sizeof g_monHlsl - 1, NULL, NULL, NULL, i ? "M" : "V", i ? "ps_5_0" : "vs_5_0", 1 << 15, 0, &co[i], &err)) || !co[i]) { if (err) logf_("Monitor: %.300s", (const char *)ID3D10Blob_GetBufferPointer((ID3D10Blob *)err)); break; } if (i < 2) break;
        D3D12_DESCRIPTOR_RANGE rg = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 5, 0, 0, 0 }; D3D12_ROOT_PARAMETER rp[2]; memset(rp, 0, sizeof rp); rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[0].DescriptorTable.NumDescriptorRanges = 1; rp[0].DescriptorTable.pDescriptorRanges = &rg; rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[1].Constants.Num32BitValues = 56;
        D3D12_STATIC_SAMPLER_DESC sm = { .Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT, .AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, .ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER, .MaxLOD = 1 }; D3D12_ROOT_SIGNATURE_DESC rd = { 2, rp, 1, &sm, D3D12_ROOT_SIGNATURE_FLAG_NONE };
        why = "root signature"; if (FAILED(ds(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, NULL)) || !sig || FAILED(ID3D12Device_CreateRootSignature(M9.dv, 0, ID3D10Blob_GetBufferPointer((ID3D10Blob *)sig), ID3D10Blob_GetBufferSize((ID3D10Blob *)sig), &IID_ID3D12RootSignature, (void **)&M9.rs))) break;
        why = "pipeline"; D3D12_GRAPHICS_PIPELINE_STATE_DESC p; memset(&p, 0, sizeof p); p.pRootSignature = M9.rs; p.VS.pShaderBytecode = ID3D10Blob_GetBufferPointer((ID3D10Blob *)co[0]); p.VS.BytecodeLength = ID3D10Blob_GetBufferSize((ID3D10Blob *)co[0]); p.PS.pShaderBytecode = ID3D10Blob_GetBufferPointer((ID3D10Blob *)co[1]); p.PS.BytecodeLength = ID3D10Blob_GetBufferSize((ID3D10Blob *)co[1]);
        p.BlendState.RenderTarget[0].RenderTargetWriteMask = 15; p.SampleMask = ~0u; p.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; p.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; p.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; p.NumRenderTargets = 1; p.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; p.SampleDesc.Count = 1; if (FAILED(ID3D12Device_CreateGraphicsPipelineState(M9.dv, &p, &IID_ID3D12PipelineState, (void **)&M9.ps))) break;
        why = "memory"; D3D12_DESCRIPTOR_HEAP_DESC hd = { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 5 * V2_F, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 }, hr = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, V2_F, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
        if (FAILED(ID3D12Device_CreateDescriptorHeap(M9.dv, &hd, &IID_ID3D12DescriptorHeap, (void **)&M9.srv)) || FAILED(ID3D12Device_CreateDescriptorHeap(M9.dv, &hr, &IID_ID3D12DescriptorHeap, (void **)&M9.rtv)) || FAILED(ID3D12Device_CreateFence(M9.dv, 0, 0, &IID_ID3D12Fence, (void **)&M9.fe))) break;
        M9.is = ID3D12Device_GetDescriptorHandleIncrementSize(M9.dv, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); M9.ir = ID3D12Device_GetDescriptorHandleIncrementSize(M9.dv, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        for (i = 0; i < V2_F; i++) { if (FAILED(ID3D12Device_CreateCommandAllocator(M9.dv, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&M9.c[i].a)) || FAILED(ID3D12Device_CreateCommandList(M9.dv, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, M9.c[i].a, NULL, &IID_ID3D12GraphicsCommandList, (void **)&M9.c[i].l))) break; ID3D12GraphicsCommandList_Close(M9.c[i].l); }
        if (i == V2_F) st = 1;
    } while (0);
    for (i = 0; i < 2; i++) if (co[i]) ID3D10Blob_Release((ID3D10Blob *)co[i]); if (sig) ID3D10Blob_Release((ID3D10Blob *)sig); if (err) ID3D10Blob_Release((ID3D10Blob *)err);
    if (st > 0) logf_("Monitor: own picture ready"); else logf_("Monitor: own picture NOT possible (%s)", why); InterlockedExchange(&M9.st, st);
}
static int mon_wanted(void) { return g_monCan && (g_monS[MO_BOTH] || g_monS[MO_CALM] || (V.four && g_monS[MO_SHARP])) && g_view[0].ok && g_view[1].ok && g_hasPl > 0 && g_fn - g_monSeen < 10; }
static void mon_rot(const float *q, float *m) { /* rows of the matrix that turns with the inverse of q */
    int i, j; for (i = 0; i < 3; i++) { float e[3] = { 0, 0, 0 }, r[3]; e[i] = 1; rot_inv(q, e, r); for (j = 0; j < 3; j++) m[4 * j + i] = r[j]; }
}
static float g_monC[56]; /* constants of the shader, see there */
static struct { float t[4], q[4], p[3]; } g_monV[2]; /* the eyes as in the pictures that are complete now. g_view is still that of the frame before */
static void mon_now(void) { /* the game has already prepared the layer it hands in: OpenXRDisplay +D8h, two XrCompositionLayerProjectionView of 60h bytes */
    const uint8_t *v = M9.o ? *(const uint8_t *const *)(M9.o + 0xD8) : NULL; int e, j; for (e = 0; e < 2; e++) { memcpy(g_monV[e].t, g_view[e].t, 16); memcpy(g_monV[e].q, g_view[e].q, 16); memcpy(g_monV[e].p, g_view[e].p, 12); } if (!v || *(const int *)v != 48 || *(const int *)(v + 0x60) != 48) return;
    for (e = 0; e < 2; e++) { const float *q = (const float *)(v + 0x60 * e + 0x10), *a = (const float *)(v + 0x60 * e + 0x2C); if (fabsf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3] - 1) > .01f || !(a[1] > a[0]) || !(a[2] > a[3])) return; }
    for (e = 0; e < 2; e++, v += 0x60) { const float *a = (const float *)(v + 0x2C); for (j = 0; j < 4; j++) g_monV[e].t[j] = tanf(a[j]); memcpy(g_monV[e].q, v + 0x10, 16); memcpy(g_monV[e].p, v + 0x20, 12); hz_turn(g_monV[e].q, g_monV[e].p, 1); } /* with the horizon lock: the real head */
}
static void mon_mix(const float *a, const float *b, float k, float *o) { /* from a to b, k = 0..1 */
    float s = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3], r[4], n = 0; int i; for (i = 0; i < 4; i++) { r[i] = a[i] * (1 - k) + (s < 0 ? -b[i] : b[i]) * k; n += r[i] * r[i]; } n = 1 / sqrtf(n > 1e-9f ? n : 1); for (i = 0; i < 4; i++) o[i] = r[i] * n;
}
static float mon_angle(const float *a, const float *b) { float s = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0 ? -1 : 1, n = 0; int i; for (i = 0; i < 4; i++) { float d = a[i] - s * b[i]; n += d * d; } n = sqrtf(n) / 2; return 4 * asinf(n < 1 ? n : 1); } /* also exact for tiny angles */
static void mon_mat(const float *q, float *m) { /* directions of the picture, which looks along q, as seen from both eyes; the 4th column stays */
    int e, i, j, k; for (e = 0; e < 2; e++) { float w[12], c[12]; const float cq[4] = { -q[0], -q[1], -q[2], q[3] }; mon_rot(g_monV[e].q, w); mon_rot(cq, c); for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) { float v = 0; for (k = 0; k < 3; k++) v += w[4 * i + k] * c[4 * k + j]; m[12 * e + 4 * i + j] = v; } }
}
static int mon_inside(const float *q, const float *o, int both, float r) { /* does the picture o, looking along q, only show what the eyes have seen? */
    float m[24]; int k; memset(m, 0, sizeof m); mon_mat(q, m);
    for (k = 0; k < 32; k++) { float a = (k & 7) / 8.f, x = k < 8 ? a : k < 16 ? 1 : k < 24 ? 1 - a : 0, y = k < 8 ? 0 : k < 16 ? a : k < 24 ? 1 : 1 - a, d[3] = { o[0] + (o[1] - o[0]) * x, o[2] + (o[3] - o[2]) * y, -1 }, l = 0; int e, i;
        for (e = 0; e < 2; e++) { const float *M = m + 12 * e, *t = g_monV[e].t; float v[3]; for (i = 0; i < 3; i++) v[i] = M[4 * i] * d[0] + M[4 * i + 1] * d[1] + M[4 * i + 2] * d[2]; if (v[2] > -.05f) return 0; float px = v[0] / -v[2], py = v[1] / -v[2]; if (!e) l = (px - t[0]) / (t[1] - t[0]);
            if (e ? both && l > .92f : !both || l < .97f) if (px < t[0] + r - 1e-4f || px > t[1] - r + 1e-4f || py > t[2] - r + 1e-4f || py < t[3] + r - 1e-4f) return 0; if (!both) break; } }
    return 1;
}
static struct { float a[4], b[4], head[4], pa[3], pb[3]; LONG64 t; int ok; } g_monQ; /* direction and place of the picture: follow the head through two stages, so that they neither start nor stop abruptly */
static const struct { float edge, time; } g_monK[4] = { { 0, 0 }, { .06f, .25f }, { .10f, .5f }, { .15f, 1.f } }; /* what is left at the edges to move in, as a tangent; seconds */
#define MON_NEAR .5f /* 1 / metres. The eye also moves a little when the head does. The picture is shifted for things at this distance: the car wobbles less, and what is far away only a little. As a whole, so nothing is torn apart */
#define MON_WAY .012f
static float mon_far(const float *a, const float *b) { float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return sqrtf(x * x + y * y + z * z); }
static void mon_calm(const float *head, const float *pos, const float *o, float room, float *q, float *p) { /* once per frame. room: angle to the edge */
    LONG64 t = now(); float dt = g_monQ.ok ? (float)(t - g_monQ.t) / g_freq : 9, T = g_monK[g_monS[MO_CALM] & 3].time, r; int i;
    if (dt > .5f || dt < 0 || mon_angle(head, g_monQ.head) > .45f || mon_far(pos, g_monQ.pb) > .25f) { memcpy(g_monQ.a, head, 16); memcpy(g_monQ.b, head, 16); memcpy(g_monQ.pa, pos, 12); memcpy(g_monQ.pb, pos, 12); g_monQ.ok = 1; } /* after a pause or when the view was centred */
    else { float f = mon_angle(head, g_monQ.b) / (room > .01f ? room : .01f), k = 1 - expf(-dt / (T / (1 + 8 * f * f) / 2)); mon_mix(g_monQ.a, head, k, g_monQ.a); mon_mix(g_monQ.b, g_monQ.a, k, g_monQ.b); /* the further away, the quicker: looks into a corner are followed */
        f = mon_far(pos, g_monQ.pb) / MON_WAY; k = 1 - expf(-dt / (T / (1 + 8 * f * f) / 2)); for (i = 0; i < 3; i++) { g_monQ.pa[i] += (pos[i] - g_monQ.pa[i]) * k; g_monQ.pb[i] += (g_monQ.pa[i] - g_monQ.pb[i]) * k; } }
    r = mon_far(pos, g_monQ.pb); if (r > 1.5f * MON_WAY) { for (i = 0; i < 3; i++) g_monQ.pb[i] = pos[i] + (g_monQ.pb[i] - pos[i]) * 1.5f * MON_WAY / r; r = 1.5f * MON_WAY; } r *= 2.3f * MON_NEAR; /* room for the shift */
    g_monQ.t = t; memcpy(g_monQ.head, head, 16);
    if (!mon_inside(g_monQ.b, o, 0, r)) { float lo = 0, hi = 1; for (i = 0; i < 12; i++) { float k = (lo + hi) / 2, x[4]; mon_mix(head, g_monQ.b, k, x); if (mon_inside(x, o, 0, r)) lo = k; else hi = k; } mon_mix(head, g_monQ.b, lo, g_monQ.b); mon_mix(head, g_monQ.a, lo, g_monQ.a); } /* never beyond the edge */
    memcpy(q, g_monQ.b, 16); memcpy(p, g_monQ.pb, 12);
}
static float mon_shape(int step) { /* the part of the world in the picture; returns width : height. step: a new frame, otherwise only the shape counts */
    float *o = g_monC, *t = o + 4, *m = o + 24, q[4], a[4], d[3], p[3]; int i, e, calm = g_monS[MO_CALM], both = g_monS[MO_BOTH] && !calm; /* calm: one eye, a real picture without a seam */ memset(o, 0, sizeof g_monC); mon_now(); for (e = 0; e < 2; e++) memcpy(t + 4 * e, g_monV[e].t, 16);
    if (!both && !calm) { g_monQ.ok = 0; memcpy(o, t, 16); m[0] = m[5] = m[10] = 1; return (o[1] - o[0]) / (o[2] - o[3]); }
    if (both) mon_mix(g_monV[0].q, g_monV[1].q, .5f, q); else memcpy(q, g_monV[0].q, 16); mon_mat(q, m); /* straight ahead, between the eyes */
    for (i = 0; i < 3; i++) d[i] = g_monS[MO_DIST] > 0 ? (g_monV[0].p[i] - g_monV[1].p[i]) * 100 / g_monS[MO_DIST] : 0; rot_inv(g_monV[1].q, d, a); for (i = 0; i < 3; i++) m[12 + 4 * i + 3] = a[i]; /* the eyes are apart: things at this distance fit exactly at the seam, 0 = far away, -1 = every point has its own, see below */
    float lim[2][4]; for (e = 0; e < 2; e++) { const float *x = t + 4 * e; float *l = lim[e], *M = m + 12 * e; int h, v; l[0] = -9; l[1] = 9; l[2] = 9; l[3] = -9; for (h = 0; h < 2; h++) for (v = 0; v < 3; v++) { /* edges of the eye, seen from the picture: the transposed matrix turns back */
        float y = v == 2 ? 0 : x[2 + v], z[3] = { x[h] - M[3], y - M[7], -1 - M[11] }, r[3]; for (i = 0; i < 3; i++) r[i] = M[i] * z[0] + M[4 + i] * z[1] + M[8 + i] * z[2]; if (r[2] > -0.05f) continue; float px = r[0] / -r[2], py = r[1] / -r[2]; if (!h) { if (px > l[0]) l[0] = px; } else if (px < l[1]) l[1] = px; if (v == 0 && py < l[2]) l[2] = py; if (v == 1 && py > l[3]) l[3] = py; } }
    if (both) { o[0] = lim[0][0]; o[1] = lim[1][1] > lim[0][1] ? lim[1][1] : lim[0][1]; o[2] = lim[0][2] < lim[1][2] ? lim[0][2] : lim[1][2]; o[3] = lim[0][3] > lim[1][3] ? lim[0][3] : lim[1][3]; o[48] = lim[1][1] > lim[0][1]; } else memcpy(o, lim[0], 16);
    o[50] = 0.92f; o[51] = 0.05f;
    if (calm) { /* a smaller picture, right away in the shape of the window: as wide as possible with enough left at all edges */
        float x = g_monK[calm & 3].edge, W = o[1] - o[0], H = o[2] - o[3], a_ = g_monWin > .3f && g_monWin < 5 ? g_monWin : W / H, w, h, cx = (o[0] + o[1]) / 2, cy = (o[2] + o[3]) / 2; if (a_ < 1) a_ = 1; if (a_ > 3) a_ = 3; w = W - 2 * x; h = H - 2 * x; if (w > h * a_) w = h * a_; else h = w / a_;
        cy += ((H - h) / 2 - x) * g_monS[MO_PART] / 100.f; o[0] = cx - w / 2; o[1] = cx + w / 2; o[2] = cy + h / 2; o[3] = cy - h / 2;
        if (step) { mon_calm(q, g_monV[0].p, o, atanf(x), q, p); mon_mat(q, m); for (i = 0; i < 3; i++) d[i] = p[i] - g_monV[0].p[i]; rot_inv(g_monV[0].q, d, a); for (i = 0; i < 3; i++) m[4 * i + 2] -= MON_NEAR * a[i]; }
    } else g_monQ.ok = 0;
    if (both && g_monS[MO_DIST] < 0 && M9.z && g_fn - M9.zFn <= 1) { /* in metres, the shader knows the distances */
        for (i = 0; i < 3; i++) d[i] = g_monV[0].p[i] - g_monV[1].p[i]; rot_inv(g_monV[1].q, d, a); for (i = 0; i < 3; i++) m[12 + 4 * i + 3] = a[i];
        float w0[12], w1[12], r[3], x = t[5]; mon_rot(g_monV[0].q, w0); mon_rot(g_monV[1].q, w1); for (i = 0; i < 3; i++) { float s = 0; for (e = 0; e < 3; e++) s += w0[4 * i + e] * (w1[e] * x - w1[8 + e]); r[i] = s; } /* the right edge of the right eye, seen from the left one */
        o[52] = M9.zp[0]; o[53] = M9.zp[1]; o[54] = o[50] + o[51]; o[55] = r[2] < -.05f ? (r[0] / -r[2] - t[0]) / (t[1] - t[0]) : 9; if (o[55] < o[54] + .02f) o[55] = o[54] + .02f;
    }
    return (o[1] - o[0]) / (o[2] - o[3]);
}
static void mon_ensure(uint8_t *o) { /* the picture for the monitor, made with the class of the game like all the others */
    void *e = *(void **)(o + 0xF0), *s; XrHandle ses = *(XrHandle *)(*(uint8_t **)(o + 0x10) + 0x80); if (M9.st <= 0 || !e || !*(void **)(o + 0xF8) || !mon_wanted()) return;
    float a = mon_shape(0); if (!(a > 0.3f && a < 4)) return; uint32_t w = (uint32_t)(sqrtf(3.6e6f * a) / 4) * 4, h = (uint32_t)(w / a / 4 + 0.5f) * 4; if (M9.sc && M9.sess == ses && abs((int)w - (int)M9.w) < 9 && abs((int)h - (int)M9.h) < 9) return;
    if (M9.sc) { v2_retire(M9.sc); M9.sc = NULL; } if (!(s = ((void *(*)(size_t))(V.base + 0x1B124D4))(0x68))) return; ((void *(*)(void *, void *))(V.base + 0x1345520))(s, *(void **)((uint8_t *)e + 8));
    if (!V2M(s, 8, V2Fcreate)(s, ses, 29, w, h, 1, "xrMonitor")) { v2_kill(s); M9.st = -1; logf_("Monitor: own picture NOT possible (picture)"); return; }
    M9.sc = s; M9.sess = ses; M9.w = w; M9.h = h; M9.fn = g_fn - 100; logf_("Monitor: own picture %ux%u for the window, %s, field of view %.2f : 1", w, h, g_monS[MO_CALM] ? "left eye, calm" : g_monS[MO_BOTH] ? "both eyes" : "left eye", a);
}
static void mon_free(void) { if (M9.sc) { void *s = M9.sc; M9.sc = NULL; v2_retire(s); } }
static void mon_end(void) { M9.o = NULL; if (M9.sc) { mon_free(); v2_sweep(1); } } /* the session ends */
/* The class of the game only hands out a picture between acquire and release, so ours stays acquired until the next one is due. The window is filled before the game gives back the
 * pictures of the eyes, that is before the new one is put together: the monitor is one frame behind. The state is tracked by the game, and after the window it is not a render target. */
static ID3D12Resource *mon_image(uint8_t *s, uint32_t **state) {
    uint8_t *im = *(uint8_t **)(s + 0x38), *tx = V2M(s, 0x30, uint8_t *(*)(void *))(s); uint32_t ix = *(uint32_t *)(s + 0x30); size_t n = im ? (size_t)(*(uint8_t **)(s + 0x40) - im) / 0x18 : 0; if (!tx || ix >= n || *(uint8_t **)tx != V.base + 0x251B3B0) return NULL;
    *state = *(uint32_t **)(tx + 0x78); return *state ? *(ID3D12Resource **)(im + ix * 0x18 + 0x10) : NULL;
}
static void mon_compose(ID3D12Resource **f, ID3D12Resource **p) { /* p: pictures of the eyes, f: sharp parts of the quad views or NULL. All complete and still in the state RENDER_TARGET, the edges not softened yet */
    int k; if (M9.st <= 0 || !M9.sc || !mon_wanted()) return; uint64_t done = ID3D12Fence_GetCompletedValue(M9.fe); for (k = 0; k < V2_F && M9.c[k].v > done; k++) ; if (k == V2_F) return;
    if (((uint8_t *)M9.sc)[0x2D]) V2M(M9.sc, 0x20, void (*)(void *))(M9.sc); /* the one before */
    if (!V2M(M9.sc, 0x10, uint8_t (*)(void *))(M9.sc) || !V2M(M9.sc, 0x18, uint8_t (*)(void *))(M9.sc)) { M9.st = -1; mon_free(); logf_("Monitor: no picture, own picture switched off"); return; }
    uint32_t *state = NULL; int sharp = f && g_monS[MO_SHARP]; ID3D12Resource *t = mon_image(M9.sc, &state), *r[4] = { p[0], p[1], sharp ? f[0] : p[0], sharp ? f[1] : p[1] }; ID3D12GraphicsCommandList *c = M9.c[k].l; int i, n = sharp ? 4 : 2, ok = 0;
    if (t && SUCCEEDED(ID3D12CommandAllocator_Reset(M9.c[k].a)) && SUCCEEDED(ID3D12GraphicsCommandList_Reset(c, M9.c[k].a, M9.ps))) {
        D3D12_RESOURCE_BARRIER b[5]; D3D12_CPU_DESCRIPTOR_HANDLE rt = v2_cpu(M9.rtv, k, M9.ir); D3D12_GPU_DESCRIPTOR_HANDLE g; ((void (STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_GPU_DESCRIPTOR_HANDLE *))M9.srv->lpVtbl->GetGPUDescriptorHandleForHeapStart)(M9.srv, &g); g.ptr += (UINT64)(5 * k) * M9.is;
        for (i = 0; i < 4; i++) { D3D12_SHADER_RESOURCE_VIEW_DESC v = { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, D3D12_SRV_DIMENSION_TEXTURE2D, D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING }; v.Texture2D.MipLevels = 1; ID3D12Device_CreateShaderResourceView(M9.dv, r[i], &v, v2_cpu(M9.srv, 5 * k + i, M9.is)); if (i < n) v2_barrier(b + i, r[i], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); }
        { D3D12_SHADER_RESOURCE_VIEW_DESC v = { M9.z ? (DXGI_FORMAT)M9.zf : DXGI_FORMAT_R32_FLOAT, D3D12_SRV_DIMENSION_TEXTURE2D, D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING }; v.Texture2D.MipLevels = 1; ID3D12Device_CreateShaderResourceView(M9.dv, M9.z, &v, v2_cpu(M9.srv, 5 * k + 4, M9.is)); }
        i = n; if (*state != D3D12_RESOURCE_STATE_RENDER_TARGET) v2_barrier(b + i++, t, *state, D3D12_RESOURCE_STATE_RENDER_TARGET); ID3D12GraphicsCommandList_ResourceBarrier(c, i, b);
        D3D12_RENDER_TARGET_VIEW_DESC vd = { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, D3D12_RTV_DIMENSION_TEXTURE2D }; ID3D12Device_CreateRenderTargetView(M9.dv, t, &vd, rt); D3D12_VIEWPORT vp_ = { 0, 0, (float)M9.w, (float)M9.h, 0, 1 }; D3D12_RECT sr = { 0, 0, (LONG)M9.w, (LONG)M9.h };
        mon_shape(1); float *q = g_monC; if (sharp) { float ed = (v2s.edge < 3 ? 3 : v2s.edge) / 100.f; for (i = 0; i < 2; i++) v2_place(V.eyeFov[i], V.view[i].fov, q + 12 + 4 * i); q[20] = q[21] = ed; q[22] = (float)V2_INSET / V.w; q[23] = (float)V2_INSET / V.h; } else for (i = 12; i < 22; i++) q[i] = 1;
        q[49] = (float)sharp;
        ID3D12GraphicsCommandList_SetDescriptorHeaps(c, 1, &M9.srv); ID3D12GraphicsCommandList_SetGraphicsRootSignature(c, M9.rs); ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(c, 0, g); ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstants(c, 1, 56, q, 0); ID3D12GraphicsCommandList_RSSetViewports(c, 1, &vp_); ID3D12GraphicsCommandList_RSSetScissorRects(c, 1, &sr);
        ID3D12GraphicsCommandList_IASetPrimitiveTopology(c, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ID3D12GraphicsCommandList_OMSetRenderTargets(c, 1, &rt, FALSE, NULL); ID3D12GraphicsCommandList_DrawInstanced(c, 3, 1, 0, 0);
        for (i = 0; i < n; i++) v2_barrier(b + i, r[i], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET); ID3D12GraphicsCommandList_ResourceBarrier(c, n, b);
        if (SUCCEEDED(ID3D12GraphicsCommandList_Close(c))) { ID3D12CommandList *l = (ID3D12CommandList *)c; ID3D12CommandQueue_ExecuteCommandLists(g_queue, 1, &l); M9.c[k].v = ++M9.v; ID3D12CommandQueue_Signal(g_queue, M9.fe, M9.v); *state = D3D12_RESOURCE_STATE_RENDER_TARGET; ok = 1; } else M9.st = -1;
    }
    if (ok) M9.fn = g_fn; { static LONG n_; if (!ok && n_++ < 5) logf_("Monitor: own picture left out, picture %p, state %x", (void *)t, state ? *state : 0); }
}
static void mon_depth(uint32_t e, void *cmd, ID3D12Resource *in, uint32_t s) { /* right before DLSS: keep the depth picture of the right eye (with quad views that of the surroundings) */
    if (g_monS[MO_DIST] >= 0 || !g_monS[MO_BOTH] || g_monS[MO_CALM] || M9.st <= 0 || !in || !cmd || e > 1 || (v2_active ? e != 1 : g_side[e] != 1) || !mon_wanted()) return; const float *m = g_proj[e]; float c = m[11], b = m[14]; if (fabsf(fabsf(c) - 1) > .01f) { c = m[14]; b = m[11]; } if (fabsf(fabsf(c) - 1) > .01f || !(fabsf(b) > 1e-4f) || !(fabsf(b) < 10)) return;
    D3D12_RESOURCE_DESC d, o; ((D3D12_RESOURCE_DESC *(STDMETHODCALLTYPE *)(ID3D12Resource *, D3D12_RESOURCE_DESC *))in->lpVtbl->GetDesc)(in, &d); uint32_t f = v2_dfmt(d.Format); int i;
    if ((f != 41 && f != 56) || d.SampleDesc.Count != 1 || d.DepthOrArraySize != 1 || d.MipLevels != 1 || !s || s & ~(0x4u | 0x8u | 0x20u | 0x40u | 0x80u | 0x800u | 0x10u)) { static LONG n; if (n++ < 2) logf_("Monitor: depth picture cannot be read (format %u, state %x)", d.Format, s); return; }
    AcquireSRWLockExclusive(&v2cl); if (M9.z) { ((D3D12_RESOURCE_DESC *(STDMETHODCALLTYPE *)(ID3D12Resource *, D3D12_RESOURCE_DESC *))M9.z->lpVtbl->GetDesc)(M9.z, &o); if (o.Width != d.Width || o.Height != d.Height || M9.zf != f) { for (i = 0; i < 4 && M9.zo[i]; i++) ; if (i < 4) { M9.zoFn[i] = g_fn; M9.zo[i] = M9.z; M9.z = NULL; } } else i = 0; } else i = 0;
    if (i < 4 && !M9.z) { D3D12_HEAP_PROPERTIES hp = { .Type = D3D12_HEAP_TYPE_DEFAULT, .CreationNodeMask = 1, .VisibleNodeMask = 1 }; o = d; o.Alignment = 0; o.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN; o.Format = f == 41 ? DXGI_FORMAT_R32_TYPELESS : DXGI_FORMAT_R16_TYPELESS; o.Flags = D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS; M9.zf = f; /* always in the state COMMON, no barriers needed */
        if (FAILED(ID3D12Device_CreateCommittedResource(M9.dv, &hp, D3D12_HEAP_FLAG_NONE, &o, D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource, (void **)&M9.z))) M9.z = NULL; static LONG n; if (n++ < 6) logf_("Monitor: depth picture of the right eye %ux%u, format %u, state %x, near plane %.3f%s", (uint32_t)d.Width, d.Height, d.Format, s, b, M9.z ? "" : " - NOT possible"); }
    if (i < 4 && M9.z) { ID3D12GraphicsCommandList *l = v2_raw(cmd); v2_bar(l, in, s, D3D12_RESOURCE_STATE_COPY_SOURCE); ID3D12GraphicsCommandList_CopyResource(l, M9.z, in); v2_bar(l, in, D3D12_RESOURCE_STATE_COPY_SOURCE, s); M9.zp[0] = m[10] / c; M9.zp[1] = b; M9.zFn = g_fn; }
    for (i = 0; i < 4; i++) if (M9.zo[i] && g_fn - M9.zoFn[i] > 60) { ID3D12Resource_Release(M9.zo[i]); M9.zo[i] = NULL; } ReleaseSRWLockExclusive(&v2cl);
}
static void mon_releasing(XrHandle sc) { /* without quad views: the game gives back the picture of an eye, both are complete */
    uint8_t *o = M9.o, *e[2]; ID3D12Resource *p[2]; int i; if (V.four || !o || g_fn - M9.oFn > 2 || M9.done == g_fn || M9.st <= 0 || !M9.sc || !mon_wanted()) return; for (i = 0; i < 2; i++) if (!(e[i] = *(uint8_t **)(o + 0xF0 + 8 * i))) return;
    if (sc != V2M(e[0], 0x28, XrHandle (*)(void *))(e[0]) && sc != V2M(e[1], 0x28, XrHandle (*)(void *))(e[1])) return; M9.done = g_fn; for (i = 0; i < 2; i++) if (!(p[i] = v2_image(e[i]))) return;
    D3D12_RESOURCE_DESC d; for (i = 0; i < 2; i++) { ((D3D12_RESOURCE_DESC *(STDMETHODCALLTYPE *)(ID3D12Resource *, D3D12_RESOURCE_DESC *))p[i]->lpVtbl->GetDesc)(p[i], &d); if (d.Format < 27 || d.Format > 29 || d.SampleDesc.Count != 1) { M9.st = -1; logf_("Monitor: own picture NOT possible (format %u, %u samples)", d.Format, d.SampleDesc.Count); return; } } mon_compose(NULL, p);
}
static void (*g_monO)(void *, void *);
static void v2_monitor(void *obj, void *rd) { /* the game copies the picture of the left eye into its window */
    uint8_t *o = obj; g_monSeen = M9.oFn = g_fn; M9.o = o; if (!v2_active) v2_sweep(0); if (M9.sc && !mon_wanted() && g_fn - M9.fn > 200) mon_free(); mon_ensure(o); void *was = *(void **)(o + 0xF0);
    g_monOwn = M9.sc && mon_wanted() && g_fn - M9.fn <= 2 && V2M(M9.sc, 0x30, void *(*)(void *))(M9.sc); if (g_monOwn) *(void **)(o + 0xF0) = M9.sc; g_monO(obj, rd); if (g_monOwn) *(void **)(o + 0xF0) = was; g_monOwn = 0;
}
static int mon_hook(void) { /* only for exactly this version of the game */
    uint8_t *base = (uint8_t *)GetModuleHandleW(NULL); void **vt = (void **)(base + V2_VT); DWORD old; if (!g_monOk || !v2_patch(base, 0) || vt[7] != (void *)(base + 0x12565C0) || vt[8] != (void *)(base + 0x1255BD0)) return 0;
    V.base = base; *(void **)&g_monO = vt[8]; if (!VirtualProtect(vt + 8, 8, PAGE_READWRITE, &old)) return 0; vt[8] = (void *)v2_monitor; VirtualProtect(vt + 8, 8, old, &old); return 1;
}
static void mon_work(void) { if (!M9.st && g_queue && mon_wanted()) mon_init(); } /* log thread */
