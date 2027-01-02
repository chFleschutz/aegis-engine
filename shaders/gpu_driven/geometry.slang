import modules.common;
import modules.indirect_draw;
import modules.meshlet_cull;
import modules.surface;
import SURFACE_MODULE;

// GPU-driven G-buffer and depth techniques, mesh and fragment stages: the mesh shader emits the meshlets task.slang
// kept (one task group per 32 meshlets of a visible instance). Built once per surface shader, which
// SURFACE_MODULE names (see modules/surface.slang), and again with ALPHA_MASK for masked materials.

static const uint MESH_GROUP_SIZE = 32;

[[vk::push_constant]] ConstantBuffer<indirectDraw::GeometryConstants> push;

struct MSOut
{
    float4 position : SV_Position;
    [vk::location(0)] float3 worldPosition;
    [vk::location(1)] float3 worldNormal;
    [vk::location(2)] float2 uv;
    [vk::location(3)] float4 worldTangent;             // toWorldTangent
    [vk::location(4)] nointerpolation uint instanceID; // The fragment shader finds the material through it
    [vk::location(5)] float4 currentClip;              // Unjittered, for the motion vector
    [vk::location(6)] float4 previousClip;             // Last frame's, unjittered
}

[shader("mesh")]
[numthreads(MESH_GROUP_SIZE, 1, 1)]
[outputtopology("triangle")]
func meshMain(
    uint3 groupID : SV_GroupID,
    uint3 threadID : SV_GroupThreadID,
    in payload TaskPayload inPayload,
    out vertices MSOut meshVertices[MESHLET_MAX_VERTICES],
    out indices uint3 meshPrimitives[MESHLET_MAX_PRIMITIVES])
{
    let instance = push.getInstance(inPayload.instanceID);
    let mesh = instance.mesh;
    let meshlet = mesh->meshlets[inPayload.groupMeshletOffset + inPayload.meshletIDs[groupID.x]];

    SetMeshOutputCounts(meshlet.vertexCount, meshlet.primitiveCount);

    let mirrored = instance.mirrored;
    let linearModel = float3x3(instance.model[0].xyz, instance.model[1].xyz, instance.model[2].xyz);

    for (uint i = threadID.x; i < uint(meshlet.vertexCount); i += MESH_GROUP_SIZE)
    {
        let vertexIndex = mesh->meshletVertices[meshlet.vertexOffset + i];
        let vertex = mesh->vertices[vertexIndex];
        float4 worldPos = mul(instance.modelMatrix, float4(vertex.position, 1.0));
        meshVertices[i].position = mul(push.camera->jitteredViewProjection, worldPos);
        meshVertices[i].currentClip = mul(push.camera->viewProjection, worldPos);
        float4 previousWorldPos = mul(instance.previousModelMatrix, float4(common::previousPosition(mesh, instance.flags, vertexIndex), 1.0));
        meshVertices[i].previousClip = mul(push.camera->previousViewProjection, previousWorldPos);
        meshVertices[i].worldPosition = worldPos.xyz;
        meshVertices[i].worldNormal = normalize(mul(instance.normalMatrix, vertex.normal));
        meshVertices[i].worldTangent = toWorldTangent(linearModel, vertex.tangent, mirrored);
        meshVertices[i].uv = vertex.uv;
        meshVertices[i].instanceID = inPayload.instanceID;
    }

    // A mirrored transform reverses the winding of every triangle; swapping two indices restores it, so
    // the pipeline's back-face culling keeps the outside.
    for (uint i = threadID.x; i < uint(meshlet.primitiveCount); i += MESH_GROUP_SIZE)
    {
        let offset = meshlet.primitiveOffset + i * 3;
        let first = mesh->meshletPrimitives[offset + 0];
        let second = mesh->meshletPrimitives[offset + 1];
        let third = mesh->meshletPrimitives[offset + 2];
        meshPrimitives[i] = mirrored ? uint3(first, third, second) : uint3(first, second, third);
    }
}

[shader("fragment")]
func fragmentMain(MSOut input, bool isFrontFace : SV_IsFrontFace, out common::GBuffer output)
{
    let surfaceInput = toSurfaceInput(input.uv, input.worldPosition, input.worldNormal, input.worldTangent, isFrontFace);
    let instance = push.getInstance(input.instanceID);
    let surface = evaluateSurface<Surface>(instance.material, surfaceInput);
#if defined(ALPHA_MASK)
    alphaTest(surface);
#endif
    output = toGBuffer<Surface>(surfaceInput, applyTint<Surface>(surface, instance.tint), common::motionVector(input.currentClip, input.previousClip));
}

#if defined(ALPHA_MASK)
// The depth technique's fragment stage (render_passes::Technique::Depth), as a shadow view draws: only the masked build
// has one, which evaluates the surface for its alpha test. Unmasked depth pipelines have no fragment stage.
[shader("fragment")]
func depthFragmentMain(MSOut input, bool isFrontFace : SV_IsFrontFace)
{
    let surfaceInput = toSurfaceInput(input.uv, input.worldPosition, input.worldNormal, input.worldTangent, isFrontFace);
    alphaTest(evaluateSurface<Surface>(push.getInstance(input.instanceID).material, surfaceInput));
}
#endif
