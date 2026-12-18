module aegis.asset_library;

import std;
import aegis.assets.data;
import aegis.core;

namespace aegis
{
auto AssetCache::claimName(std::string_view name, std::type_index type, bool hasLoader) -> std::expected<void, AssetLibraryError>
{
    if (const auto it = m_names.find(name); it != m_names.end() && it->second != type)
        return makeError(AssetLibraryErrorCode::AlreadyRegistered, std::format("another C++ type is the asset type '{}'", name));
    if (hasLoader)
        return makeError(AssetLibraryErrorCode::AlreadyRegistered, std::format("the asset type '{}' has an asset loader", name));
    m_names.emplace(std::string{ name }, type);
    return {};
}

auto AssetCache::requestEarly(std::span<const TypedAssetId> early) -> std::vector<std::shared_ptr<void>>
{
    std::vector<std::shared_ptr<void>> slots;
    for (const auto& asset : early)
    {
        if (const auto type = m_types.find(asset.type); type != m_types.end() && type->second.request)
            slots.push_back(type->second.request(*this, asset.id));
    }
    return slots;
}

auto AssetCache::update(const std::function<bool()>& withinBudget) -> std::size_t
{
    m_mainThread.assertSameThread();
    return m_queue.update(withinBudget);
}

auto AssetCache::waitForAll() -> void
{
    m_mainThread.assertSameThread();
    m_queue.waitForAll();
}

void AssetCache::logFailure(std::string_view assetType, assets::AssetId id, const std::string& message, bool fallback)
{
    log::warn("Failed to load {} {}: {}{}", assetType, id, message, fallback ? "; using a fallback" : "");
}

void AssetCache::logReloadFailure(std::string_view assetType, assets::AssetId id, const std::string& message)
{
    log::warn("Cannot update {} {} in place on a reload: {}; what holds it keeps the old contents", assetType, id, message);
}
}
