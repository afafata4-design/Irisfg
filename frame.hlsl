// Shared resources
Texture2D<float4> prevT : register(t0);
Texture2D<float4> curT  : register(t1);
Texture2D<int2>   mvT   : register(t2);
RWTexture2D<int2> mvOut : register(u0);
SamplerState lin : register(s0);

cbuffer C : register(b0) { uint2 size; float t; float pad; };

static const int BLOCK = 16;

float luma(float4 c) { return dot(c.rgb, float3(0.299, 0.587, 0.114)); }

// SAD over a 16x16 block, sampling every 2nd pixel (64 taps) to stay cheap on Iris Xe
float sad(int2 base, int2 mv)
{
    float s = 0;
    int2 mx = (int2)size - 1;
    [loop] for (int y = 0; y < BLOCK; y += 2)
    [loop] for (int x = 0; x < BLOCK; x += 2)
    {
        int2 p = min(base + int2(x, y), mx);
        int2 q = clamp(p + mv, int2(0, 0), mx);
        s += abs(luma(curT.Load(int3(p, 0))) - luma(prevT.Load(int3(q, 0))));
    }
    return s;
}

// One thread per 16x16 block. mv satisfies: cur(p) ~= prev(p + mv)
[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    uint2 blocks = (size + BLOCK - 1) / BLOCK;
    if (any(id.xy >= blocks)) return;
    int2 base = int2(id.xy) * BLOCK;

    int2 best = 0;
    float bestS = sad(base, best) * 0.9; // bias toward zero motion

    // coarse search +-8, step 2
    [loop] for (int dy = -8; dy <= 8; dy += 2)
    [loop] for (int dx = -8; dx <= 8; dx += 2)
    {
        float s = sad(base, int2(dx, dy));
        if (s < bestS) { bestS = s; best = int2(dx, dy); }
    }
    // refine +-1
    int2 c = best;
    [loop] for (int ry = -1; ry <= 1; ry++)
    [loop] for (int rx = -1; rx <= 1; rx++)
    {
        int2 m = c + int2(rx, ry);
        float s = sad(base, m);
        if (s < bestS) { bestS = s; best = m; }
    }
    mvOut[id.xy] = best;
}

float4 VSMain(uint id : SV_VertexID) : SV_Position
{
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}

// Interpolated frame at time t between prev (0) and cur (1)
float4 PSMain(float4 pos : SV_Position) : SV_Target
{
    int2 mv = mvT.Load(int3(int2(pos.xy) / BLOCK, 0));
    float2 uv = pos.xy / float2(size);
    float2 d = float2(mv) / float2(size);
    float4 a = prevT.SampleLevel(lin, uv + d * t, 0);
    float4 b = curT.SampleLevel(lin, uv - d * (1.0 - t), 0);
    return lerp(a, b, t);
}
