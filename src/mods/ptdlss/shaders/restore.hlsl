// Puts the light firefly.hlsl took out of the scene for the engine's bloom back in, right before Ray
// Reconstruction: it averages fireflies away itself, and a room lit by its lamps needs their light.

Texture2D<float4> g_image : register(t0);
Texture2D<float4> g_light : register(t1);
RWTexture2D<float4> g_output : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    g_output[id.xy] = g_image[id.xy] + float4(g_light[id.xy].rgb, 0.0);
}
