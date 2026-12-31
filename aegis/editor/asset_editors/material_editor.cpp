module;

#include <cfloat>

#include <imgui.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.asset_library;
import aegis.assets;
import aegis.core;
import aegis.math;
import aegis.reflect;
import aegis.rhi;
import aegis.serialize;
import aegis.world;
import :edits;
import :panels;
import :preview_scene;
import :theme;
import :widgets;

namespace aegis::editor
{
namespace
{
// The parameters of 'materialTemplate' as the editor shows them, in the order of its parameter block.
auto templateParameters(const assets::MaterialTemplate& materialTemplate) -> std::vector<MaterialParameterInfo>
{
    std::vector<std::pair<std::size_t, MaterialParameterInfo>> ordered;
    for (const auto& [name, parameter] : materialTemplate.parameters())
    {
        MaterialParameterInfo info{ .name = name, .min = parameter.min, .max = parameter.max };
        std::visit(
            [&info](const auto& value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::same_as<T, std::int32_t>)
                {
                    info.kind = reflect::FieldKind::Int;
                    info.defaultValue = std::int64_t{ value };
                }
                else if constexpr (std::same_as<T, std::uint32_t>)
                {
                    info.kind = reflect::FieldKind::UInt;
                    info.defaultValue = std::uint64_t{ value };
                }
                else if constexpr (std::same_as<T, float>)
                {
                    info.kind = reflect::FieldKind::Float;
                    info.defaultValue = value;
                }
                else if constexpr (std::same_as<T, math::Float2>)
                {
                    info.kind = reflect::FieldKind::Vec2;
                    info.defaultValue = value;
                }
                else if constexpr (std::same_as<T, math::Float3>)
                {
                    info.kind = reflect::FieldKind::Vec3;
                    info.defaultValue = value;
                }
                else if constexpr (std::same_as<T, math::Float4>)
                {
                    info.kind = reflect::FieldKind::Vec4;
                    info.defaultValue = value;
                }
                else
                {
                    info.kind = reflect::FieldKind::AssetRef;
                    info.defaultValue = std::uint64_t{ 0 }; // The template's solid colour
                }
            },
            parameter.defaultValue);
        ordered.emplace_back(parameter.offset, std::move(info));
    }
    std::ranges::sort(ordered, {}, &std::pair<std::size_t, MaterialParameterInfo>::first);
    std::vector<MaterialParameterInfo> parameters;
    for (auto& [offset, info] : ordered)
        parameters.push_back(std::move(info));
    return parameters;
}

// The choices of the alpha mode and cull mode rows; the first of each is the default, which the file leaves out.
constexpr auto alphaModes = std::to_array<std::pair<const char*, assets::AlphaMode>>({
    { "Opaque", assets::AlphaMode::Opaque },
    { "Mask", assets::AlphaMode::Mask },
    { "Blend", assets::AlphaMode::Blend },
    { "Additive", assets::AlphaMode::Additive },
    { "Premultiplied", assets::AlphaMode::Premultiplied },
});
constexpr auto cullModes = std::to_array<std::pair<const char*, rhi::CullMode>>({
    { "Back", rhi::CullMode::Back },
    { "None (double-sided)", rhi::CullMode::None },
    { "Front", rhi::CullMode::Front },
});

// The label column's share of the width, as the inspector's: at least, and at most for a long label.
constexpr float labelMinShare{ 0.3f };
constexpr float labelMaxShare{ 0.4f };

// The shapes the preview shows the material on, the first at first. The radius is of the sphere around the shape.
struct PreviewShape
{
    const char* icon;
    const char* name;
    assets::AssetId model;
    std::string_view mesh; // The key of the model's mesh
    float radius;
    float tilt; // About the X axis, in degrees: turns the plane, which faces up, toward the camera
};
constexpr auto previewShapes = std::to_array<PreviewShape>({
    { theme::icons::previewSphere, "Sphere", assets::engine::sphere, "StaticMesh/sphere/0", 0.5f, 0.0f },
    { theme::icons::previewCube, "Cube", assets::engine::cube, "StaticMesh/cube/0", 0.866f, 0.0f },
    { theme::icons::previewPlane, "Plane", assets::engine::plane, "StaticMesh/plane/0", 0.707f, 60.0f },
});

// Requests the mesh of 'shape'; the engine content always has it.
auto requestMesh(AssetLibrary& assets, const PreviewShape& shape) -> assets::AssetRef<assets::StaticMesh>
{
    const auto& database = projectDatabase(assets);
    const auto* model = database.find(shape.model);
    const auto mesh = model ? database.find(model->root, model->path, shape.mesh) : std::nullopt;
    return mesh ? assets.request<assets::StaticMesh>(*mesh) : assets::AssetRef<assets::StaticMesh>{};
}

// The preview's share of the window at most: of its height above the parameters, of its width beside them.
constexpr float previewShare{ 0.45f };

// The closest the camera dollies to the shape's center, as a share of its radius: from inside, a material that culls back
// faces shows nothing.
constexpr float closestShare{ 1.05f };

// The editor of one material file (`.material`): a preview of it on a shape, and a row per parameter of its template, with the file's value or the
// template's default. A parameter the file sets has its label in the accent colour and a reset button, which removes it
// from the file (as does a texture of None). Edits change the loaded material at once, are undone with the scene's edits
// and are written by Save. Above them, the alpha mode and cull mode pick the material's variant, in the accent colour
// when not the default.
class MaterialEditor final : public AssetEditor
{
public:
    // Requests what the preview shows, so it is there soon after the window opens
    MaterialEditor(std::uint64_t asset, FrameContext& frame, PreviewViews& previews) :
        AssetEditor{ asset },
        m_material{ frame.assets.request<assets::Material>(AssetId{ asset }) },
        m_preview{ previews, frame, {} }
    {
        for (std::size_t i = 0; i < previewShapes.size(); ++i)
            m_meshes[i] = requestMesh(frame.assets, previewShapes[i]);
        auto& registry = m_preview.world().registry();
        m_entity = registry.create("Shape");
        registry.add<MeshRenderer>(m_entity, MeshRenderer{ .mesh = m_meshes.front(), .material = m_material });
        showShape(0);
    }

