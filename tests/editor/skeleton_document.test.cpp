#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.editor.core;
import aegis.math;
import aegis.reflect;
import aegis.world;
import test_support;

namespace
{
using aegis::assets::Socket;
using aegis::editor::addSocket;
using aegis::editor::applyEdits;
using aegis::editor::checkSocketName;
using aegis::editor::EditSide;
using aegis::editor::editTitle;
using aegis::editor::EditWorld;
using aegis::editor::ErrorCode;
using aegis::editor::newSocketName;
using aegis::editor::removeSocket;
using aegis::editor::renameSocket;
using aegis::editor::setSocketJoint;
using aegis::editor::setSocketOffset;
using aegis::editor::SkeletonDocument;
using aegis::editor::SkeletonDocuments;
using aegis::editor::SocketChange;
using aegis::editor::SocketEdit;
using aegis::editor::UndoStack;
using aegis::math::Float3;
using aegis::math::Quat;
using aegis::world::World;

constexpr std::uint64_t rig{ 0x35e129819b99264f };
constexpr std::uint64_t fox{ 0x6266418f409a3a1d };

auto hat() -> Socket
{
    return { .name = "Hat", .joint = "b_Head_05", .translation = { 3.0f, 13.0f, 0.0f }, .rotation = Quat::fromXyzw(-0.70710677f, 0.0f, 0.0f, 0.70710677f), .scale = Float3{ 28.0f } };
}

auto document() -> SkeletonDocument
{
    return SkeletonDocument{ rig, fox, "models/fox/Fox.gltf", "Skeleton/#0", { hat() } };
}

// The sockets' names, in order.
auto names(const SkeletonDocument& document) -> std::vector<std::string>
{
    std::vector<std::string> result;
    for (const auto& socket : document.sockets())
        result.push_back(socket.name);
    return result;
}

// A skeleton's sidecar in the written form (assets::writeSidecar's), as the samples' Fox.gltf.meta.
constexpr std::string_view foxSidecar{ R"({
  "id": "6266418f409a3a1d",
  "importer": "model",
  "importerVersion": 1,
  "settings": {
    "upAxis": "Y",
    "handedness": "Right",
    "scale": 1,
    "strictNames": false
  },
  "subAssets": {
    "Skeleton/#0": {
      "id": "35e129819b99264f",
      "sockets": [
        {
          "name": "Hat",
          "joint": "b_Head_05",
          "translation": [3, 13, 0],
          "rotation": [-0.70710677, 0, 0, 0.70710677],
          "scale": [28, 28, 28]
        }
      ]
    },
    "StaticMesh/fox1/0": "1d1f535706f76af1"
  }
}
)" };

// An edit world of the skeletons 'documents', with no world edit, counting how often the loaded skeleton is shown.
struct Edits
{
    World world;
    aegis::reflect::TypeRegistry types;
    SkeletonDocuments documents;
    int applied{ 0 };
    std::vector<Socket> shown; // The sockets the loaded skeleton was given last
    bool refuse{ false };

    [[nodiscard]] auto edits() -> EditWorld
    {
        return EditWorld{
            .types = types,
            .registry = world.registry(),
            .skeletons = &documents,
            .applySockets = [this](const SkeletonDocument& document) -> std::expected<void, aegis::editor::Error> {
                if (refuse)
                    return aegis::editor::makeAssetError("no", "refused");
                ++applied;
                shown = document.sockets();
                return {};
            },
        };
    }
};
}

