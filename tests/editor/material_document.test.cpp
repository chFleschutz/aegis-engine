#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.editor.core;
import aegis.math;
import aegis.reflect;
import aegis.rhi.types;
import aegis.serialize;
import aegis.world;
import test_support;

namespace
{
using aegis::assets::AlphaMode;
using aegis::editor::editMaterial;
using aegis::editor::editMaterialModes;
using aegis::editor::EditSide;
using aegis::editor::editTitle;
using aegis::editor::EditWorld;
using aegis::editor::ErrorCode;
using aegis::editor::MaterialDocument;
using aegis::editor::MaterialDocuments;
using aegis::editor::MaterialEdit;
using aegis::editor::MaterialModeEdit;
using aegis::editor::MaterialParameterInfo;
using aegis::editor::MaterialReload;
using aegis::editor::UndoStack;
using aegis::reflect::FieldKind;
using aegis::reflect::FieldWidget;
using aegis::reflect::Node;
using aegis::reflect::Value;
using aegis::rhi::CullMode;
using aegis::world::World;

constexpr std::uint64_t brick{ 0x5b0e17d2c94af3a1 };
constexpr std::uint64_t templateId{ 0x70bd2ef0aa4b5f3c };
constexpr std::uint64_t checker{ 0x08e3f5b6a1c47d29 };

auto brickFile() -> aegis::serialize::MaterialFile
{
    auto file = aegis::serialize::parseMaterial(R"({
  "type": "Material",
  "id": "5b0e17d2c94af3a1",
  "version": 1,
  "template": "70bd2ef0aa4b5f3c",
  "parameters": { "roughness": 0.5 }
})");
    REQUIRE(file.has_value());
    return *file;
}

const MaterialParameterInfo roughness{ .name = "roughness", .kind = FieldKind::Float, .defaultValue = Value{ 1.0f } };
const MaterialParameterInfo albedo{ .name = "albedo", .kind = FieldKind::Vec3, .defaultValue = Value{ aegis::math::Float3{ 1.0f } } };
const MaterialParameterInfo albedoMap{ .name = "albedoMap", .kind = FieldKind::AssetRef, .defaultValue = Value{ std::uint64_t{ 0 } } };

auto number(double value) -> std::optional<Node>
{
    return Node::makeNumber(value);
}

// The file value of 'parameter' in 'document', as a float; none without one.
auto floatOf(const MaterialDocument& document, std::string_view parameter) -> std::optional<double>
{
    const auto* node = document.parameter(parameter);
    return node ? node->number() : std::nullopt;
}
}

