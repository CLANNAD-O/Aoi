struct PS_INPUT
{
    float4 pos : SV_POSITION;

    nointerpolation float4 params14 : PARAMS0;
    nointerpolation float4 params58 : PARAMS1;
    nointerpolation float  param9   : PARAM0;
    nointerpolation float4 color1   : COLOR0;
    nointerpolation float4 color2   : COLOR1;
    nointerpolation float2 sincos   : SINCOS0;
    nointerpolation uint   type     : TYPE0;

    float2 pixPos : TEXCOORD0;
    float2 uv     : TEXCOORD1;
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
    float2 q = (p - center) + 1e-6;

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

    float s_d = abs(d + th * 0.5) - th * 0.5;
    float s_mask = smoothstep(aa, -aa, s_d) * step(0.0001, th);

    float f_mask = smoothstep(aa, -aa, d);

    float4 fill = float4(input.color1.rgb * input.color1.a * f_mask, input.color1.a * f_mask);
    float4 stroke = float4(input.color2.rgb * input.color2.a * s_mask, input.color2.a * s_mask);

    return stroke + fill * (1.0 - stroke.a);
}

float sdRect(float2 p, float2 a, float2 b, float4 r)
{
    float2 halfSize = (b - a) * 0.5;
    float2 center = a + halfSize;
    p -= center;

    float2 s = step(0.0, p);
    float rad = lerp(lerp(r.x, r.y, s.x), lerp(r.w, r.z, s.x), s.y);
    rad = min(rad, min(halfSize.x, halfSize.y));

    float2 d = abs(p) - halfSize + rad;
    return min(max(d.x, d.y), 0.0) + length(max(d, 0.0)) - rad;
}

float4 shaderRect(PS_INPUT input)
{
    float2 p  = input.pixPos;
    float2 a  = input.params14.xy;
    float2 b  = input.params14.zw;
    float4 r  = input.params58;
    float  th = input.param9;

    float2 halfSize = abs(b - a) * 0.5;
    float2 center   = a + halfSize;
    float2 pRot     = fastMap(p, center, input.sincos);

    float d  = sdRect(pRot, a, b, r);
    float aa = pixelAA(p, 0.5);

    float s_d = abs(d + th * 0.5) - th * 0.5;
    float s_mask = smoothstep(aa, -aa, s_d) * step(0.0001, th);

    float f_mask = smoothstep(aa, -aa, d);

    float4 fill = float4(input.color1.rgb * input.color1.a * f_mask, input.color1.a * f_mask);
    float4 stroke = float4(input.color2.rgb * input.color2.a * s_mask, input.color2.a * s_mask);

    return stroke + fill * (1.0 - stroke.a);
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

    float2 center = (a + b + c) / 3.0;
    float2 pRot   = fastMap(p, center, input.sincos);

    float d  = sdTriangle(pRot, a, b, c);
    float aa = pixelAA(p, 0.5);

    float s_d = abs(d + th * 0.5) - th * 0.5;
    float s_mask = smoothstep(aa, -aa, s_d) * step(0.0001, th);

    float f_mask = smoothstep(aa, -aa, d);

    float4 fill = float4(input.color1.rgb * input.color1.a * f_mask, input.color1.a * f_mask);
    float4 stroke = float4(input.color2.rgb * input.color2.a * s_mask, input.color2.a * s_mask);

    return stroke + fill * (1.0 - stroke.a);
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
    float2 p  = input.pixPos;
    float2 a  = input.params14.xy;
    float2 b  = input.params14.zw;
    float  th = input.params58.x;

    float2 center = (a + b) * 0.5;
    float2 pRot   = fastMap(p, center, input.sincos);

    float d  = sdSegment(pRot, a, b) - th * 0.5;
    float aa = pixelAA(p, 0.5);

    float coverage = smoothstep(aa, -aa, d);

    float4 finalColor = input.color1;
    finalColor.a *= coverage;
    finalColor.rgb *= finalColor.a;

    return finalColor;
}

sampler pointSampler  : register(s0);
sampler linearSampler : register(s1);
Texture2D texture0     : register(t0);
Texture2D atlasTexture : register(t2);

float4 shaderImage(PS_INPUT input)
{
    float2 p = input.pixPos;
    float2 a = input.params14.xy;
    float2 b = input.params14.zw;

    float r = input.param9;
    float4 r4 = float4(r, r, r, r);

    float2 halfSize = abs(b - a) * 0.5;
    float2 center = a + halfSize;
    float2 pRot = fastMap(p, center, input.sincos);

    float2 size = max(b - a, float2(1e-4, 1e-4));
    float2 t = saturate((pRot - a) / size);
    float2 uv = lerp(input.params58.xy, input.params58.zw, t);
    float4 src = texture0.SampleLevel(linearSampler, uv, 0.0);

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
    float a = atlasTexture.SampleLevel(pointSampler, input.uv, 0.0).r;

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
    return float4(0, 0, 0, 0);
}
