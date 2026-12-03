// The mod's own depth of field: blurs the upscaled image the way a lens focused at the game's focus distance
// would. Run twice: wide, then with a fraction of the radius to fill the gaps between the first run's samples.

Texture2D<float4> g_color : register(t0); // display size, HDR
Texture2D<float> g_depth : register(t1);  // render size, in the top left of its texture
RWTexture2D<float4> g_output : register(u0);
SamplerState g_linear : register(s0);

cbuffer Constants : register(b0) {
    float2 g_depth_scale;      // display pixels -> depth pixels
    float2 g_inverse_distance; // 1 / distance in metres = |x * depth + y|
    float g_focus;             // metres
    float g_radius;            // blur radius in pixels of what is infinitely far away
    float g_max_radius;        // pixels
};

static const uint TAPS = 48;
static const float GOLDEN_ANGLE = 2.39996323;

// Blur radius in pixels: negative in front of the focus, positive behind it.
float radius_at(float2 position) {
    const float inverse_distance = abs(g_inverse_distance.x * g_depth[uint2(position * g_depth_scale)] + g_inverse_distance.y);
    return clamp(g_radius * (1.0 - g_focus * inverse_distance), -g_max_radius, g_max_radius);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint width, height;
    g_color.GetDimensions(width, height);

    const float2 last = float2(width, height) - 0.5;
    const float2 center = id.xy + 0.5;
    const float4 here = g_color[id.xy];
    const float own = radius_at(center);

    // How far to look: this pixel's own blur, or that of something in front of the focus around here, which
    // blurs over its surroundings however sharp they are.
    float reach = abs(own);

    for (uint probe = 0; probe < 16; ++probe) {
        float2 direction;
        sincos(probe * 0.785398, direction.y, direction.x);
        reach = max(reach, -radius_at(clamp(center + direction * g_max_radius * (probe < 8 ? 0.5 : 1.0), 0.5, last)));
    }

    if (reach < 0.5) {
        g_output[id.xy] = here;
        return;
    }

    // Every pixel spreads its light over a disc of its own radius: the wider, the thinner.
    float total = 1.0 / max(own * own, 1.0);
    float3 sum = here.rgb * total;

    for (uint tap = 0; tap < TAPS; ++tap) {
        float2 direction;
        sincos(tap * GOLDEN_ANGLE, direction.y, direction.x);

        const float distance = reach * sqrt((tap + 0.5) / TAPS);
        const float2 position = clamp(center + direction * distance, 0.5, last);
        float radius = radius_at(position);
        // What lies behind this pixel does not blur over it further than this pixel is blurred itself.
        radius = radius > own ? min(abs(radius), abs(own)) : abs(radius);

        const float weight = saturate(radius - distance) / max(radius * radius, 1.0);
        sum += g_color.SampleLevel(g_linear, position / float2(width, height), 0).rgb * weight;
        total += weight;
    }

    g_output[id.xy] = float4(sum / total, here.a);
}
