#include <doctest/doctest.h>

import std;
import aegis.assets.data;

using aegis::assets::ErrorCode;
using aegis::assets::escapeKeyName;
using aegis::assets::SubAssetKeys;

TEST_SUITE("assets::SubAssetKeys")
{
    TEST_CASE("a named part is Type slash name")
    {
        SubAssetKeys keys;
        CHECK(keys.name("Material", "HelmetMat", 0) == "Material/HelmetMat");
        CHECK(keys.warning().empty());
    }

    TEST_CASE("a primitive adds its index")
    {
        SubAssetKeys keys;
        const auto mesh = keys.name("StaticMesh", "Helmet", 0);
        REQUIRE(mesh);
        CHECK(SubAssetKeys::withIndex(*mesh, 2) == "StaticMesh/Helmet/2");
    }

    TEST_CASE("a duplicate name gets a counter and is warned of")
    {
        SubAssetKeys keys;
        CHECK(keys.name("StaticMesh", "Cube", 0) == "StaticMesh/Cube");
        CHECK(keys.name("StaticMesh", "Cube", 1) == "StaticMesh/Cube#1");
        CHECK(keys.name("StaticMesh", "Cube", 2) == "StaticMesh/Cube#2");
        CHECK(keys.warning() == "parts with a repeated name (2 static meshes such as 'Cube'); references to them follow file order until they are renamed");
    }

    TEST_CASE("the same name in another type is no duplicate")
    {
        SubAssetKeys keys;
        CHECK(keys.name("StaticMesh", "Cube", 0) == "StaticMesh/Cube");
        CHECK(keys.name("Material", "Cube", 0) == "Material/Cube");
        CHECK(keys.warning().empty());
    }

    TEST_CASE("an unnamed part is its position among its type")
    {
        SubAssetKeys keys;
        CHECK(keys.name("Texture", "", 3) == "Texture/#3");
        CHECK(keys.warning() == "parts without a name (1 texture); references to them follow file order until they are renamed");
    }

    TEST_CASE("one warning counts the bad names of every type")
    {
        SubAssetKeys keys;
        for (std::size_t i = 0; i < 25; ++i)
            CHECK(keys.name("Material", "", i));
        CHECK(keys.name("StaticMesh", "", 0));
        CHECK(keys.name(SubAssetKeys::entityType, "Lamp", 0));
        CHECK(keys.name(SubAssetKeys::entityType, "Lamp", 1));
        CHECK(keys.name("Sound", "", 0)); // A type without words of its own
        CHECK(keys.warning() == "parts without a name (25 materials, 1 static mesh, 1 Sound) and parts with a repeated name (1 entity such as 'Lamp'); "
                                "references to them follow file order until they are renamed");
    }

    TEST_CASE("separators in a name are escaped")
    {
        CHECK(escapeKeyName("a/b#c\\d") == "a\\/b\\#c\\\\d");
        SubAssetKeys keys;
        CHECK(keys.name("Material", "a/b", 0) == "Material/a\\/b");
    }

    TEST_CASE("an escaped name cannot clash with a counter suffix")
    {
        SubAssetKeys keys;
        CHECK(keys.name("Material", "Cube#1", 0) == "Material/Cube\\#1");
        CHECK(keys.name("Material", "Cube", 1) == "Material/Cube");
        CHECK(keys.name("Material", "Cube", 2) == "Material/Cube#1");
    }

    TEST_CASE("no material name produces the default material key")
    {
        SubAssetKeys keys;
        CHECK(keys.name("Material", "#default", 0) != SubAssetKeys::defaultMaterial);
        CHECK(keys.name("Material", "default", 1) != SubAssetKeys::defaultMaterial);
        CHECK(keys.name("Material", "", 2) != SubAssetKeys::defaultMaterial);
    }

    TEST_CASE("entity keys are the keys of the Entity type")
    {
        SubAssetKeys keys;
        CHECK(SubAssetKeys::isEntityKey(SubAssetKeys::rootEntity));
        CHECK(SubAssetKeys::isEntityKey(*keys.name(SubAssetKeys::entityType, "Body", 0)));
        CHECK(SubAssetKeys::isEntityKey(SubAssetKeys::withIndex("Entity/Body", 1)));
        CHECK_FALSE(SubAssetKeys::isEntityKey("Entityx/Body"));
        CHECK_FALSE(SubAssetKeys::isEntityKey("StaticMesh/Entity"));
        CHECK_FALSE(SubAssetKeys::isEntityKey(SubAssetKeys::defaultMaterial));
    }

    TEST_CASE("a key's prefix is its asset type")
    {
        CHECK(SubAssetKeys::typeOf("StaticMesh/Cube/0") == "StaticMesh");
        CHECK(SubAssetKeys::typeOf(SubAssetKeys::defaultMaterial) == "Material");
        CHECK(SubAssetKeys::typeOf("Texture/#3") == "Texture");
        CHECK(SubAssetKeys::typeOf("Texture/a\\/b") == "Texture");
    }

    TEST_CASE("no node name produces the root entity key")
    {
        SubAssetKeys keys;
        CHECK(keys.name(SubAssetKeys::entityType, "#root", 0) != SubAssetKeys::rootEntity);
        CHECK(keys.name(SubAssetKeys::entityType, "root", 1) != SubAssetKeys::rootEntity);
        CHECK(keys.name(SubAssetKeys::entityType, "", 2) != SubAssetKeys::rootEntity);
    }

    TEST_CASE("strictNames turns the warnings into errors")
    {
        SubAssetKeys keys{ true };
        CHECK(keys.name("Texture", "Wood", 0));
        const auto duplicate = keys.name("Texture", "Wood", 1);
        REQUIRE_FALSE(duplicate);
        CHECK(duplicate.error().code == ErrorCode::InvalidData);
        CHECK_FALSE(keys.name("Texture", "", 2));
    }
}
