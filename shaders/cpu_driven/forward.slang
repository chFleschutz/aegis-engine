import modules.common;
import modules.fog;
import modules.lighting;
import modules.surface;
import SURFACE_MODULE;

// CPU-driven forward technique (render_passes::Technique::Forward): draws a blended material lit by the view's lights,
// as the lighting pass lights the G-buffer (lighting::shade), seen through the view's fog at its own depth, over the
// scene color as its alpha mode blends (render_passes::pipelineState). One draw per entity,
// vertices pulled as in geometry.slang. Built once per surface shader, which SURFACE_MODULE names (see
// modules/surface.slang); its masked build (ALPHA_MASK) is never drawn, since a blended material is not masked.

// assets::AlphaMode
static const uint ALPHA_MODE_ADDITIVE = 3;
static const uint ALPHA_MODE_PREMULTIPLIED = 4;
// Where it starts in PushConstants::flags (render_passes::alphaModeShift)
static const uint ALPHA_MODE_SHIFT = 8;

struct PushConstants
{
    float3x4 model; // Top three rows of the model matrix
    float3 normalRow0;
    float3 normalRow1;
    float3 normalRow2;
    uint flags; // common::INSTANCE_* bits, and the alpha mode from ALPHA_MODE_SHIFT on (render_passes::forwardFlags)
    common::Camera* camera;
    common::Mesh* mesh;
    MaterialAddress material;
    lighting::Lighting* lighting; // The view's, which its lighting pass wrote this frame
    InstanceTint tint;

    property float4x4 modelMatrix
    {
        get { return float4x4(model, float4(0.0, 0.0, 0.0, 1.0)); }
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

    property uint alphaMode // ALPHA_MODE_*; any other blends with straight alpha
    {
        get { return flags >> ALPHA_MODE_SHIFT; }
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
}

[shader("vertex")]
func vertexMain(uint vertexID : SV_VertexID, out VSOut output)
{
    let vertex = push.mesh->vertices[vertexID];
    let camera = push.camera;

    float4 worldPosition = mul(push.modelMatrix, float4(vertex.position, 1.0));
    output.position = mul(camera->jitteredViewProjection, worldPosition);
    output.worldPosition = worldPosition.xyz;
    output.worldNormal = normalize(mul(push.normalMatrix, vertex.normal));
    output.worldTangent = toWorldTangent(push.linearMatrix, vertex.tangent, push.mirrored);
    output.uv = vertex.uv;
}

[shader("fragment")]
func fragmentMain(in VSOut input, bool isFrontFace : SV_IsFrontFace, out float4 color : SV_Target)
{
    let surfaceInput = toSurfaceInput(input.uv, input.worldPosition, input.worldNormal, input.worldTangent, isFrontFace);
    let surface = applyTint<Surface>(evaluateSurface<Surface>(push.material, surfaceInput), push.tint, push.alphaMode == ALPHA_MODE_PREMULTIPLIED);

    lighting::SurfacePoint point;
    point.position = input.worldPosition;
    point.normal = worldNormal(surfaceInput, surface);
    point.albedo = surface.albedo;
    point.ambientOcclusion = surface.ambientOcclusion;
    point.roughness = surface.roughness;
    point.metallic = surface.metallic;
    point.emissive = surface.emissive;
    point.shadingModel = Surface.shadingModel();
    let cluster = lighting::clusterIndex(push.lighting, input.position.xy, lighting::viewDepth(push.lighting, input.worldPosition));
    let lit = lighting::shade(push.lighting, point, cluster);
    let alpha = saturate(surface.alpha);
    // The fog's color is added only by what the surface covers: what shows through already has it.
    if (push.alphaMode == ALPHA_MODE_ADDITIVE)
        color = float4(fog::applyPremultiplied(float4(lit, 0.0), input.worldPosition, push.lighting).rgb, alpha);
    else if (push.alphaMode == ALPHA_MODE_PREMULTIPLIED)
        color = fog::applyPremultiplied(float4(lit, alpha), input.worldPosition, push.lighting);
    else
        color = float4(fog::apply(lit, input.worldPosition, push.lighting), alpha);
}
