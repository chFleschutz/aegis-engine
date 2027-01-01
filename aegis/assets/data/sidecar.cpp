module;

#include <glaze/glaze.hpp>
#include <xxhash.h>

module aegis.assets.data;
import std;
import aegis.core;
import aegis.math;

namespace aegis::assets
{
namespace
{
// The file shapes, with IDs as text so a bad ID is reported by name instead of by glaze.
struct SettingsFile
{
    std::string upAxis{ "Y" };
    std::string handedness{ "Right" };
    double scale{ 1.0 };
    bool strictNames{ false };
    std::optional<bool> srgb;
    std::optional<bool> streamed; // Written only when true
};

// A part's settings: only the ones that differ from the defaults.
struct PartSettingsFile
{
    std::optional<std::string> upAxis;
    std::optional<std::string> handedness;
    std::optional<double> scale;
    std::optional<bool> strictNames;
    std::optional<bool> srgb;
    std::optional<bool> streamed; // Written only when true
};

// A socket: offsets that are the identity are left out. Each is an array on one line, as in scene files (glaze's pretty
// output puts each number on a line of its own); a rotation is [x, y, z, w].
struct SocketFile
{
    std::string name;
    std::string joint;
    std::optional<glz::raw_json> translation;
    std::optional<glz::raw_json> rotation;
    std::optional<glz::raw_json> scale;
};

// A clip's marker. Its time is raw so that a bad one is reported by the marker's name.
struct MarkerFile
{
    std::string name;
    std::optional<glz::raw_json> time;
};

struct PartFile
{
    std::string id;
    std::optional<PartSettingsFile> settings;
    std::optional<std::vector<SocketFile>> sockets;
    std::optional<std::vector<MarkerFile>> markers;
};

// A part's entry: its ID, or its ID with its settings, sockets or markers.
using EntryFile = std::variant<std::string, PartFile>;

struct SidecarFile
{
    std::string id;
    std::string importer;
    std::uint32_t importerVersion{ 1 };
    SettingsFile settings;
    std::map<std::string, EntryFile> subAssets;
};

struct HeaderFile
{
    std::string type;
    std::string id;
    std::uint32_t version{ 0 };
};

constexpr glz::opts readOptions{ .comments = true, .error_on_unknown_keys = false };
// Two-space indentation (glaze defaults to three).
struct WriteOptions : glz::opts
{
    std::uint8_t indentation_width = 2;
};
constexpr WriteOptions writeOptions{ { .prettify = true } };

auto parseId(const std::string& text, std::string_view what) -> std::expected<AssetId, Error>
{
    if (const auto id = AssetId::parse(text))
        return *id;
    return makeError(ErrorCode::InvalidData, std::format("{} '{}' is not 16 lowercase hex digits", what, text));
}

auto toSettings(const PartSettingsFile& file) -> ImportSettings
{
    ImportSettings settings;
    settings.upAxis = file.upAxis.value_or(settings.upAxis);
    settings.handedness = file.handedness.value_or(settings.handedness);
    settings.scale = file.scale.value_or(settings.scale);
    settings.strictNames = file.strictNames.value_or(settings.strictNames);
    settings.srgb = file.srgb;
    settings.streamed = file.streamed.value_or(settings.streamed);
    return settings;
}

template<std::size_t N>
auto readFloats(const glz::raw_json& raw, std::string_view what) -> std::expected<std::array<float, N>, Error>
{
    std::vector<float> read;
    if (const auto result = glz::read_json(read, raw.str); result || read.size() != N)
        return makeError(ErrorCode::DecodeFailed, std::format("{} is not an array of {} numbers: {}", what, N, raw.str));
    std::array<float, N> values{};
    std::ranges::copy(read, values.begin());
    return values;
}

template<std::size_t N>
auto writeFloats(const std::array<float, N>& values) -> glz::raw_json
{
    std::string text{ "[" };
    for (std::size_t i = 0; i < N; ++i)
        text += std::format("{}{}", i == 0 ? "" : ", ", values[i]);
    text += "]";
    return glz::raw_json{ std::move(text) };
}

auto toSocket(const SocketFile& file, std::string_view key) -> std::expected<Socket, Error>
{
    Socket socket{ .name = file.name, .joint = file.joint };
    const auto what = [&](std::string_view offset) { return std::format("subAssets['{}'] socket '{}' {}", key, file.name, offset); };
    if (file.translation)
    {
        const auto t = readFloats<3>(*file.translation, what("translation"));
        if (!t)
            return std::unexpected{ t.error() };
        socket.translation = math::Float3{ (*t)[0], (*t)[1], (*t)[2] };
    }
    if (file.rotation)
    {
        const auto r = readFloats<4>(*file.rotation, what("rotation"));
        if (!r)
            return std::unexpected{ r.error() };
        socket.rotation = math::Quat::fromXyzw((*r)[0], (*r)[1], (*r)[2], (*r)[3]);
    }
    if (file.scale)
    {
        const auto s = readFloats<3>(*file.scale, what("scale"));
        if (!s)
            return std::unexpected{ s.error() };
        socket.scale = math::Float3{ (*s)[0], (*s)[1], (*s)[2] };
    }
    return socket;
}

auto toFile(const Socket& socket) -> SocketFile
{
    SocketFile file{ .name = socket.name, .joint = socket.joint, .translation = std::nullopt, .rotation = std::nullopt, .scale = std::nullopt };
    if (socket.translation != math::Float3{ 0.0f })
        file.translation = writeFloats(std::array{ socket.translation.x, socket.translation.y, socket.translation.z });
    if (socket.rotation != math::Quat::identity())
        file.rotation = writeFloats(std::array{ socket.rotation.x, socket.rotation.y, socket.rotation.z, socket.rotation.w });
    if (socket.scale != math::Float3{ 1.0f })
        file.scale = writeFloats(std::array{ socket.scale.x, socket.scale.y, socket.scale.z });
    return file;
}

auto toMarker(const MarkerFile& file, std::string_view key) -> std::expected<ClipMarker, Error>
{
    ClipMarker marker{ .name = file.name };
    const auto bad = [&](std::string_view why) {
        return makeError(ErrorCode::DecodeFailed, std::format("subAssets['{}'] marker '{}' {}", key, file.name, why));
    };
    if (!file.time)
        return bad("has no time");
    if (const auto result = glz::read_json(marker.time, file.time->str); result || !std::isfinite(marker.time))
        return bad(std::format("time is not a number: {}", file.time->str));
    if (marker.time < 0.0f)
        return bad(std::format("time is negative: {}", file.time->str));
    return marker;
}

auto toFile(const ClipMarker& marker) -> MarkerFile
{
    return { .name = marker.name, .time = glz::raw_json{ std::format("{}", marker.time) } };
}

auto writtenStreamed(const ImportSettings& settings) -> std::optional<bool>
{
    return settings.streamed ? std::optional{ true } : std::nullopt;
}

auto toFile(const ImportSettings& settings) -> PartSettingsFile
{
    const ImportSettings defaults;
    PartSettingsFile file;
    if (settings.upAxis != defaults.upAxis)
        file.upAxis = settings.upAxis;
    if (settings.handedness != defaults.handedness)
        file.handedness = settings.handedness;
    if (settings.scale != defaults.scale)
        file.scale = settings.scale;
    if (settings.strictNames != defaults.strictNames)
        file.strictNames = settings.strictNames;
    file.srgb = settings.srgb;
    file.streamed = writtenStreamed(settings);
    return file;
}
}
}

