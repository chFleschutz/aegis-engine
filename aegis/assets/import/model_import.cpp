module aegis.assets.importers;
import std;
import aegis.assets.data;
import aegis.core;

namespace aegis::assets
{
namespace
{
auto lowerExtension(const std::filesystem::path& path) -> std::string
{
    auto extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    return extension;
}
}

auto importModel(const std::filesystem::path& path, core::JobSystem* jobs) -> std::expected<ModelData, Error>
{
    if (!std::filesystem::exists(path))
        return makeError(ErrorCode::FileNotFound, std::format("Model file does not exist: '{}'", path.string()));

    // What the import logs is about the file, unless an asset's load already names its ID
    std::optional<log::SubjectScope> subject;
    if (!log::currentSubject())
        subject.emplace(log::Subject::file(path));

    const auto extension = lowerExtension(path);
    const auto addPath = [&](Error error) {
        error.message = std::format("{} ('{}')", error.message, path.string());
        return std::unexpected{ std::move(error) };
    };

    if (extension == ".gltf" || extension == ".glb")
    {
        std::ifstream file{ path, std::ios::binary };
        std::vector<std::byte> bytes(std::filesystem::file_size(path));
        if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
            return makeError(ErrorCode::DecodeFailed, std::format("Failed to read glTF '{}'", path.string()));
        auto model = importGltf(bytes, path.parent_path(), path.stem().string(), jobs);
        if (!model)
            return addPath(model.error());
        return model;
    }
    if (extension == ".obj")
    {
        std::ifstream file{ path, std::ios::binary };
        if (!file)
            return makeError(ErrorCode::FileNotFound, std::format("Failed to open OBJ '{}'", path.string()));
        auto model = importObj(file, path.stem().string());
        if (!model)
            return addPath(model.error());
        return model;
    }

    return makeError(ErrorCode::UnsupportedFormat, std::format("Unsupported model format: '{}'", path.string()));
}

auto modelImages(const std::filesystem::path& path) -> std::expected<std::vector<std::string>, Error>
{
    if (!std::filesystem::exists(path))
        return makeError(ErrorCode::FileNotFound, std::format("Model file does not exist: '{}'", path.string()));
    const auto extension = lowerExtension(path);
    if (extension == ".gltf" || extension == ".glb")
        return gltfImages(path);
    if (extension == ".obj")
        return std::vector<std::string>{};
    return makeError(ErrorCode::UnsupportedFormat, std::format("Unsupported model format: '{}'", path.string()));
}
}
