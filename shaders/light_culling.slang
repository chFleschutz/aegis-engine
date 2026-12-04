import modules.common;
import modules.lighting;

// Light culling (render_passes::LightCullingPass): assigns the frame's point and spot lights to a view's light
// clusters, one thread per cluster. Each light goes to the clusters its sphere (position, range) touches, in the light
// buffer's order, up to MAX_CLUSTER_LIGHTS per cluster; lighting::shade then loops over a pixel's cluster only.
// A cluster's indices sit in its own slot of the index buffer, so nothing needs clearing or counting across threads.

struct PushConstants
{
    float4x4 inverseProjection; // The camera's unjittered projection, inverted
    common::Camera* camera;     // For its view matrix
    lighting::Light* lights;
    lighting::LightCluster* clusters;
    uint* indices;
    uint lightCount;
    float near; // render_passes::detail::clusterDepthRange
    float far;
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

[shader("compute")]
[numthreads(64, 1, 1)]
func main(uint3 dispatchThreadID: SV_DispatchThreadID)
{
    let cluster = dispatchThreadID.x;
    if (cluster >= lighting::CLUSTER_COUNT)
        return;

    let bounds = lighting::clusterBounds(push.inverseProjection, cluster, push.near, push.far);
    let view = push.camera->view;
    let offset = cluster * lighting::MAX_CLUSTER_LIGHTS;
    uint count = 0;
    for (uint i = 0; i < push.lightCount && count < lighting::MAX_CLUSTER_LIGHTS; i++)
    {
        float3 center = mul(view, float4(push.lights[i].position, 1.0)).xyz;
        if (lighting::sphereTouchesBox(center, push.lights[i].range, bounds))
        {
            push.indices[offset + count] = i;
            count++;
        }
    }

    lighting::LightCluster entry;
    entry.offset = offset;
    entry.count = count;
    push.clusters[cluster] = entry;
}
