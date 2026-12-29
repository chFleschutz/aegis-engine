module aegis.serialize;
import std;
import aegis.core;

namespace aegis::serialize
{
auto writeFileAtomically(const std::filesystem::path& file, std::string_view text) -> std::expected<void, Error>
{
    if (auto written = core::writeFileAtomically(file, text); !written)
        return makeError(ErrorCode::FileFailed, std::move(written.error()));
    return {};
}
}
