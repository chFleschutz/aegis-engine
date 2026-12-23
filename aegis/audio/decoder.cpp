module;

#include <miniaudio.h>

module aegis.audio;

import std;

namespace aegis::audio
{
namespace
{
// miniaudio's decoder over a file's bytes, which it doesn't copy. miniaudio keeps pointers into it, so it never moves.
struct Decoder
{
    ma_decoder decoder{};
    bool ready{ false };

    Decoder() = default;
    Decoder(const Decoder&) = delete;
    Decoder(Decoder&&) = delete;
    auto operator=(const Decoder&) -> Decoder& = delete;
    auto operator=(Decoder&&) -> Decoder& = delete;

    ~Decoder()
    {
        if (ready)
            ma_decoder_uninit(&decoder);
    }

    [[nodiscard]] auto open(std::span<const std::byte> bytes, std::string_view name) -> std::expected<void, Error>
    {
        // Channels and sample rate 0: the file's own.
        const auto config = ma_decoder_config_init(ma_format_f32, 0, 0);
        if (const auto result = ma_decoder_init_memory(bytes.data(), bytes.size(), &config, &decoder); result != MA_SUCCESS)
            return makeError(ErrorCode::DecodeFailed, std::format("'{}' is no WAV or Ogg Vorbis file ({})", name, ma_result_description(result)));
        ready = true;
        return {};
    }

    // Decodes to the end in chunks, hands the samples of each to 'take' and returns the frames read. Chunks, because a
    // Vorbis stream's length is not always known up front.
    template<typename Take>
    [[nodiscard]] auto readToEnd(std::string_view name, Take take) -> std::expected<std::uint64_t, Error>
    {
        constexpr ma_uint64 chunkFrames{ 4096 };
        const auto channels = decoder.outputChannels;
        std::vector<float> chunk(chunkFrames * channels);
        std::uint64_t frames{ 0 };
        ma_result result{ MA_SUCCESS };
        while (result == MA_SUCCESS)
        {
            ma_uint64 read{ 0 };
            result = ma_decoder_read_pcm_frames(&decoder, chunk.data(), chunkFrames, &read);
            take(std::span{ chunk }.first(static_cast<std::size_t>(read * channels)));
            frames += read;
        }
        if (result != MA_AT_END)
            return makeError(ErrorCode::DecodeFailed, std::format("Cannot decode '{}' ({})", name, ma_result_description(result)));
        return frames;
    }
};

auto noAudio(std::string_view name) -> std::unexpected<Error>
{
    return makeError(ErrorCode::DecodeFailed, std::format("'{}' holds no audio", name));
}
}

auto decodeClip(std::span<const std::byte> bytes, std::string_view name) -> std::expected<assets::AudioClip, Error>
{
    Decoder source;
    if (const auto opened = source.open(bytes, name); !opened)
        return std::unexpected{ opened.error() };

    assets::AudioClip clip{ .channels = source.decoder.outputChannels, .sampleRate = source.decoder.outputSampleRate };
    const auto frames = source.readToEnd(name, [&clip](std::span<const float> chunk) { clip.samples.append_range(chunk); });
    if (!frames)
        return std::unexpected{ frames.error() };
    clip.frames = *frames;
    if (clip.frames == 0 || clip.channels == 0)
        return noAudio(name);
    clip.samples.shrink_to_fit();
    return clip;
}

auto openClip(std::vector<std::byte> bytes, std::string_view name) -> std::expected<assets::AudioClip, Error>
{
    Decoder source;
    if (const auto opened = source.open(bytes, name); !opened)
        return std::unexpected{ opened.error() };

    assets::AudioClip clip{ .channels = source.decoder.outputChannels, .sampleRate = source.decoder.outputSampleRate };
    ma_uint64 length{ 0 };
    if (ma_decoder_get_length_in_pcm_frames(&source.decoder, &length) == MA_SUCCESS && length > 0)
    {
        clip.frames = length;
    }
    else
    {
        // miniaudio reports 0 for a length it can't tell
        const auto frames = source.readToEnd(name, [](std::span<const float>) {});
        if (!frames)
            return std::unexpected{ frames.error() };
        clip.frames = *frames;
    }
    if (clip.frames == 0 || clip.channels == 0)
        return noAudio(name);
    clip.encoded = std::move(bytes); // The decoder reads them until here; the move keeps their address
    return clip;
}
}
