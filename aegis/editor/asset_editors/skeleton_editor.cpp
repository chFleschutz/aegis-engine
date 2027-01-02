module;

#include <cfloat>

#include <imgui.h>
#include <imgui_stdlib.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.asset_library;
import aegis.assets;
import aegis.core;
import aegis.math;
import aegis.reflect;
import :edits;
import :panels;
import :theme;
import :widgets;

namespace aegis::editor
{
namespace
{
using assets::AssetId;

// Whether 'text' holds 'filter', case ignored; an empty filter matches everything.
auto matches(std::string_view text, std::string_view filter) -> bool
{
    const auto lower = [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); };
    return filter.empty() || !std::ranges::search(text, filter, {}, lower, lower).empty();
}

// The label column's share of the width, as the inspector's and the material editor's.
constexpr float labelShare{ 0.3f };
// The indent of a joint below its parent in the joint tree.
constexpr float jointIndent{ 12.0f };

// The skeleton an editor shows, as the asset database has it: a part of a model file.
struct SkeletonPart
{
    std::uint64_t id{ 0 };
    std::uint64_t model{ 0 };
    std::size_t root{ 0 }; // The asset root of the model file
    std::string path;      // The model file's
    std::string key;       // The part's sub-asset key ("Skeleton/#0")
};

// A skeleton of the model, as the combo lists it.
struct ModelSkeleton
{
    std::uint64_t id{ 0 };
    std::string key;
    assets::AssetRef<assets::Skeleton> ref; // Requested, to learn whether the model still has it
};

// The editor of one skeleton (a Skeleton part of a model file): its sockets as rows (name, joint, translation, rotation,
// scale), each with Remove, and Add; below them its joints as an indented tree with a filter, read-only (a click picks the
// joint Add puts a new socket on). Edits change the loaded skeleton at once, so every attachment shows them on the next
// frame, are undone with the scene's edits and are written by Save to the model's sidecar. The engine content's skeletons,
// and those whose sidecar is not in the written form, are read-only, with a note.
class SkeletonEditor final : public AssetEditor
{
public:
    // 'ref' is the skeleton, requested: its model may still load. Its document opens once it is ready, or is the one
    // opened before, which keeps its edits.
    SkeletonEditor(SkeletonPart part, assets::AssetRef<assets::Skeleton> ref) :
        AssetEditor{ part.id },
        m_part{ std::move(part) },
        m_ref{ std::move(ref) }
    {
    }

    [[nodiscard]] auto icon() const -> const char* override { return theme::icons::skeleton; }

    // The model file's name and the part's key: a model's skeletons have a window each. From the document once it is open,
    // which follows a moved file also while the window's tab is hidden and nothing here is drawn.
    [[nodiscard]] auto title(const EditorContext& editor) const -> std::string override
    {
        const auto* document = editor.skeletons().find(asset());
        return std::format("{} · {}", document ? document->fileName() : fileName(), m_part.key);
    }

    [[nodiscard]] auto dirty(const EditorContext& editor) const -> bool override
    {
        const auto* document = editor.skeletons().find(asset());
        return document && document->dirty();
    }

