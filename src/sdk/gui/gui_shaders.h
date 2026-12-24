#pragma once

namespace Aoi::Gui
{
    inline constexpr const char* g_VertexShaderText = R"(
cbuffer vertexBuffer : register(b0)
{
    float4x4 ProjectionMatrix;
};

struct VS_INPUT
{
    float4 params14 : PARAMS0;
    float4 params58 : PARAMS1;
    float4 params912 : PARAMS2;
    float param13 : PARAM0;
    float param14 : PARAM1;

    float4 color1 : COLOR0;
    float4 color2 : COLOR1;

    float2 sincos : SINCOS0;
    uint type : TYPE0;
};

struct VS_OUTPUT
{
    float4 pos : SV_POSITION;

    float4 params14 : PARAMS0;
    float4 params58 : PARAMS1;
    float4 params912 : PARAMS2;
    float param13 : PARAM0;
    float param14 : PARAM1;

    float4 color1 : COLOR0;
    float4 color2 : COLOR1;

    float2 pixPos : TEXCOORD0;
    float2 sincos : SINCOS0;
    nointerpolation uint type : TYPE0;
};

float2 safeNormalize(float2 v, float2 fallback)
{
    float lenSq = dot(v, v);
    return (lenSq > 1e-10) ? (v * rsqrt(lenSq)) : fallback;
}

float2 rotate(float2 p, float2 c, float2 sc)
{
    float2 d = p - c;
    return c + float2(
        d.x * sc.y + d.y * sc.x,
       -d.x * sc.x + d.y * sc.y
    );
}

float2 calcEllipse(VS_INPUT input, uint vertId)
{
    float2 center = input.params14.xy;
    float2 r = input.params14.zw + 1.0;

    float2 tl = rotate(center - r, center, input.sincos);
    float2 tr = rotate(float2(center.x + r.x, center.y - r.y), center, input.sincos);
    float2 br = rotate(center + r, center, input.sincos);
    float2 bl = rotate(float2(center.x - r.x, center.y + r.y), center, input.sincos);

    float2 rotated[6] = { tl, tr, bl, bl, tr, br };
    return rotated[vertId];
}

float2 calcRect(VS_INPUT input, uint vertId)
{
    float2 tl = input.params14.xy - 1.0;
    float2 br = input.params14.zw + 1.0;

    float2 center = (tl + br) * 0.5;
    float2 tr = rotate(float2(br.x, tl.y), center, input.sincos);
    float2 bl = rotate(float2(tl.x, br.y), center, input.sincos);
    tl = rotate(tl, center, input.sincos);
    br = rotate(br, center, input.sincos);

    float2 rotated[6] = { tl, tr, bl, bl, tr, br };
    return rotated[vertId];
}

float2 calcGlyphRect(VS_INPUT input, uint vertId)
{
    float2 tl = input.params14.xy;
    float2 br = input.params14.zw;

    float2 center = (tl + br) * 0.5;
    float2 tr = rotate(float2(br.x, tl.y), center, input.sincos);
    float2 bl = rotate(float2(tl.x, br.y), center, input.sincos);
    tl = rotate(tl, center, input.sincos);
    br = rotate(br, center, input.sincos);

    float2 rotated[6] = { tl, tr, bl, bl, tr, br };
    return rotated[vertId];
}

float2 calcTriangle(VS_INPUT input, uint vertId)
{
    float2 a = input.params14.xy;
    float2 b = input.params14.zw;
    float2 c = input.params58.xy;
    float th = input.params58.z;
    float padding = th + 2.0;

    float2 center = (a + b + c) / 3.0;
    a = rotate(a, center, input.sincos);
    b = rotate(b, center, input.sincos);
    c = rotate(c, center, input.sincos);

    // Emit degenerate second triangle for vertices 3..5 (DrawInstanced uses 6 vertices).
    if (vertId >= 3)
        return a;

    float2 p[3] = { a, b, c };
    float2 current = p[vertId];

    float2 prev = p[(vertId + 2) % 3];
    float2 next = p[(vertId + 1) % 3];

    float2 dir1 = safeNormalize(current - prev, float2(1.0, 0.0));
    float2 dir2 = safeNormalize(current - next, float2(0.0, 1.0));
    float2 outDir = safeNormalize(dir1 + dir2, dir1);

    float cosA = clamp(dot(dir1, dir2), -1.0, 1.0);
    float sinA = sqrt(max(0.0, 1.0 - cosA * cosA));
    float expandDist = padding / max(0.1, sinA);

    return current + outDir * expandDist;
}

float2 calcLine(VS_INPUT input, uint vertId)
{
    float2 a = input.params14.xy;
    float2 b = input.params14.zw;
    float th = input.params58.x;

    float2 center = (a + b) * 0.5;
    a = rotate(a, center, input.sincos);
    b = rotate(b, center, input.sincos);

    float2 dir = safeNormalize(b - a, float2(1.0, 0.0));
    float halfExtent = (th + 2.0) * 0.5;
    float2 normal = float2(-dir.y, dir.x) * halfExtent;
    float2 capExt = dir * halfExtent;

    float2 aExt = a - capExt;
    float2 bExt = b + capExt;

    float2 tl = aExt - normal;
    float2 bl = aExt + normal;
    float2 tr = bExt - normal;
    float2 br = bExt + normal;

    float2 rotated[6] = { tl, tr, bl, bl, tr, br };
    return rotated[vertId];
}

VS_OUTPUT main(VS_INPUT input, uint vertId : SV_VertexID)
{
    input.sincos.x = -input.sincos.x;

    VS_OUTPUT output;
    output.pixPos = float2(0.0f, 0.0f);

    switch (input.type)
    {
        case 1: output.pixPos = calcEllipse(input, vertId); break;
        case 7:
        {
            float2 vert_to_uv[6] = { {0,0}, {1,0}, {0,1}, {0,1}, {1,0}, {1,1} };

            float2 uvMin = input.params58.xy;
            float2 uvMax = input.params58.zw;

            input.params58.xy = lerp(uvMin, uvMax, vert_to_uv[vertId]);
            output.pixPos = calcGlyphRect(input, vertId);
            break;
        }
        case 5:
        {
            float2 a = input.params14.xy;
            float2 b = input.params14.zw;
            input.params14.xy = min(a, b);
            input.params14.zw = max(a, b);
            output.pixPos = calcRect(input, vertId);
            break;
        }
        case 2:
        {
            float2 a = input.params14.xy;
            float2 b = input.params14.zw;
            input.params14.xy = min(a, b);
            input.params14.zw = max(a, b);
            output.pixPos = calcRect(input, vertId);
            break;
        }
        case 3: output.pixPos = calcTriangle(input, vertId); break;
        case 4: output.pixPos = calcLine(input, vertId); break;
    }

    output.params14 = input.params14;
    output.params58 = input.params58;
    output.params912 = input.params912;
    output.param13 = input.param13;
    output.param14 = input.param14;
    output.color1 = input.color1;
    output.color2 = input.color2;
    output.sincos = input.sincos;
    output.type = input.type;
    output.pos = mul(ProjectionMatrix, float4(output.pixPos, 0.f, 1.f));

    return output;
}
)";

    inline constexpr const char* g_PixelShaderText = R"(
