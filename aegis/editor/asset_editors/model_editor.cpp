module;

#include <imgui.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.animation;
import aegis.asset_library;
import aegis.assets;
import aegis.math;
import aegis.serialize;
import aegis.world;
import :import_settings;
import :panels;
import :preview_scene;
import :theme;
import :viewport;
import :widgets;

namespace aegis::editor
{
namespace
{
using assets::AssetId;

// Where something is not known yet, or there is nothing to count.
constexpr const char* noValue{ "-" };

void drawWarning(const std::string& text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, theme::warning);
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
}

struct MeshCounts
{
    std::uint64_t vertices{ 0 };
    std::uint64_t triangles{ 0 };
    std::uint64_t meshlets{ 0 };
};

// The cause of a failed AssetLibrary::checkStrictNames, which names the part or the node; the row says what was checked.
auto strictNamesProblem(const AssetLibraryError& error) -> std::string
{
    if (error.assets)
        return error.assets->message;
    return error.serialize ? error.serialize->message : error.message;
}

auto countsOf(const assets::StaticMesh& mesh) -> MeshCounts
{
    return { .vertices = mesh.vertexCount(), .triangles = mesh.indexCount() / 3, .meshlets = mesh.meshletCount() };
}

// The primitive of 'model' that draws the mesh 'mesh': the first one, if several do. Null for none.
auto findPrimitive(const assets::Model& model, AssetId mesh) -> const assets::ModelGpuPrimitive*
{
    for (const auto& group : model.meshes)
    {
        for (const auto& primitive : group.primitives)
        {
            if (primitive.mesh.id() == mesh)
                return &primitive;
        }
    }
    return nullptr;
}

// The name of the material 'material' as the lists show it.
auto materialName(const assets::AssetDatabase& database, AssetId material) -> std::string
{
    const auto* entry = database.find(material);
    return entry ? std::string{ entry->key.empty() ? entry->path : assetPartName(entry->key, entry->type) } : noValue;
}

// A number in a table cell, at its right end.
void drawCount(const TabularText& digits, const std::optional<std::uint64_t>& count)
{
    ImGui::TableNextColumn();
    digits.item(count ? std::format("{}", *count) : noValue, true);
}

// What the editors of a model file and of one of its meshes share: the asset they follow in the project, and the preview,
// whose entities are made once the asset has loaded and again after each reload.
class ModelFileEditor : public AssetEditor
{
public:
    ModelFileEditor(const assets::AssetEntry& entry, AssetId model, FrameContext& frame, PreviewViews& previews) :
        AssetEditor{ entry.id.value },
        m_root{ entry.root },
        m_path{ entry.path },
        m_key{ entry.key },
        m_preview{ previews, frame, {} },
        m_model{ frame.assets.request<assets::Model>(model) } // Last: it may move the database's entries
    {
    }

    [[nodiscard]] auto title(const EditorContext&) const -> std::string override
    {
        const auto file = m_path.substr(m_path.rfind('/') + 1); // The whole path without a '/': npos + 1 is 0
        return m_key.empty() ? file : std::format("{} · {}", file, m_key);
    }

    [[nodiscard]] auto dirty(const EditorContext&) const -> bool override { return false; } // The mesh's edits nothing

    void draw(EditorContext& editor, FrameContext& frame) override
    {
        const bool inProject = followFile(frame) && !removed();
        if (!inProject)
        {
            const bool fileGone = m_key.empty() || !projectDatabase(frame.assets).find(m_root, m_path);
            drawWarning(fileGone ? std::format("'{}' is no longer in the project", m_path)
                                 : std::format("'{}' no longer has the mesh {}", m_path, m_key));
        }
        const auto loading = this->loading(frame);
        const bool ready = loading.state == assets::AssetState::Ready;
        const bool changed = ready && loading.objects != m_shown;
        if (changed)
        {
            m_shown = loading.objects;
            makeEntities(frame);
        }
        layOutPreview(
            [&](float side) {
                if (loading.state == assets::AssetState::Pending)
                    drawHint(side, "Loading the model");
                else if (!ready) // The slot holds the cube that stands in for it. The note above says it is gone
                    drawHint(side, inProject ? std::format("It failed to load: {}", loading.failure) : std::string{});
                else
                    drawPreview(frame, side, changed);
            },
            [&] { drawDetails(editor, frame, ready, changed); });
    }

