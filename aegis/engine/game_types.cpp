module aegis.game;

import std;
import aegis.reflect;

namespace aegis
{
void GameTypes::check(std::expected<void, reflect::Error> result)
{
    if (m_status && !result)
        m_status = std::move(result);
}

void GameTypes::keepError(std::string_view name, const reflect::Error& error)
{
    // Not every message of the registry names the type
    check(reflect::makeError(error.code, std::format("cannot register '{}': {}", name, error.message)));
}
}