    void draw(EditorContext& editor, FrameContext& frame) override
    {
        // Importing the model again can add or remove skeletons, outside a rescan too
        const auto& database = projectDatabase(frame.assets);
        if (database.size() != m_listedSize || editor.assetsVersion() != m_listedVersion)
        {
            listSkeletons(frame);
            m_listedVersion = editor.assetsVersion();
        }
        drawHeader(editor);
        // Requested, not loaded: a model still loading in the background is waited for, not loaded on this frame
        const auto& skeleton = m_ref;
        if (skeleton.state() == assets::AssetState::Pending)
        {
            ImGui::TextDisabled("Loading the skeleton...");
            return;
        }
        auto* document = editor.skeletons().find(m_part.id);
        // Null for a skeleton that failed to load: one a reimport removed still shows its document, read-only
        const auto* loaded = skeleton.state() == assets::AssetState::Ready ? skeleton.get() : nullptr;
        if (!loaded && (!document || !document->removed()))
        {
            ImGui::PushStyleColor(ImGuiCol_Text, theme::warning);
            ImGui::TextWrapped("The skeleton did not load: %s", skeleton.slot() ? skeleton.slot()->message.c_str() : "it has no slot");
            ImGui::PopStyleColor();
            return;
        }
        if (!document)
        {
            document = &editor.skeletons().open(m_part.id, m_part.model, m_part.path, m_part.key, loaded->sockets);
            document->setReadOnlyReason(sidecarReadOnlyReason(frame, document->model(), document->path()));
            document->keepLoaded(m_ref);
        }
        if (loaded)
        {
            markShown();
            // A reimport may have renamed or removed the picked joint
            if (!std::ranges::contains(loaded->joints, m_selectedJoint, &assets::Joint::name))
                m_selectedJoint.clear();
        }

        if (document->removed())
        {
            ImGui::PushStyleColor(ImGuiCol_Text, theme::warning);
            ImGui::TextWrapped("'%s' no longer has this skeleton (a reimport removed it): its sockets are read-only", m_part.path.c_str());
            ImGui::PopStyleColor();
        }
        else if (!document->readOnlyReason().empty())
            drawReadOnlyNote(document->readOnlyReason());
        ImGui::Separator();

        drawSockets(editor, frame, *document, loaded ? *loaded : m_noJoints);
        if (loaded)
            drawJoints(*loaded);
    }

    // The name still being typed renames its socket, and the offset's edit is one undo entry
    void commitEdits(EditorContext& editor) override
    {
        if (std::exchange(m_editingOffset, false))
            editor.undoStack().seal();
        const auto* document = editor.skeletons().find(m_part.id);
        if (m_renaming && document && document->socket(*m_renaming))
            rename(editor, *document, std::string{ *m_renaming }, m_renameText);
    }

    // A middle click on the tab closes the window, and Ctrl+Tab hides it, with a field active
    void finishEdits(EditorContext& editor, FrameContext&) override { commitEdits(editor); }

private:
    // The model file's name without its folder ("Fox.gltf")
    [[nodiscard]] auto fileName() const -> std::string_view
    {
        const std::string_view path{ m_part.path };
        return path.substr(path.rfind('/') + 1); // The whole path without a '/': npos + 1 is 0
    }

    // Reads the model's skeletons, by key, and requests them, and reads where the model file is now: it may have moved,
    // which keeps the IDs.
    void listSkeletons(FrameContext& frame)
    {
        const auto& database = projectDatabase(frame.assets);
        if (const auto* entry = database.find(AssetId{ m_part.id }))
        {
            m_part.root = entry->root;
            m_part.path = entry->path;
            m_part.key = entry->key;
        }
        m_skeletons.clear();
        for (const auto& part : database.entries())
        {
            if (part.root == m_part.root && part.path == m_part.path && part.type == assets::Skeleton::assetType && !part.key.empty())
                m_skeletons.push_back({ .id = part.id.value, .key = part.key, .ref = {} });
        }
        std::ranges::sort(m_skeletons, {}, &ModelSkeleton::key);
        // After the loop: a request may import the model, which moves the database's entries
        for (auto& skeleton : m_skeletons)
            skeleton.ref = frame.assets.request<assets::Skeleton>(AssetId{ skeleton.id });
        m_listedSize = database.size();
    }

    // Whether the combo lists 'skeleton': not one a reimport removed, whose ID the sidecar keeps, unless the window shows it.
    [[nodiscard]] auto listed(const ModelSkeleton& skeleton) const -> bool
    {
        return skeleton.id == m_part.id || !skeleton.ref.slot() || !skeleton.ref.slot()->missing;
    }