    // The window closes or is hidden: a hidden one's tab still shows its name
    void finishEdits(EditorContext&, FrameContext& frame) override { followFile(frame); }

    void close(FrameContext& frame) override { m_preview.close(frame); }

protected:
    // How far what the editor shows has loaded, and the loaded objects: others after a reload.
    struct Loading
    {
        assets::AssetState state{ assets::AssetState::Pending };
        std::string failure; // Why it failed
        std::vector<std::shared_ptr<const void>> objects;
    };

    [[nodiscard]] virtual auto loading(FrameContext& frame) -> Loading = 0;
    // Whether a reimport removed the part, whose ID the project keeps.
    [[nodiscard]] virtual auto removed() const -> bool { return false; }
    // Makes the preview's entities in its world, below the one returned; why it can't. Called once everything is ready.
    [[nodiscard]] virtual auto place(FrameContext& frame) -> std::expected<world::Entity, std::string> = 0;
    // Draws the counts and the lists; 'changed' says that other objects are loaded than in the last draw.
    virtual void drawDetails(EditorContext& editor, FrameContext& frame, bool ready, bool changed) = 0;

    template<typename T>
    static void add(Loading& loading, const assets::AssetRef<T>& ref)
    {
        const auto state = ref.state();
        if (state == assets::AssetState::Failed && loading.state != assets::AssetState::Failed)
            loading.failure = ref.slot()->message;
        // A failure wins over a load still going on, which wins over what is there
        if (state == assets::AssetState::Failed || loading.objects.empty() || loading.state == assets::AssetState::Ready)
            loading.state = state;
        loading.objects.push_back(ref.shared());
    }

    [[nodiscard]] auto model() const -> const assets::AssetRef<assets::Model>& { return m_model; }
    [[nodiscard]] auto previewRegistry() -> world::Registry& { return m_preview.world().registry(); }
    [[nodiscard]] auto previewWorld() -> world::World& { return m_preview.world(); }
    [[nodiscard]] auto root() const -> std::size_t { return m_root; }
    [[nodiscard]] auto path() const -> const std::string& { return m_path; }

private:
    // Takes where the asset is from the project, since its file may have moved, which keeps the ID; false when it is gone.
    auto followFile(FrameContext& frame) -> bool
    {
        const auto* entry = projectDatabase(frame.assets).find(AssetId{ asset() });
        if (!entry)
            return false;
        m_root = entry->root;
        m_path = entry->path;
        m_key = entry->key;
        return true;
    }

    void makeEntities(FrameContext& frame)
    {
        auto& registry = previewRegistry();
        if (m_entities)
            registry.destroy(std::exchange(m_entities, {}));
        m_placeError.clear();
        if (auto placed = place(frame); placed)
            m_entities = *placed;
        else
            m_placeError = std::move(placed.error());
        // Their poses and global transforms, which the bounds need, are there after it, in the next frame at the earliest
        frame.update(previewWorld(), world::UpdateMode::Edit);
        m_boundsPending = true;
    }

    // Whether every Pose of the entities is built, or its skeleton failed: before that, what is attached to a joint is not
    // where it belongs.
    [[nodiscard]] auto posesSettled() -> bool
    {
        const auto& registry = previewRegistry();
        for (const auto [entity, pose] : registry.view<animation::Pose>().each())
        {
            if (pose.skeleton.slot() && pose.skeleton.state() != assets::AssetState::Failed && (!pose.builtFor || pose.builtFor != pose.skeleton.shared()))
                return false;
        }
        return true;
    }

    // The bounds of everything the entities draw; none without a mesh.
    [[nodiscard]] auto entityBounds() -> std::optional<Sphere>
    {
        const auto& registry = previewRegistry();
        std::optional<Sphere> all;
        if (!m_entities)
            return all;
        for (const auto entity : registry.subtree(m_entities))
        {
            if (const auto bounds = meshBounds(registry, entity))
                all = all ? enclose(*all, *bounds) : *bounds;
        }
        return all;
    }

