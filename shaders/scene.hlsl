cbuffer SceneParameters : register(b0) {
    float4 params; // aspect, active seconds, inverse width, inverse height
    float4 demonstration; // alternate contrast fixture
};

float hash(float x) {
    return frac(sin(x * 127.1 + 41.7) * 43758.5453);
}

float band(float x, float half_width, float aa) {
    return 1.0 - smoothstep(half_width, half_width + aa, abs(x));
}

float3 skyline(float3 color, float2 p, float layer, float aspect) {
    const float skyline_x = (p.x + 1.55 + layer * 0.11) * (15.0 + layer * 11.0);
    const float slot = floor(skyline_x);
    const float column = frac(skyline_x);
    const float height = 0.045 + pow(hash(slot + layer * 36.0), 2.1) * (0.29 - layer * 0.06);
    const float top = p.y + height;
    const float face = step(0.0, top) * step(0.09 + layer * 0.03, column) * step(column, 0.93);
    const float lower_edge = step(p.y, 0.008);
    const float face_end = 1.0 - smoothstep(0.08, 0.36, p.y);
    float3 concrete = lerp(float3(0.105, 0.117, 0.177), float3(0.052, 0.062, 0.099), layer);
    concrete *= (0.79 + 0.29 * hash(slot + 63.0)) * (0.82 + 0.18 * step(column, 0.67));

    const float wx = skyline_x * 4.0;
    const float wy = p.y * (91.0 + layer * 53.0);
    const float lamp_id = floor(wx) + 29.0 * floor(wy) + 211.0 * layer;
    const float window_shape = band(frac(wx) - 0.5, 0.16, 0.08) * band(frac(wy) - 0.55, 0.11, 0.07);
    const float window_lit = step(0.62 + layer * 0.12, hash(lamp_id));
    const float warm = saturate(1.0 - hash(lamp_id + 7.0) * 1.7);
    const float3 glass = lerp(float3(0.18, 0.32, 0.43), float3(0.82, 0.44, 0.20), warm);
    concrete += glass * window_shape * window_lit * (0.78 - layer * 0.27);
    const float rooftop = 1.0 - smoothstep(0.001, 0.004 + aspect * params.z, abs(top));
    concrete += float3(0.30, 0.23, 0.32) * rooftop * step(0.84, hash(slot + 10.0));
    return lerp(color, concrete, face * lower_edge * face_end);
}

float3 motorway(float3 color, float2 p) {
    const float y = max(p.y, 0.001);
    const float center = -0.055 + 0.53 * y * y;
    const float x = p.x - center;
    const float half_width = 0.033 + 1.08 * y;
    const float road_x = x / half_width;
    const float pavement = 1.0 - smoothstep(1.0, 1.055, abs(road_x));
    const float texture_id = floor(x / y * 102.0) + floor(1.0 / y * 112.0) * 131.0;
    float3 asphalt = lerp(float3(0.154, 0.153, 0.195), float3(0.076, 0.091, 0.136), saturate(y * 1.65));
    asphalt += (hash(texture_id) - 0.5) * 0.023 * smoothstep(0.06, 0.25, y);
    const float edge = band(abs(road_x) - 0.92, 0.004, max(fwidth(road_x), 0.002));
    asphalt += edge * float3(0.30, 0.36, 0.43);

    const float distance = 1.0 / (y + 0.025);
    const float dash = smoothstep(0.25, 0.34, frac(distance * 0.78 + params.y * 2.1));
    const float lane = band(abs(road_x) - 0.32, 0.006, max(fwidth(road_x), 0.002));
    asphalt += lane * dash * float3(0.37, 0.39, 0.43) * smoothstep(0.01, 0.13, y);
    const float side_light = exp(-7.0 * abs(abs(road_x) - 1.04));
    float3 light_color = x < 0.0 ? float3(0.38, 0.15, 0.08) : float3(0.08, 0.24, 0.34);
    asphalt += side_light * light_color * (0.09 + 0.095 * cos(distance * 1.8));

    float3 ground = color + light_color * side_light * (0.22 + 0.12 * cos(distance * 1.8));
    const float barrier = band(abs(road_x) - 1.15, 0.021, max(fwidth(road_x), 0.004));
    ground += barrier * float3(0.16, 0.18, 0.24) * smoothstep(0.035, 0.15, y);
    return lerp(color, lerp(ground, asphalt, pavement), smoothstep(0.017, 0.054, p.y));
}

