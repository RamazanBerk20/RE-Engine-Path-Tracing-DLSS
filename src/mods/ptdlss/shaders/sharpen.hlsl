// Sharpening for the upscaled image, which is still HDR at this point.
// The filter is RCAS from AMD FidelityFX FSR 1 (MIT license, (c) 2021 Advanced Micro Devices, Inc.).

Texture2D<float4> g_input : register(t0);
Texture2D<float4> g_exposure : register(t1); // one texel
RWTexture2D<float4> g_output : register(u0);

cbuffer Constants : register(b0) {
    float g_sharpness;     // 0 = off, 1 = as sharp as RCAS goes
    float g_exposure_mode; // 0 = leave brightness alone, 1 = multiply by the exposure, 2 = divide by it
};

// RCAS wants values between 0 and 1: a tone curve that can be undone exactly.
float3 to_display(float3 color) { return color / (1.0 + max(color.r, max(color.g, color.b))); }
float3 to_scene(float3 color) { return color / max(1.0 - max(color.r, max(color.g, color.b)), 1.0 / 4096.0); }

float3 load(int2 position) {
    return to_display(max(g_input[position].rgb, 0.0));
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint width, height;
    g_input.GetDimensions(width, height);

    const int2 position = int2(id.xy);
    const int2 last = int2(width, height) - 1;

    const float3 b = load(clamp(position + int2(0, -1), 0, last));
    const float3 d = load(clamp(position + int2(-1, 0), 0, last));
    const float3 e = load(position);
    const float3 f = load(clamp(position + int2(1, 0), 0, last));
    const float3 h = load(clamp(position + int2(0, 1), 0, last));

    const float3 lowest = min(min(b, d), min(f, h));
    const float3 highest = max(max(b, d), max(f, h));

    // How much of the neighbours can be subtracted before the result leaves the range they span.
    const float3 hit_min = min(lowest, e) / (4.0 * highest + 1e-5);
    const float3 hit_max = (1.0 - max(highest, e)) / (4.0 * lowest - 4.0);
    const float3 lobe_rgb = max(-hit_min, hit_max);
    const float limit = 0.25 - 1.0 / 16.0;
    const float lobe = max(-limit, min(max(lobe_rgb.r, max(lobe_rgb.g, lobe_rgb.b)), 0.0)) * g_sharpness;

    const float3 sharpened = (lobe * (b + d + f + h) + e) / (4.0 * lobe + 1.0);
    const float exposure = g_exposure[int2(0, 0)].r;
    const float gain = g_exposure_mode < 0.5 ? 1.0 : g_exposure_mode < 1.5 ? exposure : 1.0 / max(exposure, 1e-6);
    g_output[position] = float4(to_scene(saturate(sharpened)) * gain, g_input[position].a);
}
