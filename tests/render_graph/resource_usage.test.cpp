#include <doctest/doctest.h>

import std;
import aegis.render_graph;
import aegis.rhi;

namespace
{
using namespace aegis::render_graph;
using namespace aegis::render_graph::detail;

constexpr auto allUsages = std::to_array({
    Usage::ColorAttachment,
    Usage::DepthAttachment,
    Usage::DepthRead,
    Usage::Sampled,
    Usage::StorageRead,
    Usage::StorageWrite,
    Usage::ShaderRead,
    Usage::IndirectRead,
    Usage::TransferSrc,
    Usage::TransferDst,
    Usage::HostWrite,
    Usage::HostRead,
});

constexpr auto isImageUsage(Usage usage) -> bool
{
    return layoutClass(usage) != LayoutClass::None;
}

// An access of the kind 'usage', by the compute stage where the kind takes stages.
constexpr auto anyAccess(Usage usage) -> Access
{
    const bool stages = takesStages(usage) && usage != Usage::DepthRead;
    return Access{ usage, stages ? aegis::rhi::ShaderStage::Compute : aegis::rhi::ShaderStage::None };
}
}

TEST_SUITE("render_graph::Usage")
{
    TEST_CASE("every write usage maps to a writing state and every image usage has a layout class")
    {
        for (const auto usage : allUsages)
        {
            CAPTURE(static_cast<int>(usage));

            if (usage == Usage::HostWrite)
            {
                CHECK(isWrite(usage));
                CHECK(toResourceState(anyAccess(usage)) == aegis::rhi::ResourceState::unknown);
                continue;
            }

            CHECK(toResourceState(anyAccess(usage)) != aegis::rhi::ResourceState::unknown);

            // Only writes may leave a read-only state: a read usage never maps to a writing state.
            using aegis::rhi::Access;
            const auto access = toResourceState(anyAccess(usage)).access;
            const bool writingState = access == Access::ColorAttachment || access == Access::DepthWrite || access == Access::CopyDst || access == Access::StorageWrite;
            CHECK(isWrite(usage) == writingState);

            // An image usage has a layout class and image usage flags; a buffer-only usage has neither.
            const bool imageFlags = toImageUsage(usage) != aegis::rhi::ImageUsage::None;
            CHECK(isImageUsage(usage) == imageFlags);
        }
    }
}

TEST_SUITE("render_graph::Usage")
{
    TEST_CASE("every usage fits images or buffers, and the image usages are the ones with a layout")
    {
        for (const auto usage : allUsages)
        {
            CAPTURE(static_cast<int>(usage));
            CHECK((supportsImage(usage) || supportsBuffer(usage)));
            CHECK(supportsImage(usage) == isImageUsage(usage));
            CHECK_FALSE(usageName(usage).empty());
            CHECK(usageName(anyAccess(usage)).starts_with(usageName(usage)));
        }
    }

    TEST_CASE("images take attachments and samples, buffers take device-address and indirect reads")
    {
        CHECK(supportsImage(Usage::ColorAttachment));
        CHECK_FALSE(supportsBuffer(Usage::ColorAttachment));
        CHECK(supportsBuffer(Usage::ShaderRead));
        CHECK_FALSE(supportsImage(Usage::ShaderRead));
        CHECK(supportsImage(Usage::TransferSrc));
        CHECK(supportsBuffer(Usage::TransferSrc));
    }
}

TEST_SUITE("render_graph::Access")
{
    using aegis::rhi::ResourceState;
    using aegis::rhi::ShaderStage;

    TEST_CASE("an access passes its stages to the resource state")
    {
        const auto both = ShaderStage::Fragment | ShaderStage::Compute;
        CHECK(toResourceState(Access{ Usage::Sampled, both }) == ResourceState::shaderRead(both));
        CHECK(toResourceState(Access{ Usage::StorageRead, ShaderStage::Fragment }) == ResourceState::storageRead(ShaderStage::Fragment));
        CHECK(toResourceState(Access{ Usage::StorageWrite, ShaderStage::Mesh }) == ResourceState::storageWrite(ShaderStage::Mesh));
        CHECK(toResourceState(Access{ Usage::DepthRead, ShaderStage::Fragment }) == ResourceState::depthRead(ShaderStage::Fragment));
        CHECK(toResourceState(access::depthRead) == ResourceState::depthRead());
    }

    TEST_CASE("the named accesses keep the states of the passes")
    {
        CHECK(toResourceState(access::sampledFragment) == ResourceState::shaderRead(ShaderStage::Fragment));
        CHECK(toResourceState(access::sampledCompute) == ResourceState::shaderRead(ShaderStage::Compute));
        CHECK(toResourceState(access::sampledTask) == ResourceState::shaderRead(ShaderStage::Task));
        CHECK(toResourceState(access::storageReadCompute) == ResourceState::storageRead(ShaderStage::Compute));
        CHECK(toResourceState(access::storageWriteCompute) == ResourceState::storageWrite(ShaderStage::Compute));
        CHECK(toResourceState(access::shaderRead) == ResourceState::shaderRead(ShaderStage::All));
    }

    TEST_CASE("an access's name lists its stages")
    {
        CHECK(usageName(access::colorAttachment) == "ColorAttachment");
        CHECK(usageName(access::depthRead) == "DepthRead");
        CHECK(usageName(access::sampledFragment) == "Sampled(Fragment)");
        CHECK(usageName(Access{ Usage::Sampled, ShaderStage::Fragment | ShaderStage::Compute }) == "Sampled(Fragment|Compute)");
        CHECK(usageName(Access{ Usage::StorageWrite, ShaderStage::All }) == "StorageWrite(All)");
    }
}