    // The preview, or why there is none. 'changed' says that its entities were made in this frame.
    void drawPreview(FrameContext& frame, float side, bool changed)
    {
        // Checked each frame: a model's skeletons reload after it, and move its meshes again
        if (!posesSettled())
        {
            m_boundsPending = true;
            frame.update(previewWorld(), world::UpdateMode::Edit); // Builds the poses once their skeletons have loaded
        }
        else if (m_boundsPending && !changed)
        {
            m_boundsPending = false;
            const auto bounds = entityBounds();
            m_empty = !bounds;
            // The camera frames what it sees first, and stays where the user put it after a reload
            if (bounds && std::exchange(m_framed, true))
                m_preview.updateBounds(*bounds);
            else if (bounds)
                m_preview.setBounds(*bounds);
        }
        if (!m_placeError.empty())
            drawHint(side, std::format("It can't be shown: {}", m_placeError));
        else if (!m_boundsPending && m_empty)
            drawHint(side, "It has no meshes");
        else if (!m_framed)
            drawHint(side, {});
        else if (m_preview.draw(frame, { side, side }))
            markShown();
    }

    static void drawHint(float side, const std::string& text)
    {
        if (ImGui::BeginChild("##noPreview", ImVec2{ side, side }))
            drawCenteredHint(text);
        ImGui::EndChild();
    }

    std::size_t m_root; // The asset root, the file's path and the part's key ("" for the model file), as of the last frame
    std::string m_path;
    std::string m_key;
    PreviewScene m_preview;
    assets::AssetRef<assets::Model> m_model;
    std::vector<std::shared_ptr<const void>> m_shown; // The loaded objects the entities are made of (Loading::objects)
    world::Entity m_entities;                         // Their root, in the preview's world
    std::string m_placeError;                         // Why there are none
    bool m_boundsPending{ false };                    // They were made, but their bounds not read yet
    bool m_empty{ false };                            // They draw no mesh
    bool m_framed{ false };                           // The camera framed them once
};

// The editor of a model file: a preview of its scene as a game instantiates it, in the bind pose, and below it what is in
// the file: its counts, its import settings with those of the textures embedded in it, its meshes, materials, skeletons and
// animation clips. It edits only the import settings, which Save writes before it reimports the file.
class ModelEditor final : public ModelFileEditor
{
public:
    ModelEditor(const assets::AssetEntry& entry, EditorContext& editor, FrameContext& frame, PreviewViews& previews) :
        ModelFileEditor{ entry, entry.id, frame, previews }
    {
        listParts(editor, frame);
    }

    [[nodiscard]] auto icon() const -> const char* override { return theme::icons::model; }

    [[nodiscard]] auto dirty(const EditorContext& editor) const -> bool override
    {
        const auto* document = editor.importSettings().find(asset());
        return document && document->dirty();
    }

private:
    struct Part
    {
        AssetId id;
        std::string key;
        std::string name; // The key without its type
    };
    struct MeshPart
    {
        Part part;
        std::string material;
        std::optional<MeshCounts> counts; // Once the model has loaded
    };
    struct SkeletonPart
    {
        Part part;
        assets::AssetRef<assets::Skeleton> skeleton;
    };
    struct TexturePart
    {
        Part part;
        assets::AssetRef<assets::Texture> texture; // Only if a reimport removed one (listParts)
    };

    [[nodiscard]] auto loading(FrameContext& frame) -> Loading override
    {
        Loading loading;
        add(loading, model());
        // The scene publishes after its model if something else requested it first: an instance would have no entities yet.
        // It can also fail though its model loaded (strict names): there is no instance to place then
        if (loading.state == assets::AssetState::Ready)
            add(loading, frame.assets.request<serialize::Scene>(AssetId{ asset() }));
        return loading;
    }

    [[nodiscard]] auto place(FrameContext& frame) -> std::expected<world::Entity, std::string> override
    {
        auto instance = frame.assets.instantiateScene(previewWorld(), AssetId{ asset() }, {});
        if (!instance)
            return std::unexpected{ describe(instance.error()) };
        return *instance;
    }

    void drawDetails(EditorContext& editor, FrameContext& frame, bool ready, bool changed) override
    {
        // Importing the model again can add and remove parts, outside a rescan too; one that failed has no counts
        if (changed || (model().state() == assets::AssetState::Ready) != m_listedReady || projectDatabase(frame.assets).size() != m_listedSize || editor.assetsVersion() != m_listedVersion)
            listParts(editor, frame);

        if (ready)
        {
            ImGui::TextWrapped("%s", std::format("{} vertices, {} triangles, {} meshlets", m_total.vertices, m_total.triangles, m_total.meshlets).c_str());
            ImGui::SetItemTooltip("Of its meshes, each counted once however many nodes draw it");
        }
        if (changed)
            m_strictNamesProblem.clear(); // The file may have other names now
        drawImportSettings(editor, frame, ready);
        drawMeshes(editor);
        drawNames("Materials", theme::icons::material, m_materials);
        drawSkeletons(editor);
        drawNames("Animation Clips", theme::icons::animationClip, m_clips);
    }

