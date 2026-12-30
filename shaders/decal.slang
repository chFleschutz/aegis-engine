import modules.bindless;
import modules.common;
import modules.depth;
import modules.surface;
import SURFACE_MODULE;

// The decal technique (render_passes::DecalPass): one draw per decal, of the box it projects its material through. Each
// fragment finds the surface behind it from the view's "Depth" and, where that lies inside the box, evaluates the
// material at the box's uv and blends it over the G-buffer. Front faces are culled and nothing is depth tested, so a
// box draws with the camera inside it too. Built once per surface shader, which SURFACE_MODULE names (see
// modules/surface.slang); its masked build is the same and never drawn with. The push constants mirror
// render_passes::DecalConstants (aegis/render_passes/gpu_types.cppm).

struct PushConstants
{
    float3x4 model;        // Top three rows: the box, -0.5 to 0.5 on each axis, in the world
    float3x4 inverseModel; // Top three rows: the world in the box
    common::Camera* camera;
    MaterialAddress material;
    bindless::SampledImageDescriptor depth; // The view's "Depth"
    float opacity;                          // 0 to 1
    float fadeCosine;                       // Of the angle the decal has faded out at (detail::decalFadeCosine)
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

// The box's corners by index: bit 0 x, bit 1 y, bit 2 z. Two triangles per face, counter-clockwise from outside.
static const uint BOX_INDICES[36] = {
    1, 3, 7, 1, 7, 5, // +X
    0, 4, 6, 0, 6, 2, // -X
    2, 6, 7, 2, 7, 3, // +Y
    0, 1, 5, 0, 5, 4, // -Y
    4, 5, 7, 4, 7, 6, // +Z
    0, 2, 3, 0, 3, 1, // -Z
};

struct DecalOutput
{
    float4 normal : SV_Target0;
    float4 albedo : SV_Target1;
    float4 arm : SV_Target2;
}

// Where a point of the box's own space reads the material: u along its right axis (X), v down its up axis (Z), so an
// image stands upright in the box. The C++ twin is detail::decalUv.
func decalUv(float3 local) -> float2
{
    return float2(local.x + 0.5, 0.5 - local.z);
}

// Whether a point of the box's own space is in the box (detail::decalUv returns none outside it).
func isInsideBox(float3 local) -> bool
{
    return all(abs(local) <= 0.5);
}

// How much of the decal a surface shows whose normal is 'normal': 1 facing against 'projection', the direction the decal
// projects in, falling to 0 at the angle whose cosine is 'fadeCosine'. The C++ twin is detail::decalFadeWeight.
func fadeWeight(float3 normal, float3 projection, float fadeCosine) -> float
{
    return saturate((-dot(normal, projection) - fadeCosine) / (1.0 - fadeCosine));
}

[shader("vertex")]
func vertexMain(uint vertexID : SV_VertexID, out float4 position : SV_Position)
{
    let corner = BOX_INDICES[vertexID];
    let local = float3(corner & 1, (corner >> 1) & 1, corner >> 2) - 0.5;
    let world = mul(push.model, float4(local, 1.0));
    position = mul(push.camera->jitteredViewProjection, float4(world, 1.0));
    // Nothing tests the depth: on the far plane, neither plane clips a face of the box.
    position.z = depth::FAR * position.w;
}

[shader("fragment")]
func fragmentMain(float4 position : SV_Position, out DecalOutput output)
{
    let depthTexture = bindless::texture2D(push.depth);
    float2 viewSize;
    depthTexture.GetDimensions(viewSize.x, viewSize.y);
    let viewUv = position.xy / viewSize;
    let sceneDepth = depthTexture.Load(int3(int2(position.xy), 0)).r;
    let world = depth::worldPositionFromDepth(viewUv, sceneDepth, push.camera);
    let local = mul(push.inverseModel, float4(world, 1.0));

    // The surface's own normal, not the G-buffer's, which a normal map bends. In view space, where a position's
    // derivatives stay precise far from the world's origin. The camera sits at the origin there.
    let view = depth::viewPositionFromDepth(viewUv, sceneDepth, push.camera->inverseJitteredProjection);
    var facing = cross(ddx(view), ddy(view));
    facing /= max(length(facing), 1e-20);
    if (dot(facing, view) > 0.0)
        facing = -facing;

    // The box's frame: the tangent along its right axis, the bitangent along its up axis, the normal against the
    // projection. The sign keeps the bitangent up in a mirrored box (docs/adr/0006-preserve-mirrored-transforms.md).
    let axes = transpose(float3x3(push.model[0].xyz, push.model[1].xyz, push.model[2].xyz));
    let tangent = normalize(axes[0]);
    let projection = normalize(axes[1]);
    let bitangentSign = dot(cross(-projection, tangent), axes[2]) < 0.0 ? -1.0 : 1.0;

    // Evaluated before anything is discarded: the texture reads derive their mip from the neighboring fragments.
    let surfaceInput = toSurfaceInput(decalUv(local), world, -projection, float4(tangent, bitangentSign), true);
    let surface = evaluateSurface<Surface>(push.material, surfaceInput);

    let cameraRotation = float3x3(push.camera->view[0].xyz, push.camera->view[1].xyz, push.camera->view[2].xyz);
    let weight = saturate(surface.alpha) * push.opacity * fadeWeight(facing, mul(cameraRotation, projection), push.fadeCosine);
    if (depth::isCleared(sceneDepth) || !isInsideBox(local) || weight <= 0.0)
        discard;

    // The pipeline writes no alpha: it only weighs the blend, and "ARM" keeps the surface's shading model in its own.
    output.normal = float4(worldNormal(surfaceInput, surface), weight);
    output.albedo = float4(surface.albedo, weight);
    output.arm = float4(surface.ambientOcclusion, surface.roughness, surface.metallic, weight);
}