    // The model file and the skeleton, with a combo that opens the model's other skeletons when it has several (one per
    // skin).
    void drawHeader(EditorContext& editor)
    {
        const bool unsaved = dirty(editor);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(assetIconColor(AssetKind::Model)), "%s", theme::icons::skeleton);
        ImGui::SameLine();
        const auto file = fileName();
        ImGui::Text("%.*s%s", static_cast<int>(file.size()), file.data(), unsaved ? "*" : "");
        ImGui::SetItemTooltip("%s%s", m_part.path.c_str(), unsaved ? "\nUnsaved changes: File > Save writes them to its sidecar" : "");
        ImGui::SameLine();
        const auto count = std::ranges::count_if(m_skeletons, [this](const ModelSkeleton& skeleton) { return listed(skeleton); });
        if (std::ranges::none_of(m_skeletons, [this](const ModelSkeleton& skeleton) { return skeleton.id != m_part.id && listed(skeleton); }))
        {
            ImGui::TextDisabled("%s", m_part.key.c_str());
            return;
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##skeleton", m_part.key.c_str()))
        {
            std::optional<std::uint64_t> picked;
            for (const auto& skeleton : m_skeletons)
            {
                if (listed(skeleton) && ImGui::Selectable(skeleton.key.c_str(), skeleton.id == m_part.id) && skeleton.id != m_part.id)
                    picked = skeleton.id;
            }
            ImGui::EndCombo();
            if (picked)
                editor.requestOpenAsset(*picked); // In a window of its own, or the one open for it
        }
        theme::nameItem("Skeleton"); // ImGui reports a combo without its label
        ImGui::SetItemTooltip("This model has %td skeletons, one per skin", count);
    }

    void drawSockets(EditorContext& editor, FrameContext& frame, SkeletonDocument& document, const assets::Skeleton& skeleton)
    {
        if (!ImGui::CollapsingHeader(std::format("Sockets ({})###sockets", document.sockets().size()).c_str(), ImGuiTreeNodeFlags_DefaultOpen))
            return;
        const bool editable = document.editable();
        if (!m_offsetType)
        {
            m_offsetType = socketOffsetType();
            m_offsetRows = propertyRows(*m_offsetType);
        }
        if (document.sockets().empty())
            ImGui::TextDisabled("No sockets: Add puts one on the joint picked below");

        // A copy: an edit replaces the document's sockets while the rows draw
        const auto sockets = document.sockets();
        // A rename pending for a socket that is gone (an undo while typing) is dropped
        if (m_renaming && !std::ranges::contains(sockets, *m_renaming, &assets::Socket::name))
            m_renaming.reset();
        for (std::size_t i = 0; i < sockets.size(); ++i)
        {
            ImGui::PushID(static_cast<int>(i));
            drawSocket(editor, frame, document, skeleton, sockets[i], editable);
            ImGui::PopID();
        }

        ImGui::BeginDisabled(!editable || skeleton.joints.empty());
        if (ImGui::Button(std::format("{} Add Socket", theme::icons::create).c_str()))
        {
            // On the joint picked in the tree, else the root
            const auto joint = m_selectedJoint.empty() && !skeleton.joints.empty() ? skeleton.joints.front().name : m_selectedJoint;
            if (auto added = addSocket(editor.edits(), editor.undoStack(), document.asset(), joint); !added)
                log::warn("Cannot add a socket to '{}': {}", document.fileName(), describe(added.error()));
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("A socket on %s", m_selectedJoint.empty() ? "the root joint (pick another joint below)" : m_selectedJoint.c_str());
        ImGui::Spacing();
    }

    // One socket: its name (renamed once the field is left or Enter is pressed), its joint and its offset, and Remove.
    void drawSocket(EditorContext& editor, FrameContext& frame, const SkeletonDocument& document, const assets::Skeleton& skeleton,
        const assets::Socket& socket, bool editable)
    {
        ImGui::SeparatorText(socket.name.c_str());
        if (!ImGui::BeginTable("##socket", 2, ImGuiTableFlags_SizingStretchProp))
            return;
        ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, labelShare * ImGui::GetContentRegionAvail().x);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
        ImGui::BeginDisabled(!editable);

        label("Name");
        // The text typed is kept while the field has the keyboard, and renames the socket once it is left: with Enter or a
        // click elsewhere. Escape drops it: the field gives back the name it had as it was entered, which a save meanwhile
        // (commitEdits) may have replaced
        std::string name = m_renaming == socket.name ? m_renameText : socket.name;
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputText("##name", &name, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll))
            rename(editor, document, socket.name, name);
        else if (ImGui::IsItemActive())
        {
            // Another socket's field had the keyboard (one drawn below this one sees it left only after this row): its
            // rename comes first
            if (m_renaming && *m_renaming != socket.name)
                rename(editor, document, std::string{ *m_renaming }, m_renameText);
            m_renaming = socket.name;
            m_renameText = std::move(name);
        }
        else if (m_renaming == socket.name)
        {
            if (ImGui::IsKeyPressed(ImGuiKey_Escape))
                m_renaming.reset();
            else
                rename(editor, document, socket.name, name);
        }