    // Reads the file's parts from the project and their counts from the loaded model, and requests the skeletons.
    void listParts(const EditorContext& editor, FrameContext& frame)
    {
        const auto& database = projectDatabase(frame.assets);
        const auto* loaded = model().state() == assets::AssetState::Ready ? model().get() : nullptr;
        const auto hasSkeleton = [loaded](AssetId id) {
            return std::ranges::contains(loaded->skeletons, id, [](const assets::ModelGpuSkeleton& skeleton) { return skeleton.skeleton.id(); });
        };
        m_textures.clear();
        m_meshes.clear();
        m_materials.clear();
        m_skeletons.clear();
        m_clips.clear();
        for (const auto& entry : database.entries())
        {
            if (entry.root != root() || entry.path != path() || entry.key.empty())
                continue;
            Part part{ .id = entry.id, .key = entry.key, .name = std::string{ assetPartName(entry.key, entry.type) } };
            if (entry.type == assets::StaticMesh::assetType)
            {
                const auto* primitive = loaded ? findPrimitive(*loaded, entry.id) : nullptr;
                if (loaded && !primitive) // A reimport removed it; the project keeps its ID
                    continue;
                const auto* mesh = primitive ? primitive->mesh.get() : nullptr;
                m_meshes.push_back({
                    .part = std::move(part),
                    .material = primitive ? materialName(database, primitive->material.id()) : noValue,
                    .counts = mesh ? std::optional{ countsOf(*mesh) } : std::nullopt,
                });
            }
            else if (entry.type == assets::Texture::assetType)
                m_textures.push_back({ .part = std::move(part), .texture = {} });
            else if (entry.type == assets::Material::assetType)
                m_materials.push_back(std::move(part));
            else if (entry.type == assets::Skeleton::assetType)
            {
                if (!loaded || hasSkeleton(entry.id))
                    m_skeletons.push_back({ .part = std::move(part), .skeleton = {} });
            }
            else if (entry.type == assets::AnimationClip::assetType)
                m_clips.push_back(std::move(part));
        }
        std::ranges::sort(m_textures, {}, [](const TexturePart& texture) -> const std::string& { return texture.part.key; });
        std::ranges::sort(m_meshes, {}, [](const MeshPart& mesh) -> const std::string& { return mesh.part.key; });
        std::ranges::sort(m_materials, {}, &Part::key);
        std::ranges::sort(m_skeletons, {}, [](const SkeletonPart& skeleton) -> const std::string& { return skeleton.part.key; });
        std::ranges::sort(m_clips, {}, &Part::key);

        m_total = {};
        for (const auto& mesh : m_meshes)
        {
            const auto counts = mesh.counts.value_or(MeshCounts{});
            m_total.vertices += counts.vertices;
            m_total.triangles += counts.triangles;
            m_total.meshlets += counts.meshlets;
        }
        // After the loop: a request may import the model, which moves the database's entries
        for (auto& skeleton : m_skeletons)
            skeleton.skeleton = frame.assets.request<assets::Skeleton>(skeleton.part.id);
        // The project keeps the ID of a texture a reimport removed: the model has fewer then, and the removed one's slot fails
        if (loaded && loaded->textures.size() != m_textures.size())
        {
            for (auto& texture : m_textures)
                texture.texture = frame.assets.request<assets::Texture>(texture.part.id);
        }
        m_listedReady = loaded != nullptr;
        m_listedSize = database.size();
        m_listedVersion = editor.assetsVersion();
    }

    // Strict Names, then the color space of each embedded texture.
    void drawImportSettings(EditorContext& editor, FrameContext& frame, bool ready)
    {
        const auto* document = openImportSettings(editor, frame, asset());
        if (!document || !beginImportSettings(*document))
            return;
        drawStrictNames(editor, frame, *document, ready);
        for (const auto& [part, texture] : m_textures)
        {
            if (texture.slot() && texture.state() == assets::AssetState::Failed) // A reimport removed it
                continue;
            drawColorSpaceRow(editor, *document, part.key, std::format("{} {}", theme::icons::texture, part.name),
                std::format("{}\nHow the pixels of the embedded texture are read: as colors (sRGB), or as data such as normals and roughness "
                            "(Linear). Default is what the model's materials use it for",
                    part.key));
        }
        endImportSettings();
    }

