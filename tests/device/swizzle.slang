import modules.bindless;

// checks/rhi.cpp, verifySwizzledViews: writes the texels of a 2x2 image as three views of it read them, one view after
// the other.

struct SwizzleConstants
{
    float4* output; // 4 texels per view
    bindless::SampledImageDescriptor views[3];
}

[[vk::push_constant]] ConstantBuffer<SwizzleConstants> push;

[shader("compute")]
[numthreads(2, 2, 3)]
func swizzleMain(uint3 id : SV_DispatchThreadID)
{
    push.output[id.z * 4 + id.y * 2 + id.x] = bindless::texture2D(push.views[id.z]).Load(int3(id.xy, 0));
}
