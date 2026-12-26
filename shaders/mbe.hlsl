// MBE - todos os passes (Shader Model 5.0, somente pixel shaders)
cbuffer CB : register(b0)
{
    float2 srcTexel;     // 1 / resolucao capturada
    float2 lumaTexel;    // 1 / resolucao da luma (1/4)
    float  strength;     // 0..1
    float  sharpness;    // 0..1
    float  sceneCut;     // limiar do erro medio
    uint   frameIndex;
    uint   upscaleMode;  // 0 bilinear, 1 Catmull-Rom
    uint   samples;      // amostras do blur
    uint   flags;        // 1 = anti-ghost, 2 = dithering
    int    radius;       // raio da busca de movimento
    float  hudThreshold;
    float  crosshair;    // raio protegido no centro (fracao da altura)
    float  corners;      // tamanho dos cantos protegidos
    float  topBand;
    float  bottomBand;
    float3 pad;
};

Texture2D t0 : register(t0);
Texture2D t1 : register(t1);
Texture2D t2 : register(t2);
Texture2D t3 : register(t3);
Texture2D t4 : register(t4);
SamplerState sLin : register(s0);

struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

float Luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }

// ---- HUD: historico de estabilidade (meia resolucao) ----
// t0 = atual, t1 = anterior, t2 = pontuacao antiga
// Borda que fica identica quadro apos quadro sobe; pixel que muda cai rapido.
float PSHud(VSOut i) : SV_Target
{
    uint w, h; t0.GetDimensions(w, h);
    int2 mx = int2(w, h) - 1;
    int2 p = int2(i.uv * float2(w, h)) - 1;
    static const int2 o[6] = { int2(0,0), int2(1,0), int2(0,1), int2(1,1), int2(-2,0), int2(3,1) };
    float diff = 0, lo = 1, hi = 0;
    [unroll] for (int k = 0; k < 6; k++)
    {
        int3 q = int3(clamp(p + o[k], 0, mx), 0);
        float3 a = t0.Load(q).rgb;
        if (k < 4) { float3 d = abs(a - t1.Load(q).rgb); diff = max(diff, max(d.r, max(d.g, d.b))); }
        float l = Luma(a); lo = min(lo, l); hi = max(hi, l);
    }
    float old = t2.SampleLevel(sLin, i.uv, 0).r;
    if (diff > hudThreshold) return saturate(old - 0.45);
    return saturate(old + (hi - lo > 0.12 ? 0.1 : -0.01));
}

// t0 = pontuacao -> mascara final (dilatada) + zonas manuais. 1 = HUD
float PSMask(VSOut i) : SV_Target
{
    float m = 0;
    if (flags & 8)
    {
        uint w, h; t0.GetDimensions(w, h);
        int2 p = int2(i.pos.xy), mx = int2(w, h) - 1;
        [unroll] for (int y = -1; y <= 1; y++)
        [unroll] for (int x = -1; x <= 1; x++)
            m = max(m, t0.Load(int3(clamp(p + int2(x, y), 0, mx), 0)).r);
        m = smoothstep(0.55, 0.85, m);
    }
    float2 d = i.uv - 0.5;
    d.x *= srcTexel.y / srcTexel.x; // corrige proporcao
    if (crosshair > 0) m = max(m, 1 - smoothstep(crosshair * 0.8, crosshair, length(d)));
    float2 edge = min(i.uv, 1 - i.uv);
    if (edge.x < corners && edge.y < corners) m = 1;
    if (i.uv.y < topBand || i.uv.y > 1 - bottomBand) m = 1;
    return m;
}

// t0 = quadro, t1 = mascara -> r = luma 1/4, g = HUD
float2 PSLuma(VSOut i) : SV_Target
{
    float3 c = 0;
    float m = 0;
    static const float2 o[4] = { float2(-1,-1), float2(1,-1), float2(-1,1), float2(1,1) };
    [unroll] for (int k = 0; k < 4; k++)
    {
        float2 uv = i.uv + srcTexel * o[k];
        c += t0.SampleLevel(sLin, uv, 0).rgb;
        m = max(m, t1.SampleLevel(sLin, uv, 0).r);
    }
    return float2(Luma(c * 0.25), m);
}