    // Turned on only for a model that loads with it, else the row shows the first name in the way.
    void drawStrictNames(EditorContext& editor, FrameContext& frame, const ImportSettingsDocument& document, bool ready)
    {
        bool on = document.value({}, ImportSetting::StrictNames).value_or(false);
        importSettingLabel("Strict Names", "Refuses to import the file while a part or a node has no name or another one's, so references by name stay "
                                           "right when the file changes",
            on);
        ImGui::BeginDisabled(!document.editable() || (!on && !ready)); // Checked against the loaded model
        if (ImGui::Checkbox("##strictNames", &on))
        {
            const auto checked = on ? frame.assets.checkStrictNames(AssetId{ asset() }) : std::expected<void, AssetLibraryError>{};
            m_strictNamesProblem = checked ? std::string{} : strictNamesProblem(checked.error());
            if (checked)
                editImportSetting(editor, document, {}, ImportSetting::StrictNames, on ? std::optional{ true } : std::nullopt);
        }
        ImGui::EndDisabled();
        if (!m_strictNamesProblem.empty())
            drawWarning(std::format("It can't be turned on: {}", m_strictNamesProblem));
    }

    // A list's header with how many it holds; whether it is open. None for an empty list.
    [[nodiscard]] static auto beginList(const char* label, std::size_t count) -> bool
    {
        return count > 0 && ImGui::CollapsingHeader(std::format("{} ({})###{}", label, count, label).c_str(), ImGuiTreeNodeFlags_DefaultOpen);
    }

    // A row's name over the whole row, whose double click opens the part's editor.
    static void drawOpenable(EditorContext& editor, const char* icon, const Part& part, const char* what)
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::Selectable(std::format("{} {}###{}", icon, part.name, part.id).c_str(), false, ImGuiSelectableFlags_SpanAllColumns);
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            editor.requestOpenAsset(part.id.value);
        ImGui::SetItemTooltip("%s\nA double click opens the %s", part.key.c_str(), what);
    }

