import modules.indirect_draw;

// Zeroes a view's "CullCounts" before culling.slang adds this frame's instances to it (render_passes::CullingPass).

struct PushConstants
{
    indirectDraw::CullCounts* counts;
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

[shader("compute")]
[numthreads(1, 1, 1)]
func main()
{
    push.counts->drawn = 0;
    push.counts->culled = 0;
    push.counts->occluded = 0;
}