float3 light_posts(float3 color, float2 p, float side) {
    [unroll]
    for (int i = 0; i < 5; ++i) {
        const float scale = 0.17 + 0.83 * pow(0.66, (float)i);
        const float2 base = float2(side * (0.055 + 0.72 * scale) + 0.05, 0.54 * scale);
        const float2 head = base + float2(-side * 0.058, -0.66) * scale;
        const float pole = band(p.x - base.x, 0.003 * scale, max(fwidth(p.x), 0.001)) *
                           step(head.y + 0.018 * scale, p.y) * step(p.y, base.y);
        color = lerp(color, float3(0.055, 0.064, 0.092), pole * 0.94);
        const float beam = band(p.y - head.y - 0.016 * scale, 0.003 * scale, max(fwidth(p.y), 0.001)) *
                           step(min(head.x, base.x), p.x) * step(p.x, max(head.x, base.x));
        color = lerp(color, float3(0.098, 0.117, 0.164), beam);
        const float2 light = (p - head) / scale;
        const float3 glow = side < 0.0 ? float3(1.0, 0.50, 0.27) : float3(0.35, 0.72, 1.0);
        const float halo = exp(-length(light * float2(1.0, 1.30)) * 30.0);
        const float bulb = band(light.x, 0.013, 0.006) * band(light.y, 0.003, 0.005);
        color += glow * (halo * 0.55 + bulb * 0.83);
    }
    return color;
}

float3 srgb_decode(float3 display) {
    display = saturate(display);
    return lerp(display / 12.92, pow((display + 0.055) / 1.055, 2.4),
                step(0.04045, display));
}

float3 contrast_pattern(float2 pixel, float2 uv) {
    const float2 cell = frac(pixel / 64.0);
    const float axis = min(cell.x, cell.y);
    const float detail = min(frac(pixel.x / 8.0), frac(pixel.y / 8.0));
    float3 slate = lerp(float3(0.97, 0.95, 0.89), float3(0.16, 0.23, 0.28), 1.0 - step(0.03125, axis));
    slate *= 0.84 + 0.16 * step(0.125, detail);
    const float checker = fmod(floor(pixel.x / 8.0) + floor(pixel.y / 8.0), 2.0);
    if (uv.y > 0.31 && uv.y < 0.60) {
        slate = lerp(float3(0.08, 0.15, 0.20), float3(0.98, 0.96, 0.86), checker);
    }
    if (uv.y >= 0.67 && uv.y <= 0.75) {
        slate = uv.x < 0.50 ? float3(0.96, 0.42, 0.20) : float3(0.11, 0.68, 0.75);
    }
    // Pixel glyphs are part of the source frame, so the word blurs just like the grid.
    const int2 label = int2(floor(fmod(pixel + float2(21, 4), float2(192, 110)) / 3));
    const uint masks[4] = { 0x799797, 0xf11111, 0x699999, 0x995797 };
    const int column = label.x % 5;
    if (label.x < 20 && label.y < 6 && column < 4) {
        const uint bit = 1u << (label.y * 4 + column);
        if ((masks[label.x / 5] & bit) != 0u) slate = float3(0.13, 0.17, 0.23);
    }
    const float moving = frac(params.y * 0.27);
    if (abs(uv.x - moving) < 0.009 && uv.y > 0.23 && uv.y < 0.84) {
        slate = float3(0.99, 0.54, 0.24);
    }
    return slate;
}

float4 night_scene(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    if (demonstration.x > 0.5) return float4(srgb_decode(contrast_pattern(position.xy, uv)), 1.0);
    const float aspect = params.x;
    const float2 p = float2((uv.x - 0.5) * aspect, uv.y - 0.47);
    const float glow = exp(-abs(p.y) * 5.5 - abs(p.x + 0.17) * 1.35);
    const float warm = exp(-abs(p.y + 0.025) * 8.0 - abs(p.x + 0.48) * 1.85);
    float3 color = float3(0.067, 0.079, 0.130)
                 + glow * float3(0.151, 0.108, 0.127) + warm * float3(0.13, 0.05, 0.035);

    // Fog keeps high-contrast edges and moving lights behind the test panel.
    const float cloud = sin(p.x * 9.0 + p.y * 41.0 + sin(p.x * 5.3) * 1.5) * 0.5 + 0.5;
    color += float3(0.034, 0.022, 0.039) * cloud * exp(-abs(p.y + 0.25) * 9.0);
    color = skyline(color, p, 1.0, aspect);
    color = skyline(color, p, 0.0, aspect);
    color = motorway(color, p);
    color = light_posts(color, p, -1.0);
    color = light_posts(color, p, 1.0);

    const float2 car_uv = float2((p.x - 0.15) / 0.030, (p.y - 0.19) / 0.004);
    const float streak = exp(-abs(car_uv.y) * 1.8 - abs(car_uv.x) * 1.7) * smoothstep(0.4, 1.0, abs(car_uv.x));
    color += float3(0.94, 0.24, 0.17) * streak * (0.8 + 0.2 * sin(params.y * 3.0));
    color *= 1.0 - 0.31 * saturate(dot(uv - 0.5, uv - 0.5) * 1.5);
    color += (hash(position.x + position.y * 323.0) - 0.5) * 0.009;
    return float4(srgb_decode(color), 1.0);
}
