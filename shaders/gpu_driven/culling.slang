import modules.bindless;
import modules.common;
import modules.indirect_draw;
import modules.meshlet_cull;
import modules.occlusion;
import modules.visibility;

// Culls every instance for one step of a view's culling (render_passes::OcclusionPhase) and writes its ID and its
// indirect mesh-task command at its slot in its draw batch (Instance::batchSlot); a culled instance's command launches
// no task group. The draw compaction pass (compaction.slang) then packs each batch's visible instances in slot order,
// so the draws, and which of two surfaces at the same depth ends up in the frame, do not depend on the order the
// invocations run in.
//
// - CULL_PHASE_NONE (a shadow view's): draws the instances inside the frustum.
// - CULL_PHASE_FIRST: draws the instances inside the frustum that were visible last frame ("VisibleLastFrame").
// - CULL_PHASE_SECOND: tests the instances inside the frustum against the depth pyramid built from phase 1's depth,
//   draws those that pass and phase 1 didn't draw, and records each instance's result in "VisibleLastFrame" for the
//   next frame. With 'occlusion' 0 every instance inside the frustum passes.
//
// Each instance of a batch the view's geometry passes draw (DrawBatch::drawsGeometry) also adds to the view's counts,
// which cull_counts_clear.slang zeroed: in CULL_PHASE_NONE drawn or culled, in CULL_PHASE_SECOND drawn (by either
// phase), culled or occluded. CULL_PHASE_FIRST counts nothing.

struct PushConstants
{
    common::Camera* camera;
    indirectDraw::Instance* staticInstances;
    indirectDraw::Instance* dynamicInstances;
    indirectDraw::DrawBatch* drawBatches;
    uint* visibility;
    indirectDraw::DrawMeshTasksIndirectCommand* commands;
    indirectDraw::CullCounts* counts;
    uint* visibleLastFrame; // One per instance ID: 1 if it was visible last frame
    uint staticCount;
    uint dynamicCount;
    uint phase;     // CULL_PHASE_*
    uint occlusion; // CULL_PHASE_SECOND: 1 to test against 'pyramid'
    bindless::SampledImageDescriptor pyramid;
    uint2 depthSize; // The extent of the view's "Depth", which the pyramid reduces
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

[shader("compute")]
[numthreads(64, 1, 1)]
func main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    let instanceID = dispatchThreadID.x;
    if (instanceID >= push.staticCount + push.dynamicCount)
        return;

    let instance = indirectDraw::getInstance(push.staticInstances, push.dynamicInstances, push.staticCount, instanceID);
    let mesh = instance.mesh;

    // The store keeps a batch's slots below its instance count. Should the instance buffers hold more for this batch,
    // the extra ones would write into the next batch's slots.
    let batch = push.drawBatches[instance.drawBatch];
    if (instance.batchSlot >= batch.count)
        return;

    let camera = push.camera;
    let worldBounds = mesh->bounds.transform(instance.modelMatrix);
    let inFrustum = visibility::frustumVisible(worldBounds, camera->frustum);

    var draw = inFrustum;
    var occluded = false;
    var drawnFirst = false;
    if (push.phase != indirectDraw::CULL_PHASE_NONE)
    {
        // Phase 1 draws what was visible last frame; phase 2 finds out what that was before it overwrites it.
        drawnFirst = inFrustum && push.visibleLastFrame[instanceID] != 0;
        draw = drawnFirst;
    }
    if (push.phase == indirectDraw::CULL_PHASE_SECOND)
    {
        occluded = inFrustum && push.occlusion != 0 && occlusion::occluded(worldBounds, camera->viewProjection, push.pyramid, push.depthSize);
        let visible = inFrustum && !occluded;
        push.visibleLastFrame[instanceID] = visible ? 1 : 0;
        draw = visible && !drawnFirst;
    }
    let groupCountX = draw ? (mesh->meshletCount + TASK_GROUP_SIZE - 1) / TASK_GROUP_SIZE : 0;

    let slot = batch.offset + instance.batchSlot;
    push.visibility[slot] = instanceID;
    push.commands[slot] = indirectDraw::DrawMeshTasksIndirectCommand(groupCountX, 1, 1);

    if (batch.drawsGeometry == 0 || push.phase == indirectDraw::CULL_PHASE_FIRST)
        return;
    if (!inFrustum)
        InterlockedAdd(push.counts->culled, 1);
    else if (draw || drawnFirst)
        InterlockedAdd(push.counts->drawn, 1);
    else if (occluded)
        InterlockedAdd(push.counts->occluded, 1);
}