template<>
struct glz::meta<aegis::assets::SettingsFile>
{
    using T = aegis::assets::SettingsFile;
    static constexpr auto value = object("upAxis", &T::upAxis, "handedness", &T::handedness, "scale", &T::scale, "strictNames", &T::strictNames, "srgb", &T::srgb,
        "streamed", &T::streamed);
};

template<>
struct glz::meta<aegis::assets::PartSettingsFile>
{
    using T = aegis::assets::PartSettingsFile;
    static constexpr auto value = object("upAxis", &T::upAxis, "handedness", &T::handedness, "scale", &T::scale, "strictNames", &T::strictNames, "srgb", &T::srgb,
        "streamed", &T::streamed);
};

template<>
struct glz::meta<aegis::assets::PartFile>
{
    using T = aegis::assets::PartFile;
    static constexpr auto value = object("id", &T::id, "settings", &T::settings, "sockets", &T::sockets, "markers", &T::markers);
};

template<>
struct glz::meta<aegis::assets::MarkerFile>
{
    using T = aegis::assets::MarkerFile;
    static constexpr auto value = object("name", &T::name, "time", &T::time);
};

template<>
struct glz::meta<aegis::assets::SocketFile>
{
    using T = aegis::assets::SocketFile;
    static constexpr auto value = object("name", &T::name, "joint", &T::joint, "translation", &T::translation, "rotation", &T::rotation, "scale", &T::scale);
};

template<>
struct glz::meta<aegis::assets::SidecarFile>
{
    using T = aegis::assets::SidecarFile;
    static constexpr auto value = object("id", &T::id, "importer", &T::importer, "importerVersion", &T::importerVersion,
        "settings", &T::settings, "subAssets", &T::subAssets);
};

template<>
struct glz::meta<aegis::assets::HeaderFile>
{
    using T = aegis::assets::HeaderFile;
    static constexpr auto value = object("type", &T::type, "id", &T::id, "version", &T::version);
};

