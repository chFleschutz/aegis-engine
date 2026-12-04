module;
#include <cassert>

#include "aegis/core/flags.h"

export module aegis.rhi:sync_state;
import std;
import :common;
import aegis.core;

// What a ResourceState synchronizes, in rhi terms so the derivation is testable without Vulkan types;
// vulkan_conversions maps each value one to one onto its Vulkan flag.
export namespace aegis::rhi::detail
{
/// @brief The image layout a state needs. IndirectRead and HostRead are buffer-only states and have none (Undefined).
enum class ImageLayout
{
    Undefined,
    Attachment,
    ReadOnly,
    General,
    TransferSrc,
    TransferDst,
    Present,
};

// clang-format off
enum class PipelineStage : std::uint32_t
{
    None                  = 0,
    AllCommands           = 1 << 0,
    ColorAttachmentOutput = 1 << 1,
    EarlyFragmentTests    = 1 << 2,
    LateFragmentTests     = 1 << 3,
    VertexShader          = 1 << 4,
    FragmentShader        = 1 << 5,
    ComputeShader         = 1 << 6,
    TaskShader            = 1 << 7,
    MeshShader            = 1 << 8,
    DrawIndirect          = 1 << 9,
    Copy                  = 1 << 10,
    Blit                  = 1 << 11,
    AllTransfer           = 1 << 12,
    Host                  = 1 << 13,
};
// clang-format on

AEGIS_FLAGS(PipelineStage)

// clang-format off
enum class MemoryAccess : std::uint32_t
{
    None                        = 0,
    ColorAttachmentRead         = 1 << 0,
    ColorAttachmentWrite        = 1 << 1,
    DepthStencilAttachmentRead  = 1 << 2,
    DepthStencilAttachmentWrite = 1 << 3,
    ShaderRead                  = 1 << 4,
    ShaderWrite                 = 1 << 5,
    IndirectCommandRead         = 1 << 6,
    TransferRead                = 1 << 7,
    TransferWrite               = 1 << 8,
    HostRead                    = 1 << 9,
};
// clang-format on

AEGIS_FLAGS(MemoryAccess)

struct SyncState
{
    ImageLayout layout;
    PipelineStage stages;
    MemoryAccess access;

    auto operator==(const SyncState&) const -> bool = default;
};

/// @brief The pipeline stages of a set of shader stages. ShaderStage::All is every command, so a barrier never
///        names a stage the device has not enabled.
[[nodiscard]] constexpr auto pipelineStages(ShaderStage stages) noexcept -> PipelineStage
{
    if (stages == ShaderStage::All)
        return PipelineStage::AllCommands;

    constexpr std::array table{
        std::pair{ ShaderStage::Vertex, PipelineStage::VertexShader },
        std::pair{ ShaderStage::Fragment, PipelineStage::FragmentShader },
        std::pair{ ShaderStage::Compute, PipelineStage::ComputeShader },
        std::pair{ ShaderStage::Task, PipelineStage::TaskShader },
        std::pair{ ShaderStage::Mesh, PipelineStage::MeshShader },
    };
    auto result = PipelineStage::None;
    for (const auto& [stage, pipelineStage] : table)
    {
        if (core::hasFlag(stages, stage))
            result |= pipelineStage;
    }
    return result;
}

/// @brief The layout, stages and accesses that 'state' needs and synchronizes.
[[nodiscard]] constexpr auto syncState(ResourceState state) noexcept -> SyncState
{
    const auto takesStages = state.access == Access::ShaderRead || state.access == Access::StorageRead ||
                             state.access == Access::StorageWrite || state.access == Access::DepthRead;
    assert((takesStages || state.stages == ShaderStage::None) && "This access kind takes no shader stages");
    assert((!takesStages || state.access == Access::DepthRead || state.stages != ShaderStage::None) &&
           "Shader and storage access needs at least one shader stage");

    switch (state.access)
    {
    case Access::Unknown:
        // All stages rather than none: the transition must wait for whatever used the resource
        // before, e.g. a swapchain image's acquire semaphore or the previous frame's depth writes.
        return { ImageLayout::Undefined, PipelineStage::AllCommands, MemoryAccess::None };
    case Access::ColorAttachment:
        return { ImageLayout::Attachment, PipelineStage::ColorAttachmentOutput,
            MemoryAccess::ColorAttachmentWrite | MemoryAccess::ColorAttachmentRead };
    case Access::DepthWrite:
        return { ImageLayout::Attachment, PipelineStage::EarlyFragmentTests | PipelineStage::LateFragmentTests,
            MemoryAccess::DepthStencilAttachmentWrite | MemoryAccess::DepthStencilAttachmentRead };
    case Access::DepthRead:
    {
        // The stages, if any, sample the depth image while it is also the read-only attachment.
        const auto sampled = state.stages != ShaderStage::None;
        return { ImageLayout::ReadOnly,
            PipelineStage::EarlyFragmentTests | PipelineStage::LateFragmentTests |
                (sampled ? pipelineStages(state.stages) : PipelineStage::None),
            MemoryAccess::DepthStencilAttachmentRead | (sampled ? MemoryAccess::ShaderRead : MemoryAccess::None) };
    }
    case Access::ShaderRead:
        return { ImageLayout::ReadOnly, pipelineStages(state.stages), MemoryAccess::ShaderRead };
    case Access::StorageRead:
        return { ImageLayout::General, pipelineStages(state.stages), MemoryAccess::ShaderRead };
    case Access::StorageWrite:
        return { ImageLayout::General, pipelineStages(state.stages), MemoryAccess::ShaderRead | MemoryAccess::ShaderWrite };
    case Access::IndirectRead:
        return { ImageLayout::Undefined, PipelineStage::DrawIndirect, MemoryAccess::IndirectCommandRead };
    case Access::CopySrc:
        return { ImageLayout::TransferSrc, PipelineStage::Copy | PipelineStage::Blit, MemoryAccess::TransferRead };
    case Access::CopyDst:
        // All transfer stages: fills and clears write from the clear stage, not copy or blit.
        return { ImageLayout::TransferDst, PipelineStage::AllTransfer, MemoryAccess::TransferWrite };
    case Access::Present:
        // All stages rather than none: the render-finished semaphore signal must cover the
        // transition, and it only covers work in its stage mask.
        return { ImageLayout::Present, PipelineStage::AllCommands, MemoryAccess::None };
    case Access::HostRead:
        // The host stage makes the GPU's writes visible to the host, which a wait on the queue alone does not.
        return { ImageLayout::Undefined, PipelineStage::Host, MemoryAccess::HostRead };
    }
    std::unreachable();
}
}
