#include <doctest/doctest.h>

import std;
import aegis.rhi;

using aegis::rhi::ResourceState;
using aegis::rhi::ShaderStage;
using aegis::rhi::detail::ImageLayout;
using aegis::rhi::detail::MemoryAccess;
using aegis::rhi::detail::PipelineStage;
using aegis::rhi::detail::SyncState;
using aegis::rhi::detail::syncState;

TEST_SUITE("rhi::syncState")
{
    TEST_CASE("an unknown state discards contents and waits for every command")
    {
        CHECK(syncState(ResourceState::unknown) == SyncState{ ImageLayout::Undefined, PipelineStage::AllCommands, MemoryAccess::None });
    }

    TEST_CASE("a color attachment reads and writes in the color output stage")
    {
        CHECK(syncState(ResourceState::colorAttachment) ==
              SyncState{ ImageLayout::Attachment, PipelineStage::ColorAttachmentOutput,
                  MemoryAccess::ColorAttachmentRead | MemoryAccess::ColorAttachmentWrite });
    }

    TEST_CASE("a depth write tests and writes in both fragment test stages")
    {
        CHECK(syncState(ResourceState::depthWrite) ==
              SyncState{ ImageLayout::Attachment, PipelineStage::EarlyFragmentTests | PipelineStage::LateFragmentTests,
                  MemoryAccess::DepthStencilAttachmentRead | MemoryAccess::DepthStencilAttachmentWrite });
    }

    TEST_CASE("a depth read is a read-only attachment without stages")
    {
        CHECK(syncState(ResourceState::depthRead()) ==
              SyncState{ ImageLayout::ReadOnly, PipelineStage::EarlyFragmentTests | PipelineStage::LateFragmentTests,
                  MemoryAccess::DepthStencilAttachmentRead });
    }

    TEST_CASE("a depth read with stages is also sampled by them")
    {
        CHECK(syncState(ResourceState::depthRead(ShaderStage::Fragment)) ==
              SyncState{ ImageLayout::ReadOnly,
                  PipelineStage::EarlyFragmentTests | PipelineStage::LateFragmentTests | PipelineStage::FragmentShader,
                  MemoryAccess::DepthStencilAttachmentRead | MemoryAccess::ShaderRead });
    }

    TEST_CASE("a shader read is read-only in the stages that read it")
    {
        SUBCASE("vertex")
        {
            CHECK(syncState(ResourceState::shaderRead(ShaderStage::Vertex)) ==
                  SyncState{ ImageLayout::ReadOnly, PipelineStage::VertexShader, MemoryAccess::ShaderRead });
        }
        SUBCASE("fragment")
        {
            CHECK(syncState(ResourceState::shaderRead(ShaderStage::Fragment)) ==
                  SyncState{ ImageLayout::ReadOnly, PipelineStage::FragmentShader, MemoryAccess::ShaderRead });
        }
        SUBCASE("compute")
        {
            CHECK(syncState(ResourceState::shaderRead(ShaderStage::Compute)) ==
                  SyncState{ ImageLayout::ReadOnly, PipelineStage::ComputeShader, MemoryAccess::ShaderRead });
        }
        SUBCASE("task and mesh")
        {
            CHECK(syncState(ResourceState::shaderRead(ShaderStage::Task)).stages == PipelineStage::TaskShader);
            CHECK(syncState(ResourceState::shaderRead(ShaderStage::Mesh)).stages == PipelineStage::MeshShader);
        }
    }

    TEST_CASE("a resource read by two stages synchronizes both")
    {
        CHECK(syncState(ResourceState::shaderRead(ShaderStage::Fragment | ShaderStage::Compute)) ==
              SyncState{ ImageLayout::ReadOnly, PipelineStage::FragmentShader | PipelineStage::ComputeShader, MemoryAccess::ShaderRead });
        CHECK(syncState(ResourceState::shaderRead(ShaderStage::Task | ShaderStage::Mesh)).stages ==
              (PipelineStage::TaskShader | PipelineStage::MeshShader));
    }

    TEST_CASE("every shader stage synchronizes with all commands")
    {
        CHECK(syncState(ResourceState::shaderRead(ShaderStage::All)) ==
              SyncState{ ImageLayout::ReadOnly, PipelineStage::AllCommands, MemoryAccess::ShaderRead });
    }

    TEST_CASE("a storage read is in the general layout and only reads")
    {
        CHECK(syncState(ResourceState::storageRead(ShaderStage::Compute)) ==
              SyncState{ ImageLayout::General, PipelineStage::ComputeShader, MemoryAccess::ShaderRead });
    }

    TEST_CASE("a storage write also reads, from any stage")
    {
        CHECK(syncState(ResourceState::storageWrite(ShaderStage::Compute)) ==
              SyncState{ ImageLayout::General, PipelineStage::ComputeShader, MemoryAccess::ShaderRead | MemoryAccess::ShaderWrite });
        CHECK(syncState(ResourceState::storageWrite(ShaderStage::Fragment | ShaderStage::Mesh)) ==
              SyncState{ ImageLayout::General, PipelineStage::FragmentShader | PipelineStage::MeshShader,
                  MemoryAccess::ShaderRead | MemoryAccess::ShaderWrite });
    }

    TEST_CASE("an indirect read has no image layout")
    {
        CHECK(syncState(ResourceState::indirectRead) ==
              SyncState{ ImageLayout::Undefined, PipelineStage::DrawIndirect, MemoryAccess::IndirectCommandRead });
    }

    TEST_CASE("copies read from copy and blit and write from every transfer stage")
    {
        CHECK(syncState(ResourceState::copySrc) ==
              SyncState{ ImageLayout::TransferSrc, PipelineStage::Copy | PipelineStage::Blit, MemoryAccess::TransferRead });
        CHECK(syncState(ResourceState::copyDst) ==
              SyncState{ ImageLayout::TransferDst, PipelineStage::AllTransfer, MemoryAccess::TransferWrite });
    }

    TEST_CASE("present covers every command")
    {
        CHECK(syncState(ResourceState::present) == SyncState{ ImageLayout::Present, PipelineStage::AllCommands, MemoryAccess::None });
    }

    TEST_CASE("a host read is in the host stage and has no image layout")
    {
        CHECK(syncState(ResourceState::hostRead) == SyncState{ ImageLayout::Undefined, PipelineStage::Host, MemoryAccess::HostRead });
    }
}

TEST_SUITE("rhi::ResourceState")
{
    TEST_CASE("states with the same kind but other stages differ")
    {
        CHECK(ResourceState::shaderRead(ShaderStage::Fragment) == ResourceState::shaderRead(ShaderStage::Fragment));
        CHECK(ResourceState::shaderRead(ShaderStage::Fragment) != ResourceState::shaderRead(ShaderStage::Compute));
        CHECK(ResourceState::storageRead(ShaderStage::Compute) != ResourceState::storageWrite(ShaderStage::Compute));
    }
}
