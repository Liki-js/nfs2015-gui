Texture2D<float4> source : register(t0);
SamplerState linear_clamp : register(s0);

cbuffer PassParameters : register(b0) {
    float4 params;
    float4 paired_weights[4];
};

float3 srgb_encode(float3 intensity) {
    intensity = saturate(intensity);
    return lerp(12.92 * intensity, 1.055 * pow(intensity, 1.0 / 2.4) - 0.055,
                step(0.0031308, intensity));
}

float4 downsample(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    return source.SampleLevel(linear_clamp, uv, 0);
}

float4 downsample_region(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    return source.SampleLevel(linear_clamp, uv * params.zw + params.xy, 0);
}

float4 gaussian(float2 uv) {
    // Combine neighboring taps without creating gaps as the radius changes.
    float4 value = source.SampleLevel(linear_clamp, uv, 0) * params.z;
    [loop]
    for (int pair = 0; pair < (int)params.w; ++pair) {
        const float4 weights = paired_weights[pair / 2];
        const float2 tap = (pair & 1) != 0 ? weights.zw : weights.xy;
        const float2 delta = params.xy * tap.x;
        value += (source.SampleLevel(linear_clamp, uv + delta, 0) +
                  source.SampleLevel(linear_clamp, uv - delta, 0)) * tap.y;
    }
    return value;
}

float4 horizontal(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    return gaussian(uv);
}

float4 vertical(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    return float4(srgb_encode(gaussian(uv).rgb), 1.0);
}