TEST_SUITE("editor::MaterialDocument")
{
    TEST_CASE("sets, changes and removes a parameter")
    {
        MaterialDocument document{ brick, "materials/brick.material", brickFile() };
        CHECK(document.fileName() == "brick.material");
        CHECK(floatOf(document, "roughness") == 0.5);
        CHECK_FALSE(document.dirty());

        CHECK(document.setParameter("metallic", number(1.0)));
        CHECK(document.setParameter("roughness", number(0.25)));
        CHECK_FALSE(document.setParameter("roughness", number(0.25)));
        CHECK(floatOf(document, "metallic") == 1.0);
        CHECK(floatOf(document, "roughness") == 0.25);
        CHECK(document.dirty());

        CHECK(document.setParameter("metallic", std::nullopt));
        CHECK_FALSE(document.setParameter("metallic", std::nullopt));
        CHECK_FALSE(document.parameter("metallic"));
    }

    TEST_CASE("is clean again when its edits are undone by hand, saved or reverted")
    {
        MaterialDocument document{ brick, "brick.material", brickFile() };
        document.setParameter("roughness", number(0.25));
        document.setParameter("roughness", number(0.5));
        CHECK_FALSE(document.dirty());

        document.setParameter("roughness", number(0.25));
        document.markSaved();
        CHECK_FALSE(document.dirty());

        document.setParameter("metallic", number(1.0));
        CHECK(document.revert());
        CHECK_FALSE(document.revert());
        CHECK_FALSE(document.parameter("metallic"));
        CHECK(floatOf(document, "roughness") == 0.25);
    }

    TEST_CASE("reads a file changed on disk again and keeps unsaved edits of the same template")
    {
        MaterialDocument document{ brick, "brick.material", brickFile() };
        auto onDisk = brickFile();
        onDisk.alphaMode = AlphaMode::Mask;
        CHECK(document.reload(onDisk) == MaterialReload::Read);
        CHECK(document.file().alphaMode == AlphaMode::Mask);
        CHECK_FALSE(document.dirty());

        document.setParameter("roughness", number(0.25));
        onDisk.alphaMode = AlphaMode::Blend;
        CHECK(document.reload(onDisk) == MaterialReload::EditsKept);
        CHECK(floatOf(document, "roughness") == 0.25);
        CHECK(document.file().alphaMode == AlphaMode::Mask);
        CHECK(document.dirty());
    }

    TEST_CASE("compares numbers by value")
    {
        MaterialDocument document{ brick, "brick.material", brickFile() };
        CHECK_FALSE(document.setParameter("roughness", Node::makeNumber(std::string{ "0.50" })));
        CHECK(aegis::editor::sameParameter(Node::makeNumber(std::string{ "1.0" }), number(1.0)));
        CHECK_FALSE(aegis::editor::sameParameter(number(1.0), Node::makeString("1")));
        CHECK_FALSE(aegis::editor::sameParameter(number(1.0), std::nullopt));

        document.setParameter("roughness", number(0.25));
        document.setParameter("roughness", Node::makeNumber(std::string{ "0.500" }));
        CHECK_FALSE(document.dirty());
    }

    TEST_CASE("writes the parameters it was given sorted and keeps the file's header")
    {
        MaterialDocument document{ brick, "brick.material", brickFile() };
        document.setParameter("albedoMap", Node::makeString("08e3f5b6a1c47d29"));
        const auto written = aegis::serialize::parseMaterial(aegis::serialize::writeMaterial(document.file()).value());
        REQUIRE(written.has_value());
        CHECK(written->id == brick);
        CHECK(written->templateId == templateId);
        REQUIRE(written->parameters.items.size() == 2);
        CHECK(written->parameters.items[0].key == "albedoMap");
        CHECK(written->parameters.items[1].key == "roughness");
    }
}

TEST_SUITE("editor::MaterialDocument modes")
{
    TEST_CASE("sets the alpha and cull mode and is dirty until they are back or saved")
    {
        MaterialDocument document{ brick, "brick.material", brickFile() };
        CHECK(document.file().alphaMode == AlphaMode::Opaque);
        CHECK(document.file().cullMode == CullMode::Back);
        CHECK_FALSE(document.setModes(AlphaMode::Opaque, CullMode::Back));

        CHECK(document.setModes(AlphaMode::Mask, CullMode::Back));
        CHECK(document.dirty());
        CHECK(document.setModes(AlphaMode::Opaque, CullMode::Back));
        CHECK_FALSE(document.dirty());

        CHECK(document.setModes(AlphaMode::Mask, CullMode::None));
        document.markSaved();
        CHECK_FALSE(document.dirty());
        document.setModes(AlphaMode::Blend, CullMode::Front);
        CHECK(document.revert());
        CHECK(document.file().alphaMode == AlphaMode::Mask);
        CHECK(document.file().cullMode == CullMode::None);
    }

    TEST_CASE("writes the modes it was given and reads them back")
    {
        MaterialDocument document{ brick, "brick.material", brickFile() };
        document.setModes(AlphaMode::Mask, CullMode::None);
        const std::string text = aegis::serialize::writeMaterial(document.file()).value();
        CHECK(text.find(R"("alphaMode": "mask")") != std::string::npos);
        CHECK(text.find(R"("cullMode": "none")") != std::string::npos);
        const auto written = aegis::serialize::parseMaterial(text);
        REQUIRE(written.has_value());
        CHECK(written->alphaMode == AlphaMode::Mask);
        CHECK(written->cullMode == CullMode::None);
    }
}