// ---- Movimento: pixels de HUD nao votam ----
float BlockCost(float2 uv, float2 offset, float2 texel, float mip)
{
    static const float2 taps[5] = {
        float2(0,0), float2(-1.5,-0.75), float2(1.5,0.75), float2(-0.75,1.5), float2(0.75,-1.5) };
    float cost = 0, total = 0;
    [unroll] for (int k = 0; k < 5; k++)
    {
        float2 p = uv + taps[k] * texel;
        float2 a = t0.SampleLevel(sLin, p, mip).rg;
        float2 b = t1.SampleLevel(sLin, p + offset, mip).rg;
        float w = (1 - a.g) * (1 - b.g);
        cost += abs(a.r - b.r) * w;
        total += w;
    }
    return total > 0.5 ? cost / total : 1.0;
}

// 1/16 da captura: busca ampla. t0 = luma atual, t1 = anterior
float4 PSCoarse(VSOut i) : SV_Target
{
    float2 texel = lumaTexel * 4.0;
    float bestCost = BlockCost(i.uv, 0, texel, 2);
    float2 best = 0;
    [branch] if (bestCost > 0.006) // area parada: nem busca
    {
        [loop] for (int y = -radius; y <= radius; y++)
        [loop] for (int x = -radius; x <= radius; x++)
        {
            float2 o = float2(x, y) * texel;
            float c = BlockCost(i.uv, o, texel, 2) + length(float2(x, y)) * 0.0015;
            if (c < bestCost) { bestCost = c; best = o; }
        }
    }
    return float4(best, 0, 1);
}

// 1/8: escolhe entre candidatos vizinhos e refina. t2 = campo grosso
float4 PSRefine(VSOut i) : SV_Target
{
    float2 ts = lumaTexel * 4.0; // um texel do campo grosso em UV
    static const float2 n[5] = { float2(0,0), float2(1,0), float2(-1,0), float2(0,1), float2(0,-1) };
    float2 best = 0;
    float bestCost = BlockCost(i.uv, 0, lumaTexel * 2, 1);
    [unroll] for (int k = 0; k < 5; k++)
    {
        float2 o = t2.SampleLevel(sLin, i.uv + n[k] * ts, 0).xy;
        float c = BlockCost(i.uv, o, lumaTexel * 2, 1);
        if (c < bestCost - 0.0005) { bestCost = c; best = o; }
    }
    [loop] for (int level = 1; level >= 0; level--)
    {
        float2 texel = lumaTexel * (level == 1 ? 2.0 : 1.0);
        float2 center = best;
        bestCost = BlockCost(i.uv, center, texel, level);
        [loop] for (int y = -1; y <= 1; y++)
        [loop] for (int x = -1; x <= 1; x++)
        {
            if (x == 0 && y == 0) continue;
            float2 o = center + float2(x, y) * texel;
            float c = BlockCost(i.uv, o, texel, level);
            if (c < bestCost - 0.0005) { bestCost = c; best = o; }
        }
    }
    return float4(best, saturate(1.0 - bestCost * 6.0), 1);
}

float Med5(float a, float b, float c, float d, float e)
{
    float lo = max(min(a, b), min(c, d));
    float hi = min(max(a, b), max(c, d));
    return max(min(lo, hi), min(max(lo, hi), e));
}

// t0 = vetores brutos -> mediana em cruz (remove vetores isolados)
float4 PSMedian(VSOut i) : SV_Target
{
    uint w, h; t0.GetDimensions(w, h);
    float2 s = 1.0 / float2(w, h);
    float4 a = t0.SampleLevel(sLin, i.uv, 0);
    float4 b = t0.SampleLevel(sLin, i.uv + float2(s.x, 0), 0);
    float4 c = t0.SampleLevel(sLin, i.uv - float2(s.x, 0), 0);
    float4 d = t0.SampleLevel(sLin, i.uv + float2(0, s.y), 0);
    float4 e = t0.SampleLevel(sLin, i.uv - float2(0, s.y), 0);
    return float4(Med5(a.x, b.x, c.x, d.x, e.x), Med5(a.y, b.y, c.y, d.y, e.y), max(a.z, max(min(b.z, c.z), min(d.z, e.z))), 1);
}

// Erro apos compensacao de movimento. O mip 1x1 = media da tela (deteccao de corte)
float PSResidual(VSOut i) : SV_Target
{
    float2 mv = t2.SampleLevel(sLin, i.uv, 0).xy;
    return abs(t0.SampleLevel(sLin, i.uv, 2).r - t1.SampleLevel(sLin, i.uv + mv, 2).r);
}

float Noise(float2 p) // interleaved gradient noise, muda a cada quadro
{
    p += float(frameIndex % 64) * 5.588238;
    return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
}

// 1 = pixel parado (HUD, mira, legenda)
float StaticMask(float3 a, float3 b)
{
    float3 d = abs(a - b);
    return 1.0 - smoothstep(0.008, 0.035, max(d.r, max(d.g, d.b)));
}