    [[nodiscard]] auto icon() const -> const char* override { return theme::icons::material; }

    [[nodiscard]] auto title(const EditorContext& editor) const -> std::string override
    {
        const auto* document = editor.materials().find(asset());
        return document ? std::string{ document->fileName() } : std::string{};
    }

    [[nodiscard]] auto dirty(const EditorContext& editor) const -> bool override
    {
        const auto* document = editor.materials().find(asset());
        return document && document->dirty();
    }

    void draw(EditorContext& editor, FrameContext& frame) override
    {
        auto* document = editor.materials().find(asset());
        if (!document)
            return;

        const auto& database = projectDatabase(frame.assets);
        const auto* entry = database.find(assets::AssetId{ document->asset() });
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(assetIconColor(AssetKind::Material)), "%s", theme::icons::material);
        ImGui::SameLine();
        ImGui::Text("%.*s%s", static_cast<int>(document->fileName().size()), document->fileName().data(), document->dirty() ? "*" : "");
        ImGui::SetItemTooltip("%s%s", document->path().c_str(), document->dirty() ? "\nUnsaved changes: File > Save writes them" : "");
        if (!entry)
            ImGui::TextDisabled("The file is no longer in the project: its edits cannot be saved");
        ImGui::Separator();

        const bool readOnly = !entry || entry->root >= database.roots().size() || database.roots()[entry->root].readOnly;
        if (entry && readOnly)
            ImGui::TextDisabled("%s Engine content is read-only", theme::icons::locked);

        // The preview doesn't need the template: it also shows a material whose parameters the rows below can't
        const ImVec2 window = ImGui::GetWindowSize();
        const ImVec2 available = ImGui::GetContentRegionAvail();
        const bool beside = window.x > window.y;
        const float side = std::max(std::floor(beside ? std::min(available.y, previewShare * window.x) : std::min(available.x, previewShare * window.y)), 1.0f);
        if (!beside)
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::floor((available.x - side) * 0.5f));
        drawPreview(frame, side);
        if (beside)
            ImGui::SameLine();
        // Scrolls by itself, so the preview stays in sight; flattened, so Tab goes from the window to the parameters
        if (ImGui::BeginChild("##settings", ImVec2{}, ImGuiChildFlags_NavFlattened))
            drawSettings(editor, frame, *document, readOnly);
        ImGui::EndChild();
    }

    void close(FrameContext& frame) override { m_preview.close(frame); }

