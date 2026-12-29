// SDF rim and moving caustic on the Dock surface. No screen sampling.
cbuffer Glass : register(b0)
{
    float4 bounds;
    float4 optics; // inverse DPI, pointer x, light theme, tint opacity
};

float4 vs(uint id : SV_VertexID) : SV_POSITION
{
    // Clockwise in screen space, matching the D3D11 default front face.
    return float4(id == 1 ? 3 : -1, id == 2 ? -3 : 1, 0, 1);
}

float4 ps(float4 position : SV_POSITION) : SV_TARGET
{
    float2 p = position.xy * optics.x;
    float2 halfSize = (bounds.zw - bounds.xy) * 0.5;
    float2 local = p - bounds.xy - halfSize;
    float2 q = abs(local) - halfSize + 21;
    float d = length(max(q, 0)) + min(max(q.x, q.y), 0) - 21;
    float coverage = saturate(0.5 - d / optics.x);
    float v = saturate(0.5 - 0.5 * local.y / halfSize.y);
    float glow = optics.y < 0 ? 0 : exp2(-pow(abs(p.x - optics.y) / 81, 2));
    float border = 1 - smoothstep(0.45, 1.3, abs(d + 0.85));
    float inner = exp2(-abs(d + 3) * 0.42);
    float spec = (0.12 + v * v * 0.55 + glow * 0.32) * border;
    float3 tint = lerp(float3(.098, .114, .16), float3(.835, .87, .92), optics.z);
    tint += v * float3(.085, .085, .10) + glow * v * float3(.075, .14, .21);
    float3 rgb = lerp(tint, 1.0, saturate(spec + inner * (0.055 + glow * 0.16)));
    float alpha = coverage * saturate(optics.w + spec * .62 + inner * .12);
    float shadow = (1 - coverage) * .24 * exp2(-max(0, d) * .56) * (1 - .5 * v);
    return float4(saturate(rgb) * alpha, alpha + shadow);
}
