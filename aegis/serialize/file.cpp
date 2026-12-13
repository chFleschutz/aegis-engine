module aegis.serialize;
import std;

namespace aegis::serialize
{
namespace
{
// `.<name>.tmp` next to 'file'.
auto tempFile(const std::filesystem::path& file) -> std::filesystem::path
{
    std::filesystem::path name{ "." };
    name += file.filename();
    name += ".tmp";
    return file.parent_path() / name;
}
}

auto writeFileAtomically(const std::filesystem::path& file, std::string_view text) -> std::expected<void, Error>
{
    const auto temp = tempFile(file);
    std::error_code ignored;
    std::ofstream stream{ temp, std::ios::binary | std::ios::trunc };
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
    stream.close();
    if (!stream)
    {
        std::filesystem::remove(temp, ignored);
        return makeError(ErrorCode::FileFailed, std::format("cannot write '{}'", temp.string()));
    }
    // Replaces 'file' on both platforms (MoveFileEx's MOVEFILE_REPLACE_EXISTING on Windows)
    std::error_code error;
    std::filesystem::rename(temp, file, error);
    if (error)
    {
        std::filesystem::remove(temp, ignored);
        return makeError(ErrorCode::FileFailed, std::format("cannot replace '{}': {}", file.string(), error.message()));
    }
    return {};
}
}