namespace aegis::assets
{
auto textureSrgb(const ImportSettings& settings, bool usage) -> bool
{
    return settings.srgb.value_or(usage);
}

auto Sidecar::subAssetId(const std::string& key) -> AssetId
{
    auto [it, inserted] = subAssets.try_emplace(key, AssetId{});
    if (inserted)
        it->second = deriveSubAssetId(id, key);
    return it->second;
}

auto deriveSubAssetId(AssetId file, std::string_view key) -> AssetId
{
    std::string bytes(8, '\0');
    for (std::size_t i = 0; i < 8; ++i)
        bytes[i] = static_cast<char>(file.value >> (8 * i));
    bytes += key;
    return AssetId{ XXH3_64bits(bytes.data(), bytes.size()) };
}

auto sidecarPath(const std::filesystem::path& source) -> std::filesystem::path
{
    auto path = source;
    path += ".meta";
    return path;
}

auto parseSidecar(std::string_view json) -> std::expected<Sidecar, Error>
{
    SidecarFile file;
    if (const auto result = glz::read<readOptions>(file, json); result)
        return makeError(ErrorCode::DecodeFailed, std::format("sidecar: {}", glz::format_error(result, json)));

    Sidecar sidecar;
    auto id = parseId(file.id, "id");
    if (!id)
        return std::unexpected{ std::move(id.error()) };
    sidecar.id = *id;
    sidecar.importer = std::move(file.importer);
    sidecar.importerVersion = file.importerVersion;
    sidecar.settings = ImportSettings{ std::move(file.settings.upAxis), std::move(file.settings.handedness), file.settings.scale,
        file.settings.strictNames, file.settings.srgb, file.settings.streamed.value_or(false) };
    for (const auto& [key, entry] : file.subAssets)
    {
        const auto* object = std::get_if<PartFile>(&entry);
        auto part = parseId(object ? object->id : std::get<std::string>(entry), std::format("subAssets['{}']", key));
        if (!part)
            return std::unexpected{ std::move(part.error()) };
        sidecar.subAssets.emplace(key, *part);
        if (!object)
            continue;
        // An entry of its ID alone has the default settings, as before sockets; one with sockets or markers has settings only if it says so
        if (object->settings || (!object->sockets && !object->markers))
            sidecar.partSettings.emplace(key, toSettings(object->settings.value_or(PartSettingsFile{})));
        for (const auto& marker : object->markers.value_or(std::vector<MarkerFile>{}))
        {
            auto read = toMarker(marker, key);
            if (!read)
                return std::unexpected{ std::move(read.error()) };
            sidecar.partMarkers[key].push_back(std::move(*read));
        }
        if (!object->sockets || object->sockets->empty())
            continue;
        auto& sockets = sidecar.partSockets[key];
        for (const auto& socket : *object->sockets)
        {
            if (std::ranges::contains(sockets, socket.name, &Socket::name))
            {
                log::warn("The sidecar's part '{}' has more than one socket '{}'; the first is kept", key, socket.name);
                continue;
            }
            auto read = toSocket(socket, key);
            if (!read)
                return std::unexpected{ std::move(read.error()) };
            sockets.push_back(std::move(*read));
        }
    }
    return sidecar;
}

auto writeSidecar(const Sidecar& sidecar) -> std::string
{
    SidecarFile file{
        .id = sidecar.id.toString(),
        .importer = sidecar.importer,
        .importerVersion = sidecar.importerVersion,
        .settings = { sidecar.settings.upAxis, sidecar.settings.handedness, sidecar.settings.scale, sidecar.settings.strictNames, sidecar.settings.srgb,
            writtenStreamed(sidecar.settings) },
    };
    for (const auto& [key, id] : sidecar.subAssets)
    {
        const auto settings = sidecar.partSettings.find(key);
        const auto sockets = sidecar.partSockets.find(key);
        const bool hasSockets = sockets != sidecar.partSockets.end() && !sockets->second.empty();
        const auto markers = sidecar.partMarkers.find(key);
        const bool hasMarkers = markers != sidecar.partMarkers.end() && !markers->second.empty();
        if (settings == sidecar.partSettings.end() && !hasSockets && !hasMarkers)
        {
            file.subAssets.emplace(key, id.toString());
            continue;
        }
        PartFile part{ .id = id.toString(), .settings = std::nullopt, .sockets = std::nullopt, .markers = std::nullopt };
        if (settings != sidecar.partSettings.end())
            part.settings = toFile(settings->second);
        if (hasSockets)
            part.sockets = sockets->second | std::views::transform([](const Socket& socket) { return toFile(socket); }) | std::ranges::to<std::vector>();
        if (hasMarkers)
            part.markers = markers->second | std::views::transform([](const ClipMarker& marker) { return toFile(marker); }) | std::ranges::to<std::vector>();
        file.subAssets.emplace(key, std::move(part));
    }

    std::string json;
    (void)glz::write<writeOptions>(file, json);
    json.push_back('\n');
    return json;
}

auto parseNativeHeader(std::string_view json) -> std::expected<NativeHeader, Error>
{
    HeaderFile file;
    if (const auto result = glz::read<readOptions>(file, json); result)
        return makeError(ErrorCode::DecodeFailed, std::format("native file header: {}", glz::format_error(result, json)));
    auto id = parseId(file.id, "id");
    if (!id)
        return std::unexpected{ std::move(id.error()) };
    if (file.type.empty())
        return makeError(ErrorCode::InvalidData, "native file header has no type");
    return NativeHeader{ std::move(file.type), *id, file.version };
}
}
