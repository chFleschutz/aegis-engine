#include <doctest/doctest.h>

import std;
import aegis.rhi;

namespace
{
using namespace aegis::rhi::detail;

constexpr PipelineCacheIdentity device{
    .vendorID = 0x10de,
    .deviceID = 0x2684,
    .uuid = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 },
};

auto appendLittleEndian(std::vector<std::byte>& data, std::uint32_t value) -> void
{
    for (int i = 0; i < 4; ++i)
        data.push_back(static_cast<std::byte>((value >> (8 * i)) & 0xff));
}

/// @brief Pipeline cache data as a driver writes it: a version-one header for 'identity', then 'payload' bytes.
auto cacheData(const PipelineCacheIdentity& identity, std::size_t payload = 64) -> std::vector<std::byte>
{
    std::vector<std::byte> data;
    appendLittleEndian(data, 32); // headerSize
    appendLittleEndian(data, 1);  // VK_PIPELINE_CACHE_HEADER_VERSION_ONE
    appendLittleEndian(data, identity.vendorID);
    appendLittleEndian(data, identity.deviceID);
    for (const auto byte : identity.uuid)
        data.push_back(static_cast<std::byte>(byte));
    data.resize(data.size() + payload, std::byte{ 0xab });
    return data;
}
}

TEST_SUITE("rhi::checkPipelineCacheHeader")
{
    TEST_CASE("data from the same device and driver matches")
    {
        CHECK(checkPipelineCacheHeader(cacheData(device), device) == PipelineCacheCheck::Match);
    }

    TEST_CASE("a header with no data after it matches")
    {
        CHECK(checkPipelineCacheHeader(cacheData(device, 0), device) == PipelineCacheCheck::Match);
    }

    TEST_CASE("data from another vendor is rejected")
    {
        auto other = device;
        other.vendorID = 0x1002;
        CHECK(checkPipelineCacheHeader(cacheData(other), device) == PipelineCacheCheck::OtherVendor);
    }

    TEST_CASE("data from another GPU of the same vendor is rejected")
    {
        auto other = device;
        other.deviceID = 0x2704;
        CHECK(checkPipelineCacheHeader(cacheData(other), device) == PipelineCacheCheck::OtherDevice);
    }

    TEST_CASE("data with another pipeline cache UUID is rejected")
    {
        auto other = device;
        other.uuid.back() = 0;
        CHECK(checkPipelineCacheHeader(cacheData(other), device) == PipelineCacheCheck::OtherDriver);
    }

    TEST_CASE("data cut off inside the header is truncated")
    {
        const auto data = cacheData(device, 0);
        CHECK(checkPipelineCacheHeader(std::span{ data }.first(31), device) == PipelineCacheCheck::Truncated);
        CHECK(checkPipelineCacheHeader(std::span{ data }.first(4), device) == PipelineCacheCheck::Truncated);
        CHECK(checkPipelineCacheHeader({}, device) == PipelineCacheCheck::Truncated);
    }

    TEST_CASE("data shorter than the header size it states is truncated")
    {
        auto data = cacheData(device, 0);
        data[0] = std::byte{ 48 }; // A longer header than the 32 bytes that follow
        CHECK(checkPipelineCacheHeader(data, device) == PipelineCacheCheck::Truncated);
    }

    TEST_CASE("a header size below the version-one header is truncated")
    {
        auto data = cacheData(device);
        data[0] = std::byte{ 16 };
        CHECK(checkPipelineCacheHeader(data, device) == PipelineCacheCheck::Truncated);
    }

    TEST_CASE("an unknown header version is rejected")
    {
        auto data = cacheData(device);
        data[4] = std::byte{ 2 };
        CHECK(checkPipelineCacheHeader(data, device) == PipelineCacheCheck::UnknownVersion);
    }

    TEST_CASE("the header fields are read least significant byte first")
    {
        // The vendor ID's bytes as a big-endian reader would see them: 0xde100000
        auto data = cacheData(device);
        std::ranges::reverse(std::span{ data }.subspan(8, 4));
        CHECK(checkPipelineCacheHeader(data, device) == PipelineCacheCheck::OtherVendor);
    }
}
