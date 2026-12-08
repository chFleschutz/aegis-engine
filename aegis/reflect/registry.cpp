module aegis.reflect;
import std;

namespace aegis::reflect
{
namespace
{
// A migration from the type's version or later, or a gap in the run of its migrations up to version - 1
auto migrationProblem(const TypeInfo& type) -> std::expected<void, Error>
{
    if (type.migrations.empty())
        return {};
    const std::uint32_t highest = type.migrations.rbegin()->first;
    if (highest >= type.version)
    {
        return makeError(ErrorCode::InvalidVersion,
            std::format("type '{}' is at version {}: no migration from version {}", type.name, type.version, highest));
    }
    // A type may drop its oldest versions, so the run starts at its lowest migration
    for (std::uint32_t from = type.migrations.begin()->first; from < type.version; ++from)
    {
        if (!type.migrations.contains(from))
        {
            return makeError(ErrorCode::InvalidVersion,
                std::format("type '{}' is at version {} but has no migration from version {}", type.name, type.version, from));
        }
    }
    return {};
}
}

auto TypeRegistry::validate() const -> std::expected<void, Error>
{
    for (const TypeInfo* type : m_ordered)
    {
        if (auto error = m_builderErrors.find(type); error != m_builderErrors.end())
            return std::unexpected{ error->second };
        if (auto migrations = migrationProblem(*type); !migrations)
            return migrations;
    }
    return {};
}
}
