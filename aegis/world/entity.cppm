module;

// Only the ECS headers: entt.hpp pulls in entt::meta, which crashes clang -O3 against libstdc++
#include <entt/entity/entity.hpp>
#include <entt/entity/registry.hpp>
#include <entt/entity/view.hpp>

export module aegis.world:entity;

export namespace entt
{
using entt::basic_view;
using entt::entity;
using entt::exclude;
using entt::exclude_t;
using entt::registry;
using entt::view;

using entt::operator==;
using entt::operator!=;

namespace internal
{
using entt::internal::operator==;
using entt::internal::operator!=;
}
}

export namespace aegis::world
{
/// @brief The bare ID of an object in a scene, meant to be passed by value: what the engine's own code holds beside the
///        registry. aegis::Entity is the one that knows its world, which games use.
class Entity
{
public:
    Entity() = default;
    explicit Entity(entt::entity entityHandle) :
        m_id{ entityHandle }
    {
    }

    // No operator!=: a declared one keeps C++20 from reversing the ==, which aegis::Entity needs
    auto operator==(const Entity&) const -> bool = default;

    explicit operator bool() const { return m_id != entt::null; }

    [[nodiscard]] auto id() const -> entt::entity { return m_id; }

private:
    entt::entity m_id{ entt::null };
};
}