TEST_SUITE("editor::MaterialDocuments")
{
    TEST_CASE("a moved file's document has the new name and keeps its edits")
    {
        MaterialDocuments documents;
        documents.open(brick, "materials/brick.material", brickFile()).setParameter("roughness", number(0.1));
        documents.open(checker, "other.material", brickFile());
        const auto all = documents.all();
        REQUIRE(all.size() == 2);
        auto& moved = *documents.find(brick);
        CHECK(std::ranges::contains(all, &moved));

        moved.setPath("walls/clinker.material");
        CHECK(moved.path() == "walls/clinker.material");
        CHECK(moved.fileName() == "clinker.material");
        CHECK(documents.unsaved() == std::vector{ &moved });
        CHECK(floatOf(moved, "roughness") == 0.1);
        CHECK(documents.find(checker)->path() == "other.material");
    }

    TEST_CASE("a material document holds its loaded material while no scene does")
    {
        using aegis::assets::Material;
        MaterialDocuments documents;
        std::weak_ptr<Material> loaded;
        {
            const auto scene = aegis::assets::AssetRef<Material>::ready(aegis::assets::AssetId{ brick },
                Material::create(std::make_shared<const aegis::assets::MaterialTemplate>()));
            loaded = scene.shared();
            documents.open(brick, "brick.material", brickFile()).keepLoaded(scene);
        }
        CHECK_FALSE(loaded.expired());
    }

    TEST_CASE("keeps a file's edits when it is opened again")
    {
        MaterialDocuments documents;
        documents.open(brick, "brick.material", brickFile()).setParameter("roughness", number(0.1));
        auto& again = documents.open(brick, "brick.material", brickFile());
        CHECK(floatOf(again, "roughness") == 0.1);
        CHECK(documents.find(brick) == &again);
        CHECK_FALSE(documents.find(checker));
    }

    TEST_CASE("lists and reverts the files with unsaved changes")
    {
        MaterialDocuments documents;
        documents.open(brick, "brick.material", brickFile()).setParameter("roughness", number(0.1));
        documents.open(checker, "other.material", brickFile());
        CHECK(documents.dirty());
        REQUIRE(documents.unsaved().size() == 1);
        CHECK(documents.unsaved().front()->asset() == brick);

        CHECK(documents.revert() == std::vector<std::uint64_t>{ brick });
        CHECK_FALSE(documents.dirty());
        CHECK(floatOf(*documents.find(brick), "roughness") == 0.5);
    }
}

TEST_SUITE("editor::materialType")
{
    TEST_CASE("shows the file's value, or the default without one")
    {
        MaterialDocument document{ brick, "brick.material", brickFile() };
        CHECK(aegis::editor::parameterValue(document, roughness) == Value{ 0.5f });
        CHECK(aegis::editor::parameterValue(document, albedo) == Value{ aegis::math::Float3{ 1.0f } });
        CHECK(aegis::editor::parameterValue(document, albedoMap) == Value{ std::uint64_t{ 0 } });

        const std::array parameters{ roughness, albedo, albedoMap };
        const auto type = aegis::editor::materialType(parameters);
        REQUIRE(type.fields.size() == 3);
        CHECK(type.fields[0].getter(&document) == Value{ 0.5f });
        CHECK(type.fields[0].meta.step == 0.01);
        CHECK(type.fields[1].meta.widget == FieldWidget::Color);
        CHECK(type.fields[2].kind == FieldKind::AssetRef);
        CHECK(type.fields[2].assetType == "Texture");
    }

    TEST_CASE("limits a number to its template's range")
    {
        auto ranged = roughness;
        ranged.min = 0.0;
        ranged.max = 1.0;
        const std::array parameters{ ranged, roughness, albedoMap };
        const auto type = aegis::editor::materialType(parameters);
        REQUIRE(type.fields.size() == 3);
        CHECK(type.fields[0].meta.min == 0.0);
        CHECK(type.fields[0].meta.max == 1.0);
        CHECK_FALSE(type.fields[1].meta.min.has_value());
        CHECK_FALSE(type.fields[1].meta.max.has_value());
        CHECK_FALSE(type.fields[2].meta.min.has_value());
    }

    TEST_CASE("writes a texture of None as no value")
    {
        const auto none = aegis::editor::parameterNode(albedoMap, Value{ std::uint64_t{ 0 } });
        REQUIRE(none.has_value());
        CHECK_FALSE(none->has_value());

        const auto texture = aegis::editor::parameterNode(albedoMap, Value{ checker });
        REQUIRE(texture.has_value());
        REQUIRE(texture->has_value());
        CHECK((*texture)->text == "08e3f5b6a1c47d29");

        CHECK_FALSE(aegis::editor::parameterNode(roughness, Value{ std::string{ "rough" } }).has_value());
    }
}

