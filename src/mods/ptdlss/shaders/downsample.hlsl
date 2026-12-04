// Dev tool: a small copy of the frame for the frame recorder, or a window of it at full size.

Texture2D<float4> g_input : register(t0);
RWTexture2D<float4> g_output : register(u0);
SamplerState g_linear : register(s0);

cbuffer Constants : register(b0) {
    float2 g_crop; // top left corner of the window; negative = the whole frame made small
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint width, height;
    g_output.GetDimensions(width, height);

    if (g_crop.x >= 0.0) {
        uint input_width, input_height;
        g_input.GetDimensions(input_width, input_height);
        g_output[id.xy] = float4(g_input[min(uint2(g_crop) + id.xy, uint2(input_width, input_height) - 1)].rgb, 1.0);
        return;
    }

    // 4x4 bilinear taps spread over the area one output pixel stands for.
    float3 sum = 0.0;

    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            const float2 uv = (float2(id.xy) + (float2(x, y) + 0.5) / 4.0) / float2(width, height);
            sum += g_input.SampleLevel(g_linear, uv, 0).rgb;
        }
    }

    g_output[id.xy] = float4(sum / 16.0, 1.0);
}
