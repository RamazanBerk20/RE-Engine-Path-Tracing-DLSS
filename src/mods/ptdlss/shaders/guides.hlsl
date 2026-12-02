// The material guides DLSS Ray Reconstruction asks for, decoded from the engine's G-buffer.

Texture2D<float4> g_base_color_metallic : register(t0); // an sRGB texture: the view hands out linear colour
Texture2D<float4> g_normal_roughness_in : register(t1); // rg normal, b roughness, a material kind
RWTexture2D<float4> g_diffuse_albedo : register(u0);
RWTexture2D<float4> g_specular_albedo : register(u1);
RWTexture2D<float4> g_normal_roughness : register(u2);   // world space normal, roughness in alpha

cbuffer Constants : register(b0) {
    float4 g_camera_right;   // world space
    float4 g_camera_up;
    float4 g_camera_forward; // into the scene
};

// Preintegrated specular reflectance (Ray Tracing Gems, chapter 32), the generator NVIDIA's guide names.
float3 env_brdf_approx(float3 specular_color, float alpha, float n_dot_v) {
    n_dot_v = abs(n_dot_v);
    const float4 x = float4(1.0, n_dot_v, n_dot_v * n_dot_v, n_dot_v * n_dot_v * n_dot_v);
    const float4 y = float4(1.0, alpha, alpha * alpha, alpha * alpha * alpha);
    const float2x2 m1 = float2x2(0.99044, -1.28514, 1.29678, -0.755907);
    const float3x3 m2 = float3x3(1.0, 2.92338, 59.4188, 20.3225, -27.0302, 222.592, 121.563, 626.13, 316.627);
    const float2x2 m3 = float2x2(0.0365463, 3.32707, 9.0632, -9.04756);
    const float3x3 m4 = float3x3(1.0, 3.59685, -1.36772, 9.04401, -16.3174, 9.22949, 5.56589, 19.7886, -20.2123);

    float bias = dot(mul(m1, x.xy), y.xy) / dot(mul(m2, x.xyw), y.xyw);
    const float scale = dot(mul(m3, x.xy), y.xy) / dot(mul(m4, x.xzw), y.xyw);
    bias *= saturate(specular_color.g * 50.0);
    return specular_color * max(0.0, scale) + max(0.0, bias);
}

float3 octahedral_decode(float2 e) {
    float3 n = float3(e, 1.0 - abs(e.x) - abs(e.y));
    const float t = saturate(-n.z);
    n.xy += float2(n.x >= 0.0 ? -t : t, n.y >= 0.0 ? -t : t);
    return normalize(n);
}

// The engine stores world space normals octahedrally around the up axis.
float3 decode_normal(float4 packed) {
    const float3 o = octahedral_decode(packed.xy * 2.0 - 1.0);
    return float3(o.x, o.z, o.y);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const float4 base_color_metallic = g_base_color_metallic[id.xy];
    const float4 packed = g_normal_roughness_in[id.xy];

    const float3 base_color = base_color_metallic.rgb;
    // The two lower material kinds are cloth and foliage, where this channel is how much light shines through.
    const float metallic = packed.a > 0.5 ? base_color_metallic.a : 0.0;
    const float roughness = packed.z;
    const float3 normal = decode_normal(packed);

    const float3 specular_color = lerp(0.04, base_color, metallic);
    const float n_dot_v = dot(normal, -g_camera_forward.xyz);

    g_diffuse_albedo[id.xy] = float4(base_color * (1.0 - metallic), 1.0);
    g_specular_albedo[id.xy] = float4(env_brdf_approx(specular_color, roughness * roughness, n_dot_v), 1.0);
    g_normal_roughness[id.xy] = float4(normal, roughness);
}
