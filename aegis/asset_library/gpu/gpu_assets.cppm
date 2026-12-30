export module aegis.asset_library.gpu;

import std;
import aegis.asset_library;
import aegis.assets;
import aegis.assets.store;
import aegis.rhi;

// The asset types whose objects live on the GPU, for an AssetLibrary on a device. The library itself needs no device,
// so what imports it (a game) does not import aegis.rhi; the engine, which holds the device, registers these.
export namespace aegis
{
/// @brief An environment's bake on the GPU, as an EnvironmentBaker started it (render_passes::PendingBake behind it):
///        the library polls it and publishes the environment once the GPU is done, so the CPU doesn't wait for it. The
///        functions share the bake, and the last of them to go waits for the GPU if it is not done. Main thread only.
struct EnvironmentBake
{
    /// @brief Whether the GPU finished the bake, without waiting.
    std::function<bool()> done;
    /// @brief The environment, once the bake is done (it waits for it otherwise), or why it failed. Once.
    std::function<std::expected<std::shared_ptr<assets::Environment>, std::string>()> take;
};

/// @brief Starts the bake of an environment from its equirectangular texture: the cube and its lighting maps, on the
///        GPU (render_passes::Ibl, in the render passes this module doesn't link), submitted without waiting. The bake
///        holds 'equirect' until it is taken. The message says why it could not start.
using EnvironmentBaker = std::function<std::expected<EnvironmentBake, std::string>(std::shared_ptr<const assets::Texture> equirect)>;

/// @brief What the GPU assets of a library are created from.
struct GpuAssetsDesc
{
    rhi::Device& device;
    /// @brief Bakes the environments the library loads (the engine creates it); empty: environment files fail to load
    ///        and get the black environment.
    EnvironmentBaker bakeEnvironment;
    /// @brief The bytes AssetLibrary::update() uploads per call at most: it stops publishing requests once the uploads
    ///        it queued reach it (rhi::Device::queuedUploadBytes, the staging bytes, so it is the same on every
    ///        machine), and the rest go on in the next update. A model uploads part by part (assets::ModelUpload) and
    ///        publishes once its last part is done. A part larger than the budget still uploads whole, in an update of
    ///        its own if it comes first. waitForAssets() and a load ignore it. The default is the staging ring's size.
    std::uint64_t uploadBudget{ 64ull * 1024 * 1024 };
    /// @brief The time AssetLibrary::update() spends uploading per call at most: it also stops publishing requests once
    ///        it has run this long (wall-clock: the byte budget doesn't bound the CPU time of the uploads it lets
    ///        through), and the rest go on in the next update. The first upload of an update still goes, however long
    ///        it takes. waitForAssets() and a load ignore it, as they ignore the byte budget.
    std::chrono::microseconds uploadTime{ std::chrono::milliseconds{ 4 } };
};

/// @brief Reads the engine content's material templates (pbr.template and unlit.template, assets::engine::pbrTemplate
///        and unlitTemplate) from 'store' with their surface shaders' parameter blocks, which the build reflects into
///        'shaders' (surfaces/<surface>.layout.json): what assets::DefaultAssets::create builds the default templates from.
/// @return The file that could not be found, read or parsed, and why (AssetLibraryErrorCode::ReadFailed).
[[nodiscard]] auto loadEngineTemplates(const assets::AssetStore& store, const std::filesystem::path& shaders)
    -> std::expected<assets::EngineTemplates, AssetLibraryError>;

/// @brief Gives 'library' the GPU asset types on 'desc.device': creates the default assets (assets::DefaultAssets,
///        from the engine templates of the library's engine content), registers the asset loaders of assets::Texture,
///        assets::StaticMesh, assets::Environment and assets::Model, gives the library its material templates and its
///        fallback material, the black default environment, the upload budget and the device's idle before a reload.
///        Call it once, right after creating the library, before anything loads. The device must outlive the library.
/// @return ReadFailed if the engine templates cannot be read, CreateFailed if the default assets cannot be created,
///         AlreadyRegistered if a GPU type has a loader.
[[nodiscard]] auto registerGpuAssets(AssetLibrary& library, const GpuAssetsDesc& desc) -> std::expected<void, AssetLibraryError>;
}