struct PS_INPUT
{
    float4 pos : SV_POSITION;

    float4 params14 : PARAMS0;
    float4 params58 : PARAMS1;
    float4 params912 : PARAMS2;
    float param13 : PARAM0;
    float param14 : PARAM1;

    float4 color1 : COLOR0;
    float4 color2 : COLOR1;

    float2 pixPos : TEXCOORD0;
    float2 sincos : SINCOS0;
    nointerpolation uint type : TYPE0;
};

float2 fastMap(float2 p, float2 center, float2 sincos)
{
    float2 d = p - center;
    return center + float2(
        d.x * sincos.y + d.y * sincos.x,
       -d.x * sincos.x + d.y * sincos.y
    );
}

float pixelAA(float2 p, float scale)
{
    float2 fw = fwidth(p);
    return max(max(fw.x, fw.y), 1e-4) * scale;
}

float sdEllipse(float2 p, float2 center, float2 r)
{
    float2 safeR = max(r, float2(1e-4, 1e-4));
    float2 q = (p - center) + 1e-6f;

    float k1 = length(q / safeR);
    float k2 = length(q / (safeR * safeR));
    return (k1 - 1.0) * k1 / max(k2, 1e-6);
}

float4 shaderEllipse(PS_INPUT input)
{
    float2 p      = input.pixPos;
    float2 center = input.params14.xy;
    float2 r      = input.params14.zw;
    float  th     = input.params58.x;

    float2 pRot = fastMap(p, center, input.sincos);

    float d  = sdEllipse(pRot, center, r);
    float aa = pixelAA(p, 0.7);

    float s_d = abs(d + th * 0.5f) - th * 0.5f;
    float s_mask = smoothstep(aa, -aa, s_d) * step(0.0001f, th);

    float f_mask = smoothstep(aa, -aa, d);
    f_mask = saturate(f_mask - s_mask);

    float4 fill = float4(input.color1.rgb * input.color1.a * f_mask, input.color1.a * f_mask);
    float4 stroke = float4(input.color2.rgb * input.color2.a * s_mask, input.color2.a * s_mask);

    return stroke + fill;
}