    void drawMeshes(EditorContext& editor) const
    {
        if (!beginList("Meshes", m_meshes.size()) || !ImGui::BeginTable("##meshes", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable))
            return;
        ImGui::TableSetupColumn("Mesh", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Material", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Vertices", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Triangles", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Meshlets", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        const TabularText digits;
        for (const auto& mesh : m_meshes)
        {
            drawOpenable(editor, theme::icons::mesh, mesh.part, "mesh");
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(mesh.material.c_str());
            drawCount(digits, mesh.counts ? std::optional{ mesh.counts->vertices } : std::nullopt);
            drawCount(digits, mesh.counts ? std::optional{ mesh.counts->triangles } : std::nullopt);
            drawCount(digits, mesh.counts ? std::optional{ mesh.counts->meshlets } : std::nullopt);
        }
        ImGui::EndTable();
    }

    void drawSkeletons(EditorContext& editor) const
    {
        if (!beginList("Skeletons", m_skeletons.size()) || !ImGui::BeginTable("##skeletons", 2, ImGuiTableFlags_RowBg))
            return;
        ImGui::TableSetupColumn("Skeleton", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Joints", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        const TabularText digits;
        for (const auto& [part, skeleton] : m_skeletons)
        {
            drawOpenable(editor, theme::icons::skeleton, part, "skeleton");
            const auto* loaded = skeleton.state() == assets::AssetState::Ready ? skeleton.get() : nullptr;
            drawCount(digits, loaded ? std::optional<std::uint64_t>{ loaded->joints.size() } : std::nullopt);
        }
        ImGui::EndTable();
    }

    // Parts that open nothing.
    static void drawNames(const char* label, const char* icon, std::span<const Part> parts)
    {
        if (!beginList(label, parts.size()))
            return;
        for (const auto& part : parts)
        {
            ImGui::TextUnformatted(std::format("{} {}", icon, part.name).c_str());
            ImGui::SetItemTooltip("%s", part.key.c_str());
        }
    }

    std::vector<TexturePart> m_textures; // The file's parts by key, as they were listed last
    std::vector<MeshPart> m_meshes;
    std::vector<Part> m_materials;
    std::vector<SkeletonPart> m_skeletons;
    std::vector<Part> m_clips;
    MeshCounts m_total;                 // Of m_meshes
    std::string m_strictNamesProblem;   // Why Strict Names can't be turned on, as last tried
    bool m_listedReady{ false };        // Whether the model had loaded as they were listed
    std::size_t m_listedSize{ 0 };      // The database's size as they were listed
    std::uint64_t m_listedVersion{ 0 }; // EditorContext::assetsVersion as they were listed
};

// The editor of one mesh of a model file: a preview of it alone, with the material its model draws it with, and below it
// its counts and bounds. It edits nothing.
class MeshEditor final : public ModelFileEditor
{
public:
    MeshEditor(const assets::AssetEntry& entry, AssetId model, FrameContext& frame, PreviewViews& previews) :
        ModelFileEditor{ entry, model, frame, previews },
        m_mesh{ frame.assets.request<assets::StaticMesh>(AssetId{ asset() }) }
    {
    }

    [[nodiscard]] auto icon() const -> const char* override { return theme::icons::mesh; }

private:
    [[nodiscard]] auto loading(FrameContext&) -> Loading override
    {
        Loading loading;
        add(loading, m_mesh);
        add(loading, model());
        return loading;
    }

    [[nodiscard]] auto removed() const -> bool override
    {
        return model().state() == assets::AssetState::Ready && !findPrimitive(*model(), AssetId{ asset() });
    }

    [[nodiscard]] auto place(FrameContext&) -> std::expected<world::Entity, std::string> override
    {
        // A mesh's vertices stay in the file's axes, which the model's root turns to the engine's
        auto& registry = previewRegistry();
        const auto entity = registry.create("Mesh", {}, model()->rootRotation);
        const auto* primitive = findPrimitive(*model(), AssetId{ asset() });
        registry.add<MeshRenderer>(entity, MeshRenderer{ .mesh = m_mesh, .material = primitive ? primitive->material : assets::AssetRef<assets::Material>{} });
        return entity;
    }

    void drawDetails(EditorContext&, FrameContext& frame, bool ready, bool) override
    {
        if (!ready || !ImGui::BeginTable("##mesh", 2, ImGuiTableFlags_SizingStretchProp))
            return;
        ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
        const auto counts = countsOf(*m_mesh);
        const auto& bounds = m_mesh->bounds();
        const auto* primitive = findPrimitive(*model(), AssetId{ asset() });
        const auto* material = primitive ? projectDatabase(frame.assets).find(primitive->material.id()) : nullptr;
        drawRow("Vertices", std::format("{}", counts.vertices));
        drawRow("Triangles", std::format("{}", counts.triangles));
        drawRow("Meshlets", std::format("{}", counts.meshlets));
        drawRow("Bounds Center", std::format("{:.3f}, {:.3f}, {:.3f}", bounds.center.x, bounds.center.y, bounds.center.z));
        ImGui::SetItemTooltip("In the file's axes and units, before a node places the mesh");
        drawRow("Bounds Radius", std::format("{:.3f}", bounds.radius));
        drawRow("Skinned", m_mesh->skinned() ? "Yes" : "No");
        drawRow("Material", material ? (material->key.empty() ? material->path : material->key) : noValue);
        ImGui::EndTable();
    }

    static void drawRow(const char* label, const std::string& value)
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s", label);
        ImGui::TableNextColumn();
        ImGui::TextWrapped("%s", value.c_str());
    }

    assets::AssetRef<assets::StaticMesh> m_mesh;
};
}

auto makeModelEditor(const assets::AssetEntry& entry, EditorContext& editor, FrameContext& frame, PreviewViews& previews)
    -> std::expected<std::unique_ptr<AssetEditor>, Error>
{
    return std::make_unique<ModelEditor>(entry, editor, frame, previews);
}

auto makeMeshEditor(const assets::AssetEntry& entry, EditorContext&, FrameContext& frame, PreviewViews& previews)
    -> std::expected<std::unique_ptr<AssetEditor>, Error>
{
    const auto model = projectDatabase(frame.assets).find(entry.root, entry.path);
    if (!model)
        return makeError(ErrorCode::AssetFailed, std::format("'{}' has no model of its mesh {}", entry.path, entry.key));
    return std::make_unique<MeshEditor>(entry, *model, frame, previews);
}
}