float Hud(float2 uv) { return t4.SampleLevel(sLin, uv, 0).r; }

// t0 = atual, t1 = anterior, t2 = vetores, t3 = residual, t4 = mascara HUD
float4 PSBlur(VSOut i) : SV_Target
{
    float3 cur = t0.SampleLevel(sLin, i.uv, 0).rgb;
    float hud = Hud(i.uv);
    if (flags & 4) return float4(lerp(cur, float3(1, 0, 0), hud * 0.6), 1); // ver mascara
    float error = t3.SampleLevel(sLin, float2(0.5, 0.5), 6).r;
    if (strength <= 0 || hud > 0.95 || error > sceneCut) return float4(cur, 1);

    float4 m = t2.SampleLevel(sLin, i.uv, 0);
    float2 mv = m.xy * strength * (1 - hud) * smoothstep(0.1, 0.5, m.z);
    if (length(mv / srcTexel) < 0.75) return float4(cur, 1);
    if (flags & 1) mv *= 1.0 - StaticMask(cur, t1.SampleLevel(sLin, i.uv, 0).rgb);
    float pixels = length(mv / srcTexel);
    if (pixels < 0.75) return float4(cur, 1);

    uint count = clamp((uint)(pixels / 4.0), 3u, samples); // movimento curto = menos amostras
    float jitter = Noise(i.pos.xy);
    float3 sum = cur;
    float total = 1;
    [loop] for (uint k = 0; k < count; k++)
    {
        float t = (k + jitter) / count;
        float2 a = i.uv - mv * t;
        float2 b = a + m.xy;
        float w = 1 - Hud(a);                 // HUD nunca e arrastado
        float blend = 0.5 * t * (1 - Hud(b)); // nem vem do quadro anterior
        float3 c = lerp(t0.SampleLevel(sLin, a, 0).rgb, t1.SampleLevel(sLin, b, 0).rgb, blend);
        sum += c * w;
        total += w;
    }
    float3 result = sum / total;
    if (flags & 2) result += (Noise(i.pos.yx) - 0.5) / 255.0;
    return float4(result, 1);
}

float4 PSUpscale(VSOut i) : SV_Target
{
    if (upscaleMode == 0) return t0.SampleLevel(sLin, i.uv, 0);
    // Catmull-Rom em 9 taps bilineares
    float2 pos = i.uv / srcTexel;
    float2 center = floor(pos - 0.5) + 0.5;
    float2 f = pos - center;
    float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    float2 w3 = f * f * (-0.5 + 0.5 * f);
    float2 w12 = w1 + w2;
    float2 p0 = (center - 1) * srcTexel;
    float2 p12 = (center + w2 / w12) * srcTexel;
    float2 p3 = (center + 2) * srcTexel;
    float2 px[3] = { p0, p12, p3 };
    float2 wt[3] = { w0, w12, w3 };
    float4 sum = 0;
    [unroll] for (int y = 0; y < 3; y++)
    [unroll] for (int x = 0; x < 3; x++)
        sum += t0.SampleLevel(sLin, float2(px[x].x, px[y].y), 0) * wt[x].x * wt[y].y;
    return saturate(sum);
}

// Contrast Adaptive Sharpening (versao leve de 5 taps)
float4 PSCas(VSOut i) : SV_Target
{
    uint w, h; t0.GetDimensions(w, h);
    int3 p = int3(i.uv * float2(w, h), 0);
    int2 mx = int2(w - 1, h - 1);
    float3 e = t0.Load(p).rgb;
    float3 b = t0.Load(int3(clamp(p.xy + int2(0, -1), 0, mx), 0)).rgb;
    float3 d = t0.Load(int3(clamp(p.xy + int2(-1, 0), 0, mx), 0)).rgb;
    float3 f = t0.Load(int3(clamp(p.xy + int2(1, 0), 0, mx), 0)).rgb;
    float3 g = t0.Load(int3(clamp(p.xy + int2(0, 1), 0, mx), 0)).rgb;
    float3 mn = min(e, min(min(b, d), min(f, g)));
    float3 hi = max(e, max(max(b, d), max(f, g)));
    float3 amp = sqrt(saturate(min(mn, 1.0 - hi) / max(hi, 1e-4)));
    float3 wgt = amp * (-1.0 / lerp(8.0, 5.0, sharpness));
    float3 o = (e + (b + d + f + g) * wgt) / (1.0 + 4.0 * wgt);
    return float4(saturate(lerp(e, o, saturate(sharpness * 2.0))), 1);
}