float sdRect(float2 p, float2 a, float2 b, float4 r)
{
    float2 halfSize = (b - a) * 0.5;
    float2 center = a + halfSize;
    p -= center;

    float2 s = step(0.0, p);
    float rad = lerp(lerp(r.x, r.y, s.x), lerp(r.w, r.z, s.x), s.y);

    float2 d = abs(p) - halfSize + rad;
    return min(max(d.x, d.y), 0.0) + length(max(d, 0.0)) - rad;
}

float4 shaderRect(PS_INPUT input)
{
    float2 p  = input.pixPos;
    float2 a  = input.params14.xy;
    float2 b  = input.params14.zw;
    float4 r  = input.params58;
    float  th = input.params912.x;

    float2 halfSize = abs(b - a) * 0.5;
    float2 center   = a + halfSize;
    float2 pRot     = fastMap(p, center, input.sincos);

    float d  = sdRect(pRot, a, b, r);
    float aa = pixelAA(p, 0.5);

    float s_d = abs(d + th * 0.5) - th * 0.5;
    float s_mask = smoothstep(aa, -aa, s_d) * step(0.0001, th);

    float f_mask = smoothstep(aa, -aa, d);
    f_mask = saturate(f_mask - s_mask);

    float4 fill = float4(input.color1.rgb * input.color1.a * f_mask, input.color1.a * f_mask);
    float4 stroke = float4(input.color2.rgb * input.color2.a * s_mask, input.color2.a * s_mask);

    return stroke + fill;
}

float sdTriangle(float2 p, float2 a, float2 b, float2 c)
{
    float2 e0 = b - a, e1 = c - b, e2 = a - c;
    float2 v0 = p - a, v1 = p - b, v2 = p - c;
    float2 pq0 = v0 - e0 * clamp(dot(v0, e0) / max(dot(e0, e0), 1e-6), 0.0, 1.0);
    float2 pq1 = v1 - e1 * clamp(dot(v1, e1) / max(dot(e1, e1), 1e-6), 0.0, 1.0);
    float2 pq2 = v2 - e2 * clamp(dot(v2, e2) / max(dot(e2, e2), 1e-6), 0.0, 1.0);
    float s = sign(e0.x * e2.y - e0.y * e2.x);
    float2 d = min(min(float2(dot(pq0, pq0), s * (v0.x * e0.y - v0.y * e0.x)),
                       float2(dot(pq1, pq1), s * (v1.x * e1.y - v1.y * e1.x))),
                       float2(dot(pq2, pq2), s * (v2.x * e2.y - v2.y * e2.x)));
    return -sqrt(max(d.x, 0.0)) * sign(d.y);
}