TEST_SUITE("editor::newMaterialPath")
{
    TEST_CASE("numbers the name while it is taken")
    {
        std::set<std::string, std::less<>> taken;
        const auto isTaken = [&taken](std::string_view path) { return taken.contains(path); };
        CHECK(aegis::editor::newMaterialPath("", isTaken) == "New Material.material");
        CHECK(aegis::editor::newMaterialPath("materials/stone", isTaken) == "materials/stone/New Material.material");
        taken = { "materials/New Material.material", "materials/New Material 2.material" };
        CHECK(aegis::editor::newMaterialPath("materials", isTaken) == "materials/New Material 3.material");
    }
}

TEST_SUITE("editor::editMaterial")
{
    TEST_CASE("records a parameter edit that undo and redo write to the file and the loaded material")
    {
        World world;
        aegis::reflect::TypeRegistry types;
        MaterialDocuments documents;
        documents.open(brick, "brick.material", brickFile());
        int applied = 0;
        const EditWorld edits{
            .types = types,
            .registry = world.registry(),
            .materials = &documents,
            .applyMaterial = [&applied](const MaterialDocument&) -> std::expected<void, aegis::editor::Error> { ++applied; return {}; },
        };
        UndoStack history;

        REQUIRE(editMaterial(edits, history, brick, "roughness", number(0.3), true).has_value());
        REQUIRE(editMaterial(edits, history, brick, "roughness", number(0.2), true).has_value());
        history.seal();
        REQUIRE(editMaterial(edits, history, brick, "metallic", number(1.0)).has_value());
        CHECK(applied == 3);
        CHECK(floatOf(*documents.find(brick), "roughness") == 0.2);

        // The drag is one entry; undoing the metallic edit removes it from the file again
        REQUIRE(aegis::editor::applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK_FALSE(documents.find(brick)->parameter("metallic"));
        const auto drag = history.undo();
        REQUIRE(drag.size() == 1);
        REQUIRE(aegis::editor::applyEdits(edits, drag, EditSide::Old).empty());
        CHECK(floatOf(*documents.find(brick), "roughness") == 0.5);
        CHECK_FALSE(documents.dirty());
        REQUIRE(aegis::editor::applyEdits(edits, history.redo(), EditSide::New).empty());
        CHECK(floatOf(*documents.find(brick), "roughness") == 0.2);
        CHECK(applied == 6);
    }

    TEST_CASE("leaves the file as it was when the loaded material refuses the value")
    {
        World world;
        aegis::reflect::TypeRegistry types;
        MaterialDocuments documents;
        documents.open(brick, "brick.material", brickFile());
        const EditWorld edits{
            .types = types,
            .registry = world.registry(),
            .materials = &documents,
            .applyMaterial = [](const MaterialDocument&) -> std::expected<void, aegis::editor::Error> { return aegis::editor::makeAssetError("no", "refused"); },
        };
        UndoStack history;
        CHECK_FALSE(editMaterial(edits, history, brick, "roughness", number(0.3)).has_value());
        CHECK(floatOf(*documents.find(brick), "roughness") == 0.5);
        CHECK_FALSE(history.canUndo());
    }

    TEST_CASE("undo and redo keep their value and the entries before it while the loaded material refuses it")
    {
        // As the asset library, once the material's file is gone
        World world;
        aegis::reflect::TypeRegistry types;
        MaterialDocuments documents;
        auto& document = documents.open(brick, "brick.material", brickFile());
        bool gone = false;
        const EditWorld edits{
            .types = types,
            .registry = world.registry(),
            .materials = &documents,
            .applyMaterial = [&gone](const MaterialDocument&) -> std::expected<void, aegis::editor::Error> {
                if (gone)
                    return aegis::editor::makeAssetError("no asset has the ID", "cannot show the edit");
                return {};
            },
        };
        UndoStack history;
        REQUIRE(editMaterial(edits, history, brick, "roughness", number(0.3)).has_value());
        REQUIRE(editMaterialModes(edits, history, brick, AlphaMode::Mask, CullMode::None).has_value());
        gone = true;

        const test_support::LogCapture log;
        CHECK(aegis::editor::applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(document.file().alphaMode == AlphaMode::Opaque);
        CHECK(document.file().cullMode == CullMode::Back);
        CHECK(floatOf(document, "roughness") == 0.3);
        CHECK(log.count("no asset has the ID") == 1);
        CHECK(aegis::editor::applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(floatOf(document, "roughness") == 0.5);
        CHECK_FALSE(document.dirty());
        CHECK(aegis::editor::applyEdits(edits, history.redo(), EditSide::New).empty());
        CHECK(floatOf(document, "roughness") == 0.3);
        CHECK(log.count("no asset has the ID") == 3);

        // An edit made now is refused
        CHECK_FALSE(editMaterial(edits, history, brick, "roughness", number(0.1)).has_value());
        CHECK(floatOf(document, "roughness") == 0.3);
    }

    TEST_CASE("undo and redo step over an edit while the file names another template")
    {
        World world;
        aegis::reflect::TypeRegistry types;
        MaterialDocuments documents;
        auto& document = documents.open(brick, "brick.material", brickFile());
        int applied = 0;
        const EditWorld edits{
            .types = types,
            .registry = world.registry(),
            .materials = &documents,
            .applyMaterial = [&applied](const MaterialDocument&) -> std::expected<void, aegis::editor::Error> { ++applied; return {}; },
        };
        UndoStack history;
        REQUIRE(editMaterial(edits, history, brick, "roughness", number(0.3)).has_value());
        REQUIRE(editMaterialModes(edits, history, brick, AlphaMode::Mask, CullMode::None).has_value());
        REQUIRE(applied == 2);

        auto other = brickFile();
        other.templateId = templateId + 1;
        other.parameters.items.clear();
        other.alphaMode = AlphaMode::Additive;
        document.reload(other);
        for (int i = 0; i < 2; ++i)
            CHECK(aegis::editor::applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK_FALSE(document.dirty());
        for (int i = 0; i < 2; ++i)
            CHECK(aegis::editor::applyEdits(edits, history.redo(), EditSide::New).empty());
        CHECK_FALSE(document.dirty());
        CHECK(applied == 2);

        // Back on its template, the edits apply again
        document.reload(brickFile());
        for (int i = 0; i < 2; ++i)
            REQUIRE(aegis::editor::applyEdits(edits, history.undo(), EditSide::Old).empty());
        for (int i = 0; i < 2; ++i)
            REQUIRE(aegis::editor::applyEdits(edits, history.redo(), EditSide::New).empty());
        CHECK(floatOf(document, "roughness") == 0.3);
        CHECK(document.file().alphaMode == AlphaMode::Mask);
    }

    TEST_CASE("unsaved edits give way to a file that names another template, which edits, undo and Save then work on")
    {
        World world;
        aegis::reflect::TypeRegistry types;
        MaterialDocuments documents;
        auto& document = documents.open(brick, "brick.material", brickFile());
        // As the asset library: the loaded material has the template of the file on disk and takes no other
        std::uint64_t loadedTemplate = templateId;
        const EditWorld edits{
            .types = types,
            .registry = world.registry(),
            .materials = &documents,
            .applyMaterial = [&loadedTemplate](const MaterialDocument& edited) -> std::expected<void, aegis::editor::Error> {
                if (edited.file().templateId != loadedTemplate)
                    return aegis::editor::makeAssetError("its template cannot change", "refused");
                return {};
            },
        };
        UndoStack history;
        REQUIRE(editMaterial(edits, history, brick, "roughness", number(0.3)).has_value());
        REQUIRE(editMaterialModes(edits, history, brick, AlphaMode::Mask, CullMode::None).has_value());
        REQUIRE(document.dirty());

        auto other = brickFile();
        other.templateId = templateId + 1;
        other.parameters.items.clear();
        other.alphaMode = AlphaMode::Additive;
        loadedTemplate = other.templateId;
        CHECK(document.reload(other) == MaterialReload::EditsDropped);

        // Nothing is left for Save to write over the change, nor for Don't Save to revert to
        CHECK(document.file().templateId == other.templateId);
        CHECK_FALSE(document.parameter("roughness"));
        CHECK(document.file().alphaMode == AlphaMode::Additive);
        CHECK(documents.unsaved().empty());
        CHECK(documents.revert().empty());

        REQUIRE(editMaterial(edits, history, brick, "intensity", number(8.0)).has_value());
        CHECK(floatOf(document, "intensity") == 8.0);
        const auto written = aegis::serialize::parseMaterial(aegis::serialize::writeMaterial(document.file()).value());
        REQUIRE(written.has_value());
        CHECK(written->templateId == other.templateId);

        // Undo takes back the new edit, then steps over the two made for the template before
        for (int i = 0; i < 3; ++i)
            CHECK(aegis::editor::applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK_FALSE(history.canUndo());
        CHECK_FALSE(document.dirty());
        CHECK(document.file().alphaMode == AlphaMode::Additive);
    }

    TEST_CASE("refuses a material that is not open")
    {
        World world;
        aegis::reflect::TypeRegistry types;
        const EditWorld edits{ .types = types, .registry = world.registry() };
        UndoStack history;
        const auto edited = editMaterial(edits, history, brick, "roughness", number(0.3));
        REQUIRE_FALSE(edited.has_value());
        CHECK(edited.error().code == ErrorCode::MissingMaterial);
    }

    TEST_CASE("records a mode edit that undo and redo write to the file and the loaded material")
    {
        World world;
        aegis::reflect::TypeRegistry types;
        MaterialDocuments documents;
        documents.open(brick, "brick.material", brickFile());
        int applied = 0;
        const EditWorld edits{
            .types = types,
            .registry = world.registry(),
            .materials = &documents,
            .applyMaterial = [&applied](const MaterialDocument&) -> std::expected<void, aegis::editor::Error> { ++applied; return {}; },
        };
        UndoStack history;
        const auto& file = documents.find(brick)->file();

        REQUIRE(editMaterialModes(edits, history, brick, AlphaMode::Mask, CullMode::Back).has_value());
        REQUIRE(editMaterialModes(edits, history, brick, AlphaMode::Mask, CullMode::None).has_value());
        REQUIRE(editMaterialModes(edits, history, brick, AlphaMode::Mask, CullMode::None).has_value()); // Changes nothing
        CHECK(applied == 2);
        CHECK(file.alphaMode == AlphaMode::Mask);
        CHECK(file.cullMode == CullMode::None);

        REQUIRE(aegis::editor::applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(file.alphaMode == AlphaMode::Mask);
        CHECK(file.cullMode == CullMode::Back);
        REQUIRE(aegis::editor::applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(file.alphaMode == AlphaMode::Opaque);
        CHECK_FALSE(history.canUndo());
        CHECK_FALSE(documents.dirty());
        REQUIRE(aegis::editor::applyEdits(edits, history.redo(), EditSide::New).empty());
        CHECK(file.alphaMode == AlphaMode::Mask);
        CHECK(applied == 5);
    }

    TEST_CASE("leaves the modes as they were when the loaded material refuses them")
    {
        World world;
        aegis::reflect::TypeRegistry types;
        MaterialDocuments documents;
        documents.open(brick, "brick.material", brickFile());
        const EditWorld edits{
            .types = types,
            .registry = world.registry(),
            .materials = &documents,
            .applyMaterial = [](const MaterialDocument&) -> std::expected<void, aegis::editor::Error> { return aegis::editor::makeAssetError("no", "refused"); },
        };
        UndoStack history;
        CHECK_FALSE(editMaterialModes(edits, history, brick, AlphaMode::Blend, CullMode::None).has_value());
        CHECK(documents.find(brick)->file().alphaMode == AlphaMode::Opaque);
        CHECK(documents.find(brick)->file().cullMode == CullMode::Back);
        CHECK_FALSE(history.canUndo());
    }

    TEST_CASE("names a mode edit by the mode and the file")
    {
        World world;
        CHECK(editTitle(MaterialModeEdit{ .material = brick, .file = "brick.material", .newAlphaMode = AlphaMode::Mask }, world.registry()) == "Edit alpha mode 'brick.material'");
        CHECK(editTitle(MaterialModeEdit{ .material = brick, .file = "brick.material", .newCullMode = CullMode::None }, world.registry()) == "Edit cull mode 'brick.material'");
    }

    TEST_CASE("names an edit or reset by the parameter and the file")
    {
        World world;
        CHECK(editTitle(MaterialEdit{ .material = brick, .file = "brick.material", .parameter = "roughness", .newValue = number(0.3) }, world.registry()) == "Edit roughness 'brick.material'");
        CHECK(editTitle(MaterialEdit{ .material = brick, .file = "brick.material", .parameter = "roughness", .oldValue = number(0.3) }, world.registry()) == "Reset roughness 'brick.material'");
    }
}
