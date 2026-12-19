import modules.common;

// Skins one instance's mesh (render_passes::SkinningPass), a vertex per invocation: each vertex of the bind pose moved
// by the weighted sum of its joints' palette matrices, its normal and tangent by that sum's upper 3x3 and normalized
// (exact for rotation and uniform scale), the tangent's bitangent sign negated where that 3x3 mirrors (a negative
// determinant, docs/adr/0006-preserve-mirrored-transforms.md), into this frame's output vertex buffer, which the geometry passes draw;
// also into last frame's when that holds no previous pose (render_passes::SkinningPass), so the instance's motion
// vectors start from this frame's. render_passes::detail::skinVertex is its C++ twin.

struct PushConstants
{
    common::Vertex* sourceVertices;
    common::SkinWeights* skinWeights;
    float4* palette; // Three rows per joint: the top three rows of its matrix (render_passes::Instance::palette)
    common::Vertex* vertices;
    common::Vertex* previousVertices; // Written the same as 'vertices' when the instance has no previous pose; null: not written
    uint vertexCount;
    uint jointCount; // The palette's joints; a weight naming a joint past them is left out
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

// 'direction' moved by the upper 3x3 of 'skin' and normalized; a zero direction stays zero.
func transformDirection(float3x4 skin, float3 direction) -> float3
{
    let moved = mul((float3x3)skin, direction);
    let len = length(moved);
    return len > 0.0 ? moved / len : moved;
}

func skinVertex(common::Vertex vertex, common::SkinWeights weights) -> common::Vertex
{
    var skin = float3x4(0.0);
    for (uint slot = 0; slot < 4; ++slot)
    {
        let joint = weights.joint(slot);
        if (joint >= push.jointCount)
            continue;
        let weight = weights.weight(slot);
        let first = joint * 3;
        skin += weight * float3x4(push.palette[first], push.palette[first + 1], push.palette[first + 2]);
    }

    var skinned = vertex;
    skinned.position = mul(skin, float4(vertex.position, 1.0));
    skinned.normal = transformDirection(skin, vertex.normal);
    // A mirroring skin flips the cross product the bitangent is built with, as a mirrored model matrix does
    // (surface::toWorldTangent): negating the sign keeps the bitangent where the vertex's own frame had it.
    let mirrors = determinant((float3x3)skin) < 0.0;
    skinned.tangent = float4(transformDirection(skin, vertex.tangent.xyz), mirrors ? -vertex.tangent.w : vertex.tangent.w);
    return skinned;
}

[shader("compute")]
[numthreads(64, 1, 1)]
func main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    let index = dispatchThreadID.x;
    if (index >= push.vertexCount)
        return;
    let skinned = skinVertex(push.sourceVertices[index], push.skinWeights[index]);
    push.vertices[index] = skinned;
    if (push.previousVertices != nullptr)
        push.previousVertices[index] = skinned;
}
