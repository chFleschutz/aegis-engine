module aegis.physics;

import std;
import aegis.world;

namespace aegis::physics
{
auto contactsBegan(Entity entity) -> std::vector<Contact>
{
    std::vector<Contact> contacts;
    if (!entity)
        return contacts;
    auto& registry = entity.registry();
    for (const auto& event : registry.events().readCurrent<ContactBegin>())
    {
        if (event.a == entity.id())
            contacts.push_back({ .other = Entity{ registry, event.b }, .point = event.point, .normal = -event.normal });
        else if (event.b == entity.id())
            contacts.push_back({ .other = Entity{ registry, event.a }, .point = event.point, .normal = event.normal });
    }
    return contacts;
}

auto contactsEnded(Entity entity) -> std::vector<Entity>
{
    std::vector<Entity> others;
    if (!entity)
        return others;
    auto& registry = entity.registry();
    for (const auto& event : registry.events().readCurrent<ContactEnd>())
    {
        if (event.a == entity.id())
            others.emplace_back(registry, event.b);
        else if (event.b == entity.id())
            others.emplace_back(registry, event.a);
    }
    return others;
}
}
