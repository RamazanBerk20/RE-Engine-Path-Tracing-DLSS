// Path tracing fireflies: now and then one sample finds a rare, very bright light path (a lamp seen in the neck of
// a bottle) and that pixel comes out far too bright for one frame. Ray Reconstruction averages such a pixel away,
// but where the engine's bloom runs before it (RE Village) the bloom first spreads it into a glowing square.
// A pixel far brighter than everything around it is brought down for the post effects, unless last frame's
// denoised picture had it that bright there too: lights and their highlights stay. What is taken out is kept,
// and restore.hlsl puts it back before Ray Reconstruction: rare bright samples are also how the tracer lights a
// room by its lamps.

Texture2D<float4> g_image : register(t0);   // render size, before the post effects
Texture2D<float2> g_motion : register(t1);  // clip space units (2 = the whole image, y up), previous minus current
Texture2D<float4> g_history : register(t2); // last frame after Ray Reconstruction, any size
RWTexture2D<float4> g_output : register(u0);
RWTexture2D<float4> g_light : register(u1); // what was taken out
SamplerState g_linear : register(s0);

float luminance(float3 color) { return dot(max(color, 0.0), float3(0.2126, 0.7152, 0.0722)); }

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint width, height;
    g_image.GetDimensions(width, height);

    if (id.x >= width || id.y >= height) {
        return;
    }

    const int2 position = int2(id.xy);
    const int2 last = int2(width, height) - 1;
    const float4 color = g_image[position];
    const float brightness = luminance(color.rgb);

    // The brightest pixel two away: a firefly can cover 2x2 pixels (the tracer may run at half resolution),
    // a light or a lit edge reaches further.
    float around = 0.0;

    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; x += abs(y) == 2 ? 1 : 4) {
            around = max(around, luminance(g_image[clamp(position + int2(x, y), 0, last)].rgb));
        }
    }

    float limit = 4.0 * around;

    if (brightness > limit) {
        // Where this point was last frame.
        const float2 uv = (float2(position) + 0.5) / float2(width, height) + g_motion[position] * float2(0.5, -0.5);
        uint history_width, history_height;
        g_history.GetDimensions(history_width, history_height);
        const float2 texel = 1.0 / float2(history_width, history_height);
        float before = 0.0;

        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                before = max(before, luminance(g_history.SampleLevel(g_linear, uv + float2(x, y) * texel, 0).rgb));
            }
        }

        limit = max(limit, 2.0 * before);
    }

    const float3 kept = brightness > limit ? color.rgb * (limit / brightness) : color.rgb;
    g_output[position] = float4(kept, color.a);
    g_light[position] = float4(color.rgb - kept, 0.0);
}
