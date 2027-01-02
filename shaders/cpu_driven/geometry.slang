import modules.common;
import modules.surface;
import SURFACE_MODULE;

// CPU-driven G-buffer and depth techniques: one draw per entity, vertices pulled through the mesh's device address
// (the index buffer is bound, so SV_VertexID is the vertex index). Built once per surface shader, which
// SURFACE_MODULE names (see modules/surface.slang), and again with ALPHA_MASK for masked materials.

struct PushConstants
{
    float3x4 model; // Top three rows of the model matrix
    float3 normalRow0;
    float3 normalRow1;
    float3 normalRow2;
    uint flags; // common::INSTANCE_* bits
    common::Camera* camera;
    common::Mesh* mesh;
    MaterialAddress material;
    uint64_t previousModelAddress; // float3x4*: the instance's entry of "PreviousModels"; 0 (a shadow view): no motion
    InstanceTint tint;

    property float4x4 modelMatrix
    {
        get { return float4x4(model, float4(0.0, 0.0, 0.0, 1.0)); }
    }

    property float4x4 previousModelMatrix
    {
        get
        {
            if (previousModelAddress == 0)
                return modelMatrix;
            return float4x4(*(float3x4*)previousModelAddress, float4(0.0, 0.0, 0.0, 1.0));
        }
    }

    property float3x3 normalMatrix
    {
        get { return float3x3(normalRow0, normalRow1, normalRow2); }
    }

    property float3x3 linearMatrix // The upper 3x3 of the model matrix
    {
        get { return float3x3(model[0].xyz, model[1].xyz, model[2].xyz); }
    }

    property bool mirrored
    {
        get { return (flags & common::INSTANCE_MIRRORED) != 0; }
    }
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

struct VSOut
{
    float4 position : SV_Position;
    [vk::location(0)] float3 worldPosition;
    [vk::location(1)] float3 worldNormal;
    [vk::location(2)] float2 uv;
    [vk::location(3)] float4 worldTangent; // toWorldTangent
    [vk::location(4)] float4 currentClip;  // Unjittered, for the motion vector
    [vk::location(5)] float4 previousClip; // Last frame's, unjittered
}

[shader("vertex")]
func vertexMain(uint vertexID : SV_VertexID, out VSOut output)
{
    let vertex = push.mesh->vertices[vertexID];
    let camera = push.camera;

    float4 worldPosition = mul(push.modelMatrix, float4(vertex.position, 1.0));
    output.position = mul(camera->jitteredViewProjection, worldPosition);
    output.currentClip = mul(camera->viewProjection, worldPosition);
    // A shadow view has no motion: it reads no previous position.
    var previousPosition = vertex.position;
    if (push.previousModelAddress != 0)
        previousPosition = common::previousPosition(push.mesh, push.flags, vertexID);
    output.previousClip = mul(camera->previousViewProjection, mul(push.previousModelMatrix, float4(previousPosition, 1.0)));
    output.worldPosition = worldPosition.xyz;
    output.worldNormal = normalize(mul(push.normalMatrix, vertex.normal));
    output.worldTangent = toWorldTangent(push.linearMatrix, vertex.tangent, push.mirrored);
    output.uv = vertex.uv;
}

[shader("fragment")]
func fragmentMain(in VSOut input, bool isFrontFace : SV_IsFrontFace, out common::GBuffer output)
{
    let surfaceInput = toSurfaceInput(input.uv, input.worldPosition, input.worldNormal, input.worldTangent, isFrontFace);
    let surface = evaluateSurface<Surface>(push.material, surfaceInput);
#if defined(ALPHA_MASK)
    alphaTest(surface);
#endif
    output = toGBuffer<Surface>(surfaceInput, applyTint<Surface>(surface, push.tint), common::motionVector(input.currentClip, input.previousClip));
}

#if defined(ALPHA_MASK)
// The depth technique's fragment stage (render_passes::Technique::Depth), as a shadow view draws: only the masked build
// has one, which evaluates the surface for its alpha test. Unmasked depth pipelines have no fragment stage.
[shader("fragment")]
func depthFragmentMain(in VSOut input, bool isFrontFace : SV_IsFrontFace)
{
    let surfaceInput = toSurfaceInput(input.uv, input.worldPosition, input.worldNormal, input.worldTangent, isFrontFace);
    alphaTest(evaluateSurface<Surface>(push.material, surfaceInput));
}
#endif