        label("Joint");
        ImGui::SetNextItemWidth(-FLT_MIN);
        const bool known = std::ranges::contains(skeleton.joints, socket.joint, &assets::Joint::name);
        if (!known)
            ImGui::PushStyleColor(ImGuiCol_Text, theme::warning);
        const bool comboOpen = ImGui::BeginCombo("##joint", socket.joint.c_str(), ImGuiComboFlags_HeightLarge);
        if (!known)
            ImGui::PopStyleColor();
        if (!known)
            ImGui::SetItemTooltip("The skeleton has no joint called '%s': the socket's props stay where they are", socket.joint.c_str());
        if (comboOpen)
        {
            if (ImGui::IsWindowAppearing())
            {
                m_jointPickFilter.clear();
                ImGui::SetKeyboardFocusHere();
            }
            searchField("##filter", "Filter joints", m_jointPickFilter);
            for (const auto& joint : skeleton.joints)
            {
                if (!matches(joint.name, m_jointPickFilter))
                    continue;
                const bool current = joint.name == socket.joint;
                if (ImGui::Selectable(joint.name.c_str(), current) && !current)
                {
                    if (auto set = setSocketJoint(editor.edits(), editor.undoStack(), document.asset(), socket.name, joint.name); !set)
                        log::warn("Cannot move the socket '{}' to '{}': {}", socket.name, joint.name, describe(set.error()));
                }
                if (current && ImGui::IsWindowAppearing())
                    ImGui::SetScrollHereY();
            }
            ImGui::EndCombo();
        }

        const auto& database = projectDatabase(frame.assets);
        for (const auto& row : m_offsetRows)
        {
            ImGui::PushID(row.field->name.c_str()); // The rows' widgets have the same labels
            label(row.label.c_str());
            ImGui::SetNextItemWidth(-FLT_MIN);
            const auto edited = drawPropertyValue(*m_offsetType, row, row.field->getter(&socket), database, editable);
            const bool active = ImGui::IsItemActive();
            const bool deactivated = ImGui::IsItemDeactivated();
            if (edited)
            {
                editOffset(editor, frame, document, socket, row.field->name, *edited, active);
                m_editingOffset = active;
            }
            if (deactivated)
            {
                editor.undoStack().seal(); // The drag is one undo entry
                m_editingOffset = false;
            }
            ImGui::PopID();
        }
        ImGui::EndDisabled();
        ImGui::EndTable();

        ImGui::BeginDisabled(!editable);
        if (ImGui::SmallButton(std::format("{} Remove", theme::icons::destroy).c_str()))
        {
            if (auto removed = removeSocket(editor.edits(), editor.undoStack(), document.asset(), socket.name); !removed)
                log::warn("Cannot remove the socket '{}': {}", socket.name, describe(removed.error()));
        }
        ImGui::EndDisabled();
    }

