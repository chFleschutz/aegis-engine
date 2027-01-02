module indirect_draw;

import modules.bindless;
import modules.common;
import modules.surface;

// The GPU-driven path's instance data (render_passes::InstanceData) and the push constants its
// geometry stages share (render_passes::GpuDrivenGeometryConstants). This module declares no push
// constant variable: each entry-point file declares its own, and a module's variable would make every
// importer's entry point use two (see shaders/modules/README.md).

namespace indirectDraw
{
    /// GeometryConstants::flags bits (render_passes::GeometryFlags).
    public static const uint GEOMETRY_CULL_BACK_FACING = 1 << 0; // The batch culls back faces, so its meshlets facing away go too
    public static const uint GEOMETRY_OCCLUSION = 1 << 1;        // Phase 2 with occlusion on: meshlets the depth pyramid hides go too

    /// Which step of a view's culling a pass is (render_passes::OcclusionPhase).
    public static const uint CULL_PHASE_NONE = 0;   // Frustum culling only, in one step (a shadow view's)
    public static const uint CULL_PHASE_FIRST = 1;  // Draws what was visible last frame and is inside the frustum now
    public static const uint CULL_PHASE_SECOND = 2; // Tests the rest against the depth pyramid and records the visibility

    public struct Instance
    {
        public float3x4 model; // Top three rows of the model matrix
        public float3 normalRow0;
        public float3 normalRow1;
        public float3 normalRow2;
        public uint batchSlot; // Its slot in its draw batch (render_passes::Instance::batchSlot)
        public common::Mesh* mesh;
        public MaterialAddress material;
        public uint drawBatch;
        public uint flags; // common::INSTANCE_* bits
        public float3x4 previousModel; // Top three rows of last frame's model matrix (render_passes::Instance::previousModel)
        public InstanceTint tint;

        public property bool mirrored
        {
            get { return (flags & common::INSTANCE_MIRRORED) != 0; }
        }

        public property bool skinned
        {
            get { return (flags & common::INSTANCE_SKINNED) != 0; }
        }

        public property float4x4 modelMatrix
        {
            get { return float4x4(model, float4(0.0, 0.0, 0.0, 1.0)); }
        }

        public property float3x3 normalMatrix
        {
            get { return float3x3(normalRow0, normalRow1, normalRow2); }
        }

        public property float4x4 previousModelMatrix
        {
            get { return float4x4(previousModel, float4(0.0, 0.0, 0.0, 1.0)); }
        }
    }

    /// Where a draw batch's instances live in the visibility and indirect command buffers
    /// (render_passes::DrawBatchData): from 'offset' on, one entry per instance of the batch.
    public struct DrawBatch
    {
        public uint offset;
        public uint count;
        public uint drawsGeometry; // 1 when the views' G-buffer and depth passes draw the batch, 0 for a blended one
    }

    /// A view's "CullCounts" (render_passes::CullCountsData): the instances of the batches its geometry passes draw
    /// that they drew, that culling found outside its frustum, and that phase 2 found hidden (and phase 1 didn't draw).
    public struct CullCounts
    {
        public uint drawn;
        public uint culled;
        public uint occluded;
    }

    /// VkDrawMeshTasksIndirectCommandEXT. Culling writes one per instance; it launches no task group for a culled one.
    public struct DrawMeshTasksIndirectCommand
    {
        public uint groupCountX;
        public uint groupCountY;
        public uint groupCountZ;
    }

    /// The push constants of the task, mesh and fragment stages; their files declare
    /// [[vk::push_constant]] ConstantBuffer<indirectDraw::GeometryConstants> push.
    public struct GeometryConstants
    {
        public common::Camera* camera;
        public Instance* staticInstances;
        public Instance* dynamicInstances;
        public uint* visibility; // Visible instance IDs, grouped by draw batch
        public uint batchFirst;  // Where this batch's IDs start in 'visibility'
        public uint batchSize;
        public uint staticCount;
        public uint dynamicCount;
        public uint flags; // GEOMETRY_* bits
        public bindless::SampledImageDescriptor pyramid; // With GEOMETRY_OCCLUSION: the view's "DepthPyramid"
        public uint2 depthSize;                          // With GEOMETRY_OCCLUSION: the extent of the view's "Depth"

        /// Whether the task stage culls the meshlets whose normal cone faces away from the camera. A batch that
        /// culls nothing (a double-sided material) draws their back faces.
        public property bool cullsBackFacing
        {
            get { return (flags & GEOMETRY_CULL_BACK_FACING) != 0; }
        }

        /// Whether the task stage culls the meshlets the depth pyramid hides (occlusion::occluded).
        public property bool testsOcclusion
        {
            get { return (flags & GEOMETRY_OCCLUSION) != 0; }
        }

        public func getInstance(uint id) -> Instance
        {
            return indirectDraw::getInstance(staticInstances, dynamicInstances, staticCount, id);
        }
    }

    /// Instance IDs count the static instances first, then the dynamic ones.
    public func getInstance(Instance* staticInstances, Instance* dynamicInstances, uint staticCount, uint id) -> Instance
    {
        if (id < staticCount)
            return staticInstances[id];
        return dynamicInstances[id - staticCount];
    }
}
