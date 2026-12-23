export module aegis.assets.data:audio_clip;
import std;

export namespace aegis::assets
{
/// @brief A sound in memory, in one of two forms: decoded, as interleaved 32-bit float samples (audio::decodeClip), or
///        streamed, as its file's bytes, which each play decodes as it goes (audio::openClip). Made from a `.wav` or `.ogg`
///        file when the asset library loads it from its store, streamed if its sidecar says so (ImportSettings::streamed);
///        the store holds the file's bytes unchanged (AssetStore::loadAudio).
struct AudioClip
{
    /// @brief The asset type's name, for the editor (reflect::FieldInfo::assetType)
    static constexpr std::string_view assetType{ "AudioClip" };

    std::uint32_t channels{ 0 };   ///< The source's own
    std::uint32_t sampleRate{ 0 }; ///< The source's own
    /// @brief Samples per channel: a decoded clip's samples.size() is frames * channels.
    std::uint64_t frames{ 0 };
    /// @brief Empty in a streamed clip.
    std::vector<float> samples;
    /// @brief A streamed clip's file, a `.wav` or `.ogg`; empty in a decoded clip.
    std::vector<std::byte> encoded;

    /// @brief The clip's length at its own sample rate.
    [[nodiscard]] auto seconds() const -> float { return sampleRate == 0 ? 0.0f : static_cast<float>(frames) / static_cast<float>(sampleRate); }
};
}