float4 shaderTriangle(PS_INPUT input)
{
    float2 p  = input.pixPos;
    float2 a  = input.params14.xy;
    float2 b  = input.params14.zw;
    float2 c  = input.params58.xy;
    float th  = input.params58.z;

    float2 center = (a + b + c) / 3.0f;
    float2 pRot   = fastMap(p, center, input.sincos);

    float d  = sdTriangle(pRot, a, b, c);
    float aa = pixelAA(p, 0.5);

    float s_d = abs(d + th * 0.5f) - th * 0.5f;
    float s_mask = smoothstep(aa, -aa, s_d) * step(0.0001f, th);

    float f_mask = smoothstep(aa, -aa, d);
    f_mask = saturate(f_mask - s_mask);

    float4 fill = float4(input.color1.rgb * input.color1.a * f_mask, input.color1.a * f_mask);
    float4 stroke = float4(input.color2.rgb * input.color2.a * s_mask, input.color2.a * s_mask);

    return stroke + fill;
}

float sdSegment(float2 p, float2 a, float2 b)
{
    float2 pa = p - a;
    float2 ba = b - a;
    float denom = dot(ba, ba);
    float h = (denom > 1e-6) ? saturate(dot(pa, ba) / denom) : 0.0;
    return length(pa - ba * h);
}

float4 shaderLine(PS_INPUT input)
{
    float2 p = input.pixPos;

    float2 a  = input.params14.xy;
    float2 b  = input.params14.zw;
    float  th = input.params58.x;

    float4 fillColor = input.color1;

    float2 center = (a + b) * 0.5;
    float2 pRot   = fastMap(p, center, input.sincos);

    float d = sdSegment(pRot, a, b) - th * 0.5;
    float aa = pixelAA(p, 0.5);

    float coverage = smoothstep(aa, -aa, d);

    float4 finalColor = fillColor;
    finalColor.a *= coverage;
    finalColor.rgb *= finalColor.a;

    return finalColor;
}

sampler sampler0 : register(s0);
Texture2D texture0 : register(t0);
Texture2D atlasTexture : register(t2);
float4 shaderImage(PS_INPUT input)
{
    float2 p = input.pixPos;
    float2 a = input.params14.xy;
    float2 b = input.params14.zw;

    float r = input.params912.x;
    float4 r4 = float4(r, r, r, r);

    float2 halfSize = abs(b - a) * 0.5;
    float2 center = a + halfSize;
    float2 pRot = fastMap(p, center, input.sincos);

    float2 size = max(b - a, float2(1e-4, 1e-4));
    float2 t = saturate((pRot - a) / size);
    float2 uv = lerp(input.params58.xy, input.params58.zw, t);
    float4 src = texture0.Sample(sampler0, uv);

    float d = sdRect(pRot, a, b, r4);
    float aa = pixelAA(p, 0.5);

    float mask = smoothstep(aa, -aa, d);

    float4 finalColor = src * input.color1;
    finalColor.a *= mask;
    finalColor.rgb *= finalColor.a;

    return finalColor;
}

float4 shaderGlyph(PS_INPUT input)
{
    float2 uv = input.params58.xy;
    float a = atlasTexture.Sample(sampler0, uv).r;

    float4 col = input.color1;
    col.a *= a;
    col.rgb *= col.a;
    return col;
}

float4 main(PS_INPUT input) : SV_Target
{
    input.sincos.x = -input.sincos.x;
    switch (input.type)
    {
        case 1: return shaderEllipse(input);
        case 2: return shaderRect(input);
        case 3: return shaderTriangle(input);
        case 4: return shaderLine(input);
        case 5: return shaderImage(input);
        case 7: return shaderGlyph(input);
    }
    return float4(0,0,0,0);
}
)";
}
