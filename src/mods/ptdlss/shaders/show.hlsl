// Dev tool: puts one of the Ray Reconstruction inputs on screen in place of the upscaled image.

Texture2D<float4> g_gbuffer1 : register(t0);
Texture2D<float4> g_gbuffer2 : register(t1);
Texture2D<float4> g_gbuffer3 : register(t2);
Texture2D<float4> g_diffuse_albedo : register(t3);
Texture2D<float4> g_specular_albedo : register(t4);
Texture2D<float4> g_normal_roughness : register(t5);
RWTexture2D<float4> g_output : register(u0);

cbuffer Constants : register(b0) {
    float g_view;
    float g_scale_x; // render size / output size
    float g_scale_y;
    float g_gain;
    float4 g_camera_forward;
    float4 g_camera_right;
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const uint2 p = uint2(float2(id.xy) * float2(g_scale_x, g_scale_y));
    const int view = (int)(g_view + 0.5);
    float3 c = 0.0;

    switch (view) {
    case 1: c = g_gbuffer1[p].rgb; break;
    case 2: c = g_gbuffer1[p].aaa; break;
    case 3: c = g_gbuffer2[p].rgb; break;
    case 4: c = g_gbuffer2[p].rrr; break;
    case 5: c = g_gbuffer2[p].ggg; break;
    case 6: c = g_gbuffer2[p].bbb; break;
    case 7: c = g_gbuffer2[p].aaa; break;
    case 8: c = g_gbuffer3[p].zzz * 0.5 + 0.5; break;
    case 9: c = g_gbuffer3[p].www * 0.5 + 0.5; break;
    case 10: c = g_diffuse_albedo[p].rgb; break;
    case 11: c = g_specular_albedo[p].rgb; break;
    case 12: c = g_normal_roughness[p].rgb * 0.5 + 0.5; break;
    case 13: c = g_normal_roughness[p].aaa; break;
    case 14: {
        // Visible surfaces face the camera: red means the normal decoding is wrong.
        const float facing = dot(g_normal_roughness[p].rgb, -g_camera_forward.xyz);
        c = facing < -0.2 ? float3(1.0, 0.0, 0.0) : saturate(facing).xxx;
        break;
    }
    case 16: {
        // On a round object the right half must come out red and the left half blue.
        const float side = dot(g_normal_roughness[p].rgb, g_camera_right.xyz);
        c = side > 0.0 ? float3(side, 0.0, 0.0) : float3(0.0, 0.0, -side);
        break;
    }
    case 15: {
        const float id = g_gbuffer2[p].a;
        c = id < 0.17 ? float3(1.0, 0.0, 0.0) : id < 0.5 ? float3(0.0, 1.0, 0.0) : id < 0.83 ? float3(0.0, 0.0, 1.0) : float3(1.0, 1.0, 1.0);
        break;
    }
    }

    g_output[id.xy] = float4(c * g_gain, 1.0);
}
