// Original procedural scene for ludoris-test-renderer: instanced quads and rings generated entirely in the vertex
// shader, plus a fullscreen ALU-loop pass used as a tunable GPU load and a blit that scales the offscreen target.
cbuffer FrameConstants : register(b0)
{
    float gTime;
    float gAspect;      // width / height of the offscreen target
    uint  gSeed;
    uint  gLoopCount;   // iterations of the load pass for this draw
    uint  gQuadCount;
    uint  gRingCount;
    float2 gPad;
};

Texture2D gSource : register(t0);
SamplerState gLinear : register(s0);

uint Hash(uint x)
{
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float Rand01(uint h) { return float(h & 0xFFFFFFu) * (1.0 / 16777216.0); }

struct SceneVsOut
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    nointerpolation float ring : TEXCOORD1;
};

SceneVsOut VSScene(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    const uint h0 = Hash(iid * 2654435761u ^ gSeed);
    const uint h1 = Hash(h0 ^ 0x9e3779b9u);
    const uint h2 = Hash(h1 ^ 0x85ebca6bu);
    const uint h3 = Hash(h2 ^ 0xc2b2ae35u);

    const bool isRing = iid >= gQuadCount;
    const float speed = 0.2 + Rand01(h1) * 1.3;
    const float phase = Rand01(h2) * 6.2831853;
    const float2 home = float2(Rand01(h0), Rand01(h3)) * 2.0 - 1.0;
    const float2 drift = 0.08 * float2(sin(gTime * speed + phase), cos(gTime * speed * 0.8 + phase * 1.7));
    const float size = (isRing ? 0.05 : 0.02) + Rand01(h3 >> 3) * (isRing ? 0.12 : 0.05);
    const float spin = gTime * (Rand01(h1 >> 5) - 0.5) * 2.0;

    const float2 corner = float2((vid & 1) ? 1.0 : -1.0, (vid & 2) ? 1.0 : -1.0);
    float s, c;
    sincos(isRing ? 0.0 : spin, s, c);
    const float2 rotated = float2(corner.x * c - corner.y * s, corner.x * s + corner.y * c);

    SceneVsOut o;
    o.pos = float4(home + drift + float2(rotated.x * size / gAspect, rotated.y * size), 0.0, 1.0);
    o.uv = corner;
    o.color = float4(0.25 + 0.75 * Rand01(h0 >> 2), 0.25 + 0.75 * Rand01(h1 >> 2), 0.25 + 0.75 * Rand01(h2 >> 2), isRing ? 0.9 : 0.55);
    o.ring = isRing ? 1.0 : 0.0;
    return o;
}

float4 PSScene(SceneVsOut i) : SV_Target
{
    if (i.ring > 0.5)
    {
        const float r = length(i.uv);
        const float a = smoothstep(0.62, 0.70, r) * (1.0 - smoothstep(0.88, 0.96, r));
        return float4(i.color.rgb, i.color.a * a);
    }
    const float2 e = 1.0 - abs(i.uv);
    return float4(i.color.rgb, i.color.a * saturate(min(e.x, e.y) * 8.0));
}

struct FullVsOut
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

FullVsOut VSFull(uint vid : SV_VertexID)
{
    FullVsOut o;
    o.uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

// Dependent ALU chain whose trip count comes from a constant buffer, so it can be neither unrolled nor removed.
float4 PSLoad(FullVsOut i) : SV_Target
{
    float x = i.pos.x * 0.001 + float(gSeed & 255u) * 0.01;
    float y = i.pos.y * 0.001 + gTime;
    [loop]
    for (uint k = 0; k < gLoopCount; ++k)
    {
        x = frac(x * 1.6180339 + y);
        y = frac(y * 1.4142135 + x);
    }
    return float4(x * 0.0005, y * 0.0005, 0.0, 0.0);
}

float4 PSBlit(FullVsOut i) : SV_Target
{
    return float4(gSource.Sample(gLinear, i.uv).rgb, 1.0);
}