TEST_SUITE("editor::SkeletonDocument")
{
    TEST_CASE("names its model file and the sidecar Save writes")
    {
        const auto skeleton = document();
        CHECK(skeleton.fileName() == "Fox.gltf");
        CHECK(skeleton.sidecarName() == "Fox.gltf.meta");
        CHECK(skeleton.socket("Hat") != nullptr);
        CHECK(skeleton.socket("Grip") == nullptr);
        CHECK(skeleton.editable());
    }

    TEST_CASE("a moved model's document names the new file and sidecar, and keeps its key and edits")
    {
        auto skeleton = document();
        skeleton.setSockets({});
        skeleton.setPath("animals/Wolf.gltf");
        CHECK(skeleton.path() == "animals/Wolf.gltf");
        CHECK(skeleton.fileName() == "Wolf.gltf");
        CHECK(skeleton.sidecarName() == "Wolf.gltf.meta");
        CHECK(skeleton.key() == "Skeleton/#0");
        CHECK(skeleton.dirty());
    }

    TEST_CASE("is dirty until its sockets are back, saved or reverted")
    {
        auto skeleton = document();
        CHECK_FALSE(skeleton.dirty());
        auto moved = hat();
        moved.translation = { 3.0f, 14.0f, 0.0f };
        CHECK(skeleton.setSockets({ moved }));
        CHECK_FALSE(skeleton.setSockets({ moved }));
        CHECK(skeleton.dirty());
        CHECK(skeleton.setSockets({ hat() }));
        CHECK_FALSE(skeleton.dirty());

        skeleton.setSockets({ moved });
        CHECK(skeleton.revert());
        CHECK(skeleton.sockets().front() == hat());
        CHECK_FALSE(skeleton.revert());

        skeleton.setSockets({ moved });
        skeleton.markSaved();
        CHECK_FALSE(skeleton.dirty());
        CHECK_FALSE(skeleton.revert());
        CHECK(skeleton.sockets().front() == moved);
    }

    TEST_CASE("a reload from disk replaces sockets with no unsaved edits, and keeps unsaved edits over the new saved ones")
    {
        auto onDisk = hat();
        onDisk.joint = "b_Neck_04";

        auto clean = document();
        CHECK_FALSE(clean.reload({ onDisk }));
        CHECK(clean.sockets().front() == onDisk);
        CHECK_FALSE(clean.dirty());

        auto edited = document();
        auto moved = hat();
        moved.translation = { 0.0f, 20.0f, 0.0f };
        edited.setSockets({ moved });
        CHECK(edited.reload({ onDisk }));
        CHECK(edited.sockets().front() == moved); // Save writes them over the change
        CHECK(edited.dirty());
        CHECK(edited.revert()); // Don't Save gives the file's
        CHECK(edited.sockets().front() == onDisk);
    }

    TEST_CASE("a skeleton a reimport removed drops its unsaved edits, is read-only and comes back with a reload")
    {
        auto skeleton = document();
        skeleton.setSockets({});
        CHECK(skeleton.markRemoved());
        CHECK(skeleton.removed());
        CHECK_FALSE(skeleton.editable());
        CHECK_FALSE(skeleton.dirty());
        CHECK(skeleton.sockets().size() == 1);
        CHECK_FALSE(skeleton.markRemoved());

        CHECK_FALSE(skeleton.reload({}));
        CHECK_FALSE(skeleton.removed());
        CHECK(skeleton.sockets().empty());
    }

    TEST_CASE("a read-only reason makes it read-only")
    {
        auto skeleton = document();
        skeleton.setReadOnlyReason("Engine content is read-only");
        CHECK_FALSE(skeleton.editable());
        skeleton.setReadOnlyReason({});
        CHECK(skeleton.editable());
    }

    TEST_CASE("a save gives the bytes the sidecar writes, with the part's sockets changed and the rest kept")
    {
        auto sidecar = aegis::assets::parseSidecar(foxSidecar);
        REQUIRE(sidecar.has_value());
        REQUIRE(aegis::assets::writeSidecar(*sidecar) == foxSidecar); // The written form

        auto skeleton = document();
        auto moved = hat();
        moved.translation = { 3.0f, 14.5f, 0.0f };
        skeleton.setSockets({ moved, Socket{ .name = "Grip", .joint = "b_Tail01_012" } });
        skeleton.writeTo(*sidecar);
        CHECK(aegis::assets::writeSidecar(*sidecar) == R"({
  "id": "6266418f409a3a1d",
  "importer": "model",
  "importerVersion": 1,
  "settings": {
    "upAxis": "Y",
    "handedness": "Right",
    "scale": 1,
    "strictNames": false
  },
  "subAssets": {
    "Skeleton/#0": {
      "id": "35e129819b99264f",
      "sockets": [
        {
          "name": "Hat",
          "joint": "b_Head_05",
          "translation": [3, 14.5, 0],
          "rotation": [-0.70710677, 0, 0, 0.70710677],
          "scale": [28, 28, 28]
        },
        {
          "name": "Grip",
          "joint": "b_Tail01_012"
        }
      ]
    },
    "StaticMesh/fox1/0": "1d1f535706f76af1"
  }
}
)");

        // Without sockets the part's entry is its ID again
        skeleton.setSockets({});
        skeleton.writeTo(*sidecar);
        CHECK(aegis::assets::writeSidecar(*sidecar).contains(R"("Skeleton/#0": "35e129819b99264f")"));
    }
}

TEST_SUITE("editor::SkeletonDocuments")
{
    TEST_CASE("keeps a skeleton's edits when it is opened again, and lists and reverts the unsaved ones")
    {
        SkeletonDocuments documents;
        auto& opened = documents.open(rig, fox, "models/fox/Fox.gltf", "Skeleton/#0", { hat() });
        documents.open(0x1234, fox, "models/fox/Fox.gltf", "Skeleton/#1", {});
        opened.setSockets({});
        CHECK(documents.open(rig, fox, "models/fox/Fox.gltf", "Skeleton/#0", { hat() }).sockets().empty());
        CHECK(documents.dirty());
        CHECK(documents.all().size() == 2);
        REQUIRE(documents.unsaved().size() == 1);
        CHECK(documents.unsaved().front()->asset() == rig);

        CHECK(documents.revert() == std::vector<std::uint64_t>{ rig });
        CHECK_FALSE(documents.dirty());
        CHECK(documents.find(rig)->sockets().size() == 1);
        CHECK(documents.find(0x9999) == nullptr);
    }

    TEST_CASE("a skeleton document holds its loaded skeleton while no window does")
    {
        using aegis::assets::Skeleton;
        SkeletonDocuments documents;
        std::weak_ptr<Skeleton> loaded;
        {
            const auto window = aegis::assets::AssetRef<Skeleton>::ready(aegis::assets::AssetId{ rig }, std::make_shared<Skeleton>());
            loaded = window.shared();
            documents.open(rig, fox, "models/fox/Fox.gltf", "Skeleton/#0", { hat() }).keepLoaded(window);
        }
        CHECK_FALSE(loaded.expired());
    }
}

TEST_SUITE("editor::socketOffsetType")
{
    TEST_CASE("a socket's default offset has the scale 1")
    {
        const auto type = aegis::editor::socketOffsetType();
        const auto instance = type.create();
        REQUIRE(instance);
        const auto scale = std::ranges::find(type.fields, std::string{ "scale" }, &aegis::reflect::FieldInfo::name);
        REQUIRE(scale != type.fields.end());
        CHECK(std::get<Float3>(scale->getter(instance->get())) == Float3{ 1.0f });
    }
}

TEST_SUITE("editor::socket names")
{
    TEST_CASE("a name must not be empty or another socket's")
    {
        const std::vector<Socket> sockets{ hat(), Socket{ .name = "Grip", .joint = "root" } };
        CHECK(checkSocketName(sockets, "Back"));
        CHECK(checkSocketName(sockets, "Hat", 0)); // Its own
        const auto taken = checkSocketName(sockets, "Hat", 1);
        REQUIRE_FALSE(taken);
        CHECK(taken.error().code == ErrorCode::InvalidName);
        CHECK_FALSE(checkSocketName(sockets, "Grip"));
        CHECK_FALSE(checkSocketName(sockets, ""));
    }

    TEST_CASE("a new socket is numbered while its name is taken")
    {
        CHECK(newSocketName({}) == "Socket");
        const std::vector<Socket> sockets{ Socket{ .name = "Socket" }, Socket{ .name = "Socket 1" } };
        CHECK(newSocketName(sockets) == "Socket 2");
    }
}

TEST_SUITE("editor::SocketEdit")
{
    TEST_CASE("add, rename, joint and remove each apply, undo and redo in the document and the loaded skeleton")
    {
        Edits state;
        state.documents.open(rig, fox, "models/fox/Fox.gltf", "Skeleton/#0", { hat() });
        const auto edits = state.edits();
        UndoStack history;
        auto& skeleton = *state.documents.find(rig);

        const auto added = addSocket(edits, history, rig, "b_Spine01_02");
        REQUIRE(added.has_value());
        CHECK(*added == "Socket");
        CHECK(names(skeleton) == std::vector<std::string>{ "Hat", "Socket" });
        CHECK(skeleton.socket("Socket")->joint == "b_Spine01_02");
        REQUIRE(renameSocket(edits, history, rig, "Socket", "Back"));
        REQUIRE(setSocketJoint(edits, history, rig, "Back", "b_Spine02_03"));
        REQUIRE(removeSocket(edits, history, rig, "Hat"));
        CHECK(names(skeleton) == std::vector<std::string>{ "Back" });
        CHECK(skeleton.socket("Back")->joint == "b_Spine02_03");
        CHECK(state.applied == 4);
        CHECK(state.shown == skeleton.sockets());

        // Each is one entry, undone last to first
        REQUIRE(applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(names(skeleton) == std::vector<std::string>{ "Hat", "Back" });
        REQUIRE(applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(skeleton.socket("Back")->joint == "b_Spine01_02");
        REQUIRE(applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(names(skeleton) == std::vector<std::string>{ "Hat", "Socket" });
        REQUIRE(applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(names(skeleton) == std::vector<std::string>{ "Hat" });
        CHECK_FALSE(skeleton.dirty());
        CHECK(state.shown == skeleton.sockets());

        for (int i = 0; i < 4; ++i)
            REQUIRE(applyEdits(edits, history.redo(), EditSide::New).empty());
        CHECK(names(skeleton) == std::vector<std::string>{ "Back" });
        CHECK(skeleton.socket("Back")->joint == "b_Spine02_03");
        CHECK(state.shown == skeleton.sockets());
    }

    TEST_CASE("a drag of an offset is one undo entry")
    {
        Edits state;
        state.documents.open(rig, fox, "models/fox/Fox.gltf", "Skeleton/#0", { hat() });
        const auto edits = state.edits();
        UndoStack history;
        const auto& original = hat();

        for (const float y : { 13.5f, 14.0f, 15.0f })
            REQUIRE(setSocketOffset(edits, history, rig, "Hat", { 3.0f, y, 0.0f }, original.rotation, original.scale, true));
        history.seal();
        CHECK(state.documents.find(rig)->socket("Hat")->translation == Float3{ 3.0f, 15.0f, 0.0f });
        CHECK(state.shown.front().translation == Float3{ 3.0f, 15.0f, 0.0f });

        const auto drag = history.undo();
        REQUIRE(drag.size() == 1);
        CHECK(editTitle(drag.front(), state.world.registry()) == "Move Socket 'Hat'");
        REQUIRE(applyEdits(edits, drag, EditSide::Old).empty());
        CHECK(*state.documents.find(rig)->socket("Hat") == original);
        CHECK_FALSE(history.canUndo());
        REQUIRE(applyEdits(edits, history.redo(), EditSide::New).empty());
        CHECK(state.documents.find(rig)->socket("Hat")->translation == Float3{ 3.0f, 15.0f, 0.0f });
    }

    TEST_CASE("a duplicate or empty name is refused, and nothing is recorded")
    {
        Edits state;
        state.documents.open(rig, fox, "models/fox/Fox.gltf", "Skeleton/#0", { hat(), Socket{ .name = "Grip", .joint = "root" } });
        const auto edits = state.edits();
        UndoStack history;

        const auto duplicate = renameSocket(edits, history, rig, "Grip", "Hat");
        REQUIRE_FALSE(duplicate);
        CHECK(duplicate.error().code == ErrorCode::InvalidName);
        CHECK_FALSE(renameSocket(edits, history, rig, "Grip", ""));
        const auto missing = renameSocket(edits, history, rig, "Tail", "Back");
        REQUIRE_FALSE(missing);
        CHECK(missing.error().code == ErrorCode::MissingSocket);
        CHECK(names(*state.documents.find(rig)) == std::vector<std::string>{ "Hat", "Grip" });
        CHECK_FALSE(history.canUndo());
        CHECK(state.applied == 0);
    }

    TEST_CASE("a skeleton not open, removed or read-only takes no edit")
    {
        Edits state;
        auto& skeleton = state.documents.open(rig, fox, "models/fox/Fox.gltf", "Skeleton/#0", { hat() });
        const auto edits = state.edits();
        UndoStack history;

        const auto closed = addSocket(edits, history, 0x1234, "root");
        REQUIRE_FALSE(closed);
        CHECK(closed.error().code == ErrorCode::MissingSkeleton);

        skeleton.setReadOnlyReason("Engine content is read-only");
        const auto readOnly = addSocket(edits, history, rig, "root");
        REQUIRE_FALSE(readOnly);
        CHECK(readOnly.error().code == ErrorCode::NotEditable);
        skeleton.setReadOnlyReason({});

        REQUIRE(addSocket(edits, history, rig, "root"));
        skeleton.markRemoved();
        const auto removed = removeSocket(edits, history, rig, "Hat");
        REQUIRE_FALSE(removed);
        CHECK(removed.error().code == ErrorCode::MissingSkeleton);
    }

    TEST_CASE("undo and redo step over the edits of a removed skeleton and reach the entries before them")
    {
        constexpr std::uint64_t other{ 0x1234 };
        Edits state;
        auto& removed = state.documents.open(rig, fox, "models/fox/Fox.gltf", "Skeleton/#0", { hat() });
        auto& kept = state.documents.open(other, 0x5678, "models/wolf.gltf", "Skeleton/#0", {});
        const auto edits = state.edits();
        UndoStack history;
        REQUIRE(addSocket(edits, history, other, "root"));
        REQUIRE(addSocket(edits, history, rig, "root"));
        removed.markRemoved();
        state.applied = 0;

        const test_support::LogCapture log;
        CHECK(applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(names(removed) == std::vector<std::string>{ "Hat" });
        CHECK(log.count("Fox.gltf") == 1);
        CHECK(applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(names(kept).empty());
        CHECK(applyEdits(edits, history.redo(), EditSide::New).empty());
        CHECK(applyEdits(edits, history.redo(), EditSide::New).empty());
        CHECK(names(kept) == std::vector<std::string>{ "Socket" });
        CHECK(names(removed) == std::vector<std::string>{ "Hat" });
        CHECK_FALSE(removed.dirty());
        CHECK(log.count("Fox.gltf") == 2);
        CHECK(state.applied == 2); // The other skeleton's
    }

    TEST_CASE("undo and redo keep their sockets while the loaded skeleton refuses them")
    {
        Edits state;
        const auto& skeleton = state.documents.open(rig, fox, "models/fox/Fox.gltf", "Skeleton/#0", { hat() });
        const auto edits = state.edits();
        UndoStack history;
        REQUIRE(addSocket(edits, history, rig, "root"));
        state.refuse = true; // Its model is broken on disk

        const test_support::LogCapture log;
        CHECK(applyEdits(edits, history.undo(), EditSide::Old).empty());
        CHECK(names(skeleton) == std::vector<std::string>{ "Hat" });
        CHECK(applyEdits(edits, history.redo(), EditSide::New).empty());
        CHECK(names(skeleton) == std::vector<std::string>{ "Hat", "Socket" });
        CHECK(log.count("Fox.gltf") == 2);
    }

    TEST_CASE("leaves the sockets as they were when the loaded skeleton refuses them")
    {
        Edits state;
        state.documents.open(rig, fox, "models/fox/Fox.gltf", "Skeleton/#0", { hat() });
        state.refuse = true;
        const auto edits = state.edits();
        UndoStack history;
        CHECK_FALSE(addSocket(edits, history, rig, "root"));
        CHECK(names(*state.documents.find(rig)) == std::vector<std::string>{ "Hat" });
        CHECK_FALSE(history.canUndo());
    }

    TEST_CASE("names each change by the socket")
    {
        World world;
        const auto title = [&world](SocketChange change) {
            return editTitle(SocketEdit{ .skeleton = rig, .file = "Fox.gltf", .change = change, .socket = "Hat" }, world.registry());
        };
        CHECK(title(SocketChange::Add) == "Add Socket 'Hat'");
        CHECK(title(SocketChange::Remove) == "Remove Socket 'Hat'");
        CHECK(title(SocketChange::Rename) == "Rename Socket 'Hat'");
        CHECK(title(SocketChange::Joint) == "Change Joint of Socket 'Hat'");
        CHECK(title(SocketChange::Offset) == "Move Socket 'Hat'");
        CHECK(aegis::editor::describe(aegis::editor::Edit{ SocketEdit{ .file = "Fox.gltf", .change = SocketChange::Add, .socket = "Hat" } }) ==
              "adding the socket 'Hat' of 'Fox.gltf'");
    }
}
