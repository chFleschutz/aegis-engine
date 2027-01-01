module aegis.game;

import std;
import aegis.reflect;

namespace aegis
{
void GameTypes::keepError(std::string_view name, const reflect::Error& error)
{
    if (m_status) // Not every message of the registry names the type
        m_status = reflect::makeError(error.code, std::format("cannot register '{}': {}", name, error.message));
}
}