    static void label(const char* text)
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(text);
        ImGui::TableNextColumn();
    }

    void rename(EditorContext& editor, const SkeletonDocument& document, const std::string& socket, const std::string& newName)
    {
        m_renaming.reset();
        if (newName == socket)
            return;
        if (auto renamed = renameSocket(editor.edits(), editor.undoStack(), document.asset(), socket, newName); !renamed)
            log::warn("Cannot rename the socket '{}' to '{}': {}", socket, newName, describe(renamed.error()));
    }

    // Gives the socket's offset field 'field' (translation, rotation or scale) 'value'; a drag ('continuous') is one edit.
    static void editOffset(EditorContext& editor, FrameContext& frame, const SkeletonDocument& document, const assets::Socket& socket,
        std::string_view field, const reflect::Value& value, bool continuous)
    {
        auto translation = socket.translation;
        auto rotation = socket.rotation;
        auto scale = socket.scale;
        if (field == "translation" && std::holds_alternative<math::Float3>(value))
            translation = std::get<math::Float3>(value);
        else if (field == "rotation" && std::holds_alternative<math::Quat>(value))
            rotation = std::get<math::Quat>(value);
        else if (field == "scale" && std::holds_alternative<math::Float3>(value))
            scale = std::get<math::Float3>(value);
        else
            return;
        if (auto set = setSocketOffset(editor.edits(), editor.undoStack(), document.asset(), socket.name, translation, rotation, scale, continuous); !set)
            log::warn("Cannot move the socket '{}': {}", socket.name, describe(set.error()));
    }

    // The joints as an indented tree (a child below its parent), filtered by name; a click picks the joint Add uses.
    void drawJoints(const assets::Skeleton& skeleton)
    {
        if (!ImGui::CollapsingHeader(std::format("Joints ({})###joints", skeleton.joints.size()).c_str(), ImGuiTreeNodeFlags_DefaultOpen))
            return;
        ImGui::SetNextItemWidth(-FLT_MIN);
        searchField("##jointFilter", "Filter joints", m_jointFilter);
        // A parent comes before its children (palette order), so one pass gives every joint's depth
        std::vector<int> depth(skeleton.joints.size(), 0);
        for (std::size_t i = 0; i < skeleton.joints.size(); ++i)
        {
            if (const auto parent = skeleton.joints[i].parent; parent && *parent < i)
                depth[i] = depth[*parent] + 1;
        }
        for (std::size_t i = 0; i < skeleton.joints.size(); ++i)
        {
            const auto& joint = skeleton.joints[i];
            if (!matches(joint.name, m_jointFilter))
                continue;
            const float indent = m_jointFilter.empty() ? static_cast<float>(depth[i]) * jointIndent : 0.0f;
            ImGui::PushID(static_cast<int>(i));
            if (indent > 0.0f)
                ImGui::Indent(indent);
            const bool picked = joint.name == m_selectedJoint;
            if (ImGui::Selectable(std::format("{} {}", theme::icons::skeleton, joint.name).c_str(), picked))
                m_selectedJoint = picked ? std::string{} : joint.name;
            if (indent > 0.0f)
                ImGui::Unindent(indent);
            ImGui::PopID();
        }
    }

    SkeletonPart m_part;
    std::vector<ModelSkeleton> m_skeletons;   // The model's by key, this one too unless it is gone, and the removed ones
    std::size_t m_listedSize{ 0 };            // The database's size as they were read
    std::uint64_t m_listedVersion{ 0 };       // EditorContext::assetsVersion as they were read
    assets::AssetRef<assets::Skeleton> m_ref; // Its document holds it too, also without the window
    std::string m_selectedJoint;              // The joint picked in the tree, which Add puts a new socket on
    std::string m_jointFilter;
    std::string m_jointPickFilter;         // The joint combo's
    std::optional<std::string> m_renaming; // The socket whose name field has the keyboard
    std::string m_renameText;              // What it holds
    bool m_editingOffset{ false };         // An offset's drag or typing goes on, its undo entry open
    std::optional<reflect::TypeInfo> m_offsetType;
    std::vector<PropertyRow> m_offsetRows; // Of m_offsetType, which they point into
    assets::Skeleton m_noJoints;           // What the sockets of a removed skeleton are drawn against
};
}

auto makeSkeletonEditor(const assets::AssetEntry& entry, EditorContext&, FrameContext& frame) -> std::expected<std::unique_ptr<AssetEditor>, Error>
{
    const auto& database = projectDatabase(frame.assets);
    const auto model = database.find(entry.root, entry.path);
    if (!model)
        return makeError(ErrorCode::AssetFailed, std::format("'{}' has no model of its skeleton {}", entry.path, entry.key));
    SkeletonPart part{ .id = entry.id.value, .model = model->value, .root = entry.root, .path = entry.path, .key = entry.key };
    return std::make_unique<SkeletonEditor>(std::move(part), frame.assets.request<assets::Skeleton>(entry.id));
}
}