private:
    using AssetId = assets::AssetId;

    // Puts the material on previewShapes[shape] and frames it.
    void showShape(std::size_t shape)
    {
        m_shape = shape;
        const auto& shown = previewShapes[shape];
        auto& registry = m_preview.world().registry();
        registry.get<MeshRenderer>(m_entity).mesh = m_meshes[shape];
        registry.get<Transform>(m_entity).rotation = math::Quat::fromEuler(math::radians(math::Float3{ shown.tilt, 0.0f, 0.0f }));
        registry.markStaticDirty(m_entity);
        registry.invalidateStatic(); // The mesh: only new and moved instances are read again by themselves
        m_preview.setBounds({ .center = {}, .radius = shown.radius });
        m_preview.camera().closest = closestShare * shown.radius;
    }

    // The preview, a square of 'side' at the cursor, with the shapes' buttons on it; why there is none in its place.
    void drawPreview(FrameContext& frame, float side)
    {
        // Read every frame: a material whose file is deleted fails while its window is open
        const auto state = m_material.state();
        if (state != assets::AssetState::Ready)
        {
            if (ImGui::BeginChild("##noPreview", ImVec2{ side, side }))
                drawCenteredHint(state == assets::AssetState::Pending ? std::string{ "Loading the material" } : std::format("The material failed to load: {}", m_material.slot()->message));
            ImGui::EndChild();
            return;
        }

        ImGui::BeginGroup();
        const ImVec2 corner = ImGui::GetCursorScreenPos();
        if (m_preview.draw(frame, { side, side }))
            markShown();
        const ImVec2 inset = ImGui::GetStyle().FramePadding;
        ImGui::SetCursorScreenPos(ImVec2{ corner.x + inset.x, corner.y + inset.y });
        for (std::size_t i = 0; i < previewShapes.size(); ++i)
        {
            if (i > 0)
                ImGui::SameLine();
            if (theme::iconButton(previewShapes[i].icon, previewShapes[i].name, i == m_shape))
                showShape(i);
            ImGui::SetItemTooltip("%s", previewShapes[i].name);
        }
        ImGui::EndGroup();
    }

    // The rows of the file's template, or why there are none.
    void drawSettings(EditorContext& editor, FrameContext& frame, MaterialDocument& document, bool readOnly)
    {
        const auto materialTemplate = frame.assets.templates().find(AssetId{ document.file().templateId });
        if (!materialTemplate)
        {
            ImGui::TextDisabled("%s is not a material template", std::format("{}", AssetId{ document.file().templateId }).c_str());
            return;
        }
        showTemplate(materialTemplate);
        drawParameters(editor, frame, document, readOnly);
    }

    // Makes the rows those of 'materialTemplate', which changes when the file on disk names another one (a reload).
    void showTemplate(const std::shared_ptr<const assets::MaterialTemplate>& materialTemplate)
    {
        if (materialTemplate == m_template)
            return;
        m_template = materialTemplate;
        m_parameters = templateParameters(*m_template);
        m_type = materialType(m_parameters);
        m_rows = propertyRows(*m_type);
    }

    // The parameters as a property grid with a reset button per row the file sets.
    void drawParameters(EditorContext& editor, FrameContext& frame, MaterialDocument& document, bool readOnly)
    {
        float widest = 0.0f;
        for (const auto& row : m_rows)
            widest = std::max(widest, ImGui::CalcTextSize(row.label.c_str()).x);
        const float width = ImGui::GetContentRegionAvail().x;
        const float labelWidth = std::clamp(widest + 2.0f * ImGui::GetStyle().CellPadding.x, labelMinShare * width, labelMaxShare * width);
        if (!ImGui::BeginTable("##parameters", 3, ImGuiTableFlags_SizingStretchProp))
            return;
        ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, labelWidth);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Reset", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());

        const auto& file = document.file();
        // Mask cuts out below the cutoff: without that parameter (the unlit template) it would do nothing
        const auto unused = m_template->parameter(assets::pbr::alphaCutoff) ? std::nullopt : std::optional{ assets::AlphaMode::Mask };
        if (const auto alphaMode = drawModeRow("Alpha Mode", "How the material uses its alpha: ignored, cut out below the cutoff, or blended",
                file.alphaMode, alphaModes, readOnly, unused))
            editModes(editor, frame, document, *alphaMode, file.cullMode);
        if (const auto cullMode = drawModeRow("Cull Mode", "Which faces are not drawn: None draws both sides (foliage, cloth)", file.cullMode,
                cullModes, readOnly))
            editModes(editor, frame, document, file.alphaMode, *cullMode);

        for (std::size_t i = 0; i < m_rows.size(); ++i)
        {
            const auto& row = m_rows[i];
            const auto& parameter = m_parameters[i];
            const bool set = document.parameter(parameter.name) != nullptr;
            ImGui::PushID(parameter.name.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (set)
                ImGui::PushStyleColor(ImGuiCol_Text, theme::accent);
            ImGui::TextUnformatted(row.label.c_str());
            if (set)
                ImGui::PopStyleColor();
            ImGui::SetItemTooltip("%s: %s", parameter.name.c_str(), set ? "set in the file" : "the template's default");

            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::BeginDisabled(readOnly);
            const auto edited = drawPropertyValue(*m_type, row, row.field->getter(&document), projectDatabase(frame.assets), !readOnly);
            const bool active = ImGui::IsItemActive();
            const bool deactivated = ImGui::IsItemDeactivated();
            ImGui::EndDisabled();

            ImGui::TableNextColumn();
            const bool reset = set && !readOnly && theme::iconButton(theme::icons::resetValue, "##reset");
            if (set && !readOnly)
                ImGui::SetItemTooltip("Reset to the template's default");

            if (edited)
            {
                if (auto node = parameterNode(parameter, *edited); !node)
                    log::warn("Cannot set {}: {}", parameter.name, describe(node.error()));
                else
                    edit(editor, frame, document, parameter.name, std::move(*node), active);
            }
            if (reset)
                edit(editor, frame, document, parameter.name, std::nullopt, false);
            if (deactivated)
                editor.undoStack().seal();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    // A row with a combo of 'modes' showing 'current', and a reset button when it is not the default (the first). The
    // combo leaves out 'unused', unless the file has it.
    // @return The mode picked, if one was.
    template<typename Mode, std::size_t N>
    static auto drawModeRow(const char* label, const char* tooltip, Mode current, const std::array<std::pair<const char*, Mode>, N>& modes,
        bool readOnly, std::optional<Mode> unused = std::nullopt) -> std::optional<Mode>
    {
        const bool set = current != modes.front().second;
        const auto found = std::ranges::find(modes, current, &std::pair<const char*, Mode>::second);
        std::optional<Mode> picked;
        ImGui::PushID(label);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        if (set)
            ImGui::PushStyleColor(ImGuiCol_Text, theme::accent);
        ImGui::TextUnformatted(label);
        if (set)
            ImGui::PopStyleColor();
        ImGui::SetItemTooltip("%s", tooltip);

        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::BeginDisabled(readOnly);
        if (ImGui::BeginCombo("##mode", found == modes.end() ? "?" : found->first))
        {
            for (const auto& [name, mode] : modes)
            {
                if (mode == unused && mode != current)
                    continue;
                if (ImGui::Selectable(name, mode == current) && mode != current)
                    picked = mode;
                if (mode == current)
                    ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();

        ImGui::TableNextColumn();
        if (set && !readOnly && theme::iconButton(theme::icons::resetValue, "##reset"))
            picked = modes.front().second;
        if (set && !readOnly)
            ImGui::SetItemTooltip("Reset to %s", modes.front().first);
        ImGui::PopID();
        return picked;
    }

    static void editModes(EditorContext& editor, FrameContext& frame, const MaterialDocument& document, assets::AlphaMode alphaMode, rhi::CullMode cullMode)
    {
        if (auto edited = editMaterialModes(editor.edits(), editor.undoStack(), document.asset(), alphaMode, cullMode); !edited)
            log::warn("Cannot set the modes of '{}': {}", document.fileName(), describe(edited.error()));
    }

    static void edit(EditorContext& editor, FrameContext& frame, const MaterialDocument& document, const std::string& parameter, std::optional<reflect::Node> value, bool continuous)
    {
        if (auto edited = editMaterial(editor.edits(), editor.undoStack(), document.asset(), parameter, std::move(value), continuous); !edited)
            log::warn("Cannot set {} of '{}': {}", parameter, document.fileName(), describe(edited.error()));
    }

    assets::AssetRef<assets::Material> m_material;
    std::array<assets::AssetRef<assets::StaticMesh>, previewShapes.size()> m_meshes; // Of previewShapes, all held so a pick shows at once
    PreviewScene m_preview;
    world::Entity m_entity;   // In the preview's world, with the shape and the material
    std::size_t m_shape{ 0 }; // Of previewShapes

    std::shared_ptr<const assets::MaterialTemplate> m_template; // The one the rows below are for
    std::vector<MaterialParameterInfo> m_parameters;
    std::optional<reflect::TypeInfo> m_type; // Of m_parameters, which m_rows point into
    std::vector<PropertyRow> m_rows;
};
}

auto makeMaterialEditor(const assets::AssetEntry& entry, EditorContext& editor, FrameContext& frame, PreviewViews& previews)
    -> std::expected<std::unique_ptr<AssetEditor>, Error>
{
    const auto asset = entry.id.value;
    if (!editor.materials().find(asset))
    {
        const auto text = core::readText(projectDatabase(frame.assets).absolutePath(entry));
        if (!text)
            return makeError(ErrorCode::FileFailed, std::format("Cannot read '{}': {}", entry.path, text.error()));
        auto file = serialize::parseMaterial(*text);
        if (!file)
            return makeError(file.error(), std::format("Cannot open '{}'", entry.path));
        editor.materials().open(asset, entry.path, std::move(*file)).keepLoaded(frame.assets.request<assets::Material>(entry.id));
    }
    return std::make_unique<MaterialEditor>(asset, frame, previews);
}
}
