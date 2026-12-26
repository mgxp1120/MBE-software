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
};

Texture2D t0 : register(t0);
Texture2D t1 : register(t1);
Texture2D t2 : register(t2);
Texture2D t3 : register(t3);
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

// t0 = quadro capturado -> luma 1/4 (4 taps bilineares cobrem 4x4 pixels)
float PSLuma(VSOut i) : SV_Target
{
    float3 c = 0;
    c += t0.SampleLevel(sLin, i.uv + srcTexel * float2(-1, -1), 0).rgb;
    c += t0.SampleLevel(sLin, i.uv + srcTexel * float2( 1, -1), 0).rgb;
    c += t0.SampleLevel(sLin, i.uv + srcTexel * float2(-1,  1), 0).rgb;
    c += t0.SampleLevel(sLin, i.uv + srcTexel * float2( 1,  1), 0).rgb;
    return Luma(c * 0.25);
}

float BlockCost(float2 uv, float2 offset, float2 texel, float mip)
{
    static const float2 taps[9] = {
        float2(0,0), float2(-1.5,0), float2(1.5,0), float2(0,-1.5), float2(0,1.5),
        float2(-1.5,-1.5), float2(1.5,-1.5), float2(-1.5,1.5), float2(1.5,1.5) };
    float cost = 0;
    [unroll] for (int k = 0; k < 9; k++)
    {
        float2 p = uv + taps[k] * texel;
        cost += abs(t0.SampleLevel(sLin, p, mip).r - t1.SampleLevel(sLin, p + offset, mip).r);
    }
    return cost / 9.0;
}

// t0 = luma atual, t1 = luma anterior. Saida: xy = deslocamento UV (atual -> anterior), z = confianca
float4 PSMotion(VSOut i) : SV_Target
{
    float2 best = 0;
    // Busca grossa (mip 2 = 1/16 da captura): alcanca giros de camera rapidos
    float2 texel = lumaTexel * 4.0;
    float zeroCost = BlockCost(i.uv, 0, texel, 2);
    float bestCost = zeroCost;
    [loop] for (int y = -radius; y <= radius; y++)
    [loop] for (int x = -radius; x <= radius; x++)
    {
        float2 o = float2(x, y) * texel;
        // pequena penalidade para vetores longos evita ruido em areas lisas
        float c = BlockCost(i.uv, o, texel, 2) + length(float2(x, y)) * 0.0015;
        if (c < bestCost) { bestCost = c; best = o; }
    }
    // Refinamento nos mips 1 e 0
    [loop] for (int level = 1; level >= 0; level--)
    {
        texel = lumaTexel * (level == 1 ? 2.0 : 1.0);
        float2 center = best;
        bestCost = BlockCost(i.uv, center, texel, level);
        [loop] for (int ry = -1; ry <= 1; ry++)
        [loop] for (int rx = -1; rx <= 1; rx++)
        {
            float2 o = center + float2(rx, ry) * texel;
            float c = BlockCost(i.uv, o, texel, level);
            if (c < bestCost - 0.0005) { bestCost = c; best = o; }
        }
    }
    float confidence = saturate(1.0 - bestCost * 6.0);
    // Se "parado" explica tao bem quanto o vetor, fica parado
    if (BlockCost(i.uv, 0, lumaTexel, 0) <= bestCost + 0.004) best = 0;
    return float4(best, confidence, 1);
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
    return float4(Med5(a.x, b.x, c.x, d.x, e.x), Med5(a.y, b.y, c.y, d.y, e.y), a.z, 1);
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

// t0 = atual, t1 = anterior, t2 = vetores, t3 = residual
float4 PSBlur(VSOut i) : SV_Target
{
    float3 cur = t0.SampleLevel(sLin, i.uv, 0).rgb;
    float error = t3.SampleLevel(sLin, float2(0.5, 0.5), 6).r;
    if (strength <= 0 || error > sceneCut) return float4(cur, 1); // corte de cena

    float4 m = t2.SampleLevel(sLin, i.uv, 0);
    float2 mv = m.xy * strength * smoothstep(0.1, 0.5, m.z);
    if (flags & 1)
    {
        float3 prev = t1.SampleLevel(sLin, i.uv, 0).rgb;
        mv *= 1.0 - StaticMask(cur, prev);
    }
    float pixels = length(mv / srcTexel);
    if (pixels < 0.75) return float4(cur, 1);

    float jitter = Noise(i.pos.xy);
    float3 sum = cur;
    float total = 1;
    [loop] for (uint k = 0; k < samples; k++)
    {
        float t = (k + jitter) / samples;
        float2 a = i.uv - mv * t;          // ponto no quadro atual
        float2 b = a + m.xy;               // mesmo ponto no quadro anterior
        float3 ca = t0.SampleLevel(sLin, a, 0).rgb;
        float3 cb = t1.SampleLevel(sLin, b, 0).rgb;
        float w = 1;
        if (flags & 1) // nao arrasta HUD para dentro do fundo em movimento
            w = 1.0 - 0.95 * StaticMask(ca, t1.SampleLevel(sLin, a, 0).rgb);
        sum += lerp(ca, cb, 0.5 * t) * w;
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
