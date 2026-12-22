module aegis.editor.core;
import std;
import aegis.assets.data;
import aegis.reflect;
import aegis.serialize;
import aegis.ui;

namespace aegis::editor
{
namespace
{
// The tree of 'document' and the text of the file it captures back to.
struct Instantiated
{
    ui::ControlTree tree;
    std::string text;
};

auto documentText(const serialize::UiDocument& document) -> std::expected<std::string, Error>
{
    auto text = serialize::writeUiDocument(document);
    if (!text)
        return makeError(text.error(), "cannot write the UI document");
    return std::move(*text);
}

auto canonicalText(const ui::ControlTree& tree, const reflect::TypeRegistry& types, std::uint64_t asset) -> std::expected<std::string, Error>
{
    auto saved = serialize::saveUiDocument(tree, types, asset);
    if (!saved)
        return makeError(saved.error(), "cannot capture the UI document");
    return documentText(*saved);
}

auto instantiateDocument(const serialize::UiDocument& document, const reflect::TypeRegistry& types, std::uint64_t asset) -> std::expected<Instantiated, Error>
{
    auto tree = serialize::instantiate(document, types);
    if (!tree)
        return makeError(tree.error(), "cannot instantiate the UI document");
    auto text = canonicalText(*tree, types, asset);
    if (!text)
        return std::unexpected{ text.error() };
    return Instantiated{ .tree = std::move(*tree), .text = std::move(*text) };
}
}

EditedUiDocument::EditedUiDocument(std::uint64_t asset, std::string path, ui::ControlTree tree, std::string saved) :
    m_asset{ asset },
    m_path{ std::move(path) },
    m_tree{ std::move(tree) },
    m_saved{ std::move(saved) }
{
}

auto EditedUiDocument::create(std::uint64_t asset, std::string path, const serialize::UiDocument& document, const reflect::TypeRegistry& types)
    -> std::expected<EditedUiDocument, Error>
{
    auto instantiated = instantiateDocument(document, types, asset);
    if (!instantiated)
        return std::unexpected{ instantiated.error() };
    return EditedUiDocument{ asset, std::move(path), std::move(instantiated->tree), std::move(instantiated->text) };
}

auto EditedUiDocument::fileName() const -> std::string_view
{
    const auto slash = m_path.rfind('/');
    return slash == std::string::npos ? std::string_view{ m_path } : std::string_view{ m_path }.substr(slash + 1);
}

void EditedUiDocument::markChanged()
{
    m_captured.reset();
    m_text.reset();
    m_unpublished = true;
}

auto EditedUiDocument::capture(const reflect::TypeRegistry& types) const -> std::expected<std::shared_ptr<serialize::UiDocument>, Error>
{
    if (!m_captured)
    {
        auto saved = serialize::saveUiDocument(m_tree, types, m_asset);
        if (!saved)
            return makeError(saved.error(), "cannot capture the UI document");
        m_captured = std::make_shared<serialize::UiDocument>(std::move(*saved));
    }
    return m_captured;
}

auto EditedUiDocument::text(const reflect::TypeRegistry& types) const -> std::expected<std::string, Error>
{
    if (!m_text)
    {
        const auto captured = capture(types);
        if (!captured)
            return std::unexpected{ captured.error() };
        auto written = documentText(**captured);
        if (!written)
            return std::unexpected{ written.error() };
        m_text = std::move(*written);
    }
    return *m_text;
}

auto EditedUiDocument::dirty(const reflect::TypeRegistry& types) const -> bool
{
    const auto current = text(types);
    return !current || *current != m_saved;
}

void EditedUiDocument::markSaved(std::string text)
{
    m_saved = std::move(text);
}

auto EditedUiDocument::reload(const serialize::UiDocument& document, const reflect::TypeRegistry& types) -> std::expected<void, Error>
{
    auto instantiated = instantiateDocument(document, types, m_asset);
    if (!instantiated)
        return std::unexpected{ instantiated.error() };
    m_tree = std::move(instantiated->tree);
    m_captured.reset();
    m_text = instantiated->text;
    m_saved = std::move(instantiated->text);
    m_unpublished = false;
    return {};
}

auto EditedUiDocument::revert(const reflect::TypeRegistry& types) -> std::expected<bool, Error>
{
    if (!dirty(types))
        return false;
    auto document = serialize::parseUiDocument(m_saved, types);
    if (!document)
        return makeError(document.error(), std::format("cannot read the saved text of '{}'", fileName()));
    auto tree = serialize::instantiate(*document, types);
    if (!tree)
        return makeError(tree.error(), std::format("cannot instantiate the saved text of '{}'", fileName()));
    m_tree = std::move(*tree);
    m_captured.reset();
    m_text = m_saved;
    m_unpublished = true;
    return true;
}

auto EditedUiDocuments::open(std::uint64_t asset, std::string path, const serialize::UiDocument& document, const reflect::TypeRegistry& types)
    -> std::expected<EditedUiDocument*, Error>
{
    if (auto* opened = find(asset))
        return opened;
    auto created = EditedUiDocument::create(asset, std::move(path), document, types);
    if (!created)
        return std::unexpected{ created.error() };
    return &m_documents.try_emplace(asset, std::move(*created)).first->second;
}

auto EditedUiDocuments::find(std::uint64_t asset) -> EditedUiDocument*
{
    const auto found = m_documents.find(asset);
    return found == m_documents.end() ? nullptr : &found->second;
}

auto EditedUiDocuments::find(std::uint64_t asset) const -> const EditedUiDocument*
{
    const auto found = m_documents.find(asset);
    return found == m_documents.end() ? nullptr : &found->second;
}

auto EditedUiDocuments::all() -> std::vector<EditedUiDocument*>
{
    std::vector<EditedUiDocument*> documents;
    for (auto& [asset, document] : m_documents)
        documents.push_back(&document);
    return documents;
}

auto EditedUiDocuments::dirty(const reflect::TypeRegistry& types) const -> bool
{
    return std::ranges::any_of(m_documents, [&types](const auto& entry) { return entry.second.dirty(types); });
}

auto EditedUiDocuments::unsaved(const reflect::TypeRegistry& types) -> std::vector<EditedUiDocument*>
{
    std::vector<EditedUiDocument*> documents;
    for (auto& [asset, document] : m_documents)
    {
        if (document.dirty(types))
            documents.push_back(&document);
    }
    return documents;
}

auto EditedUiDocuments::revert(const reflect::TypeRegistry& types) -> std::expected<std::vector<std::uint64_t>, Error>
{
    std::vector<std::uint64_t> reverted;
    for (auto& [asset, document] : m_documents)
    {
        auto changed = document.revert(types);
        if (!changed)
            return std::unexpected{ changed.error() };
        if (*changed)
            reverted.push_back(asset);
    }
    return reverted;
}

void ControlSelection::select(std::uint64_t document, ui::ControlId control)
{
    m_document = document;
    m_controls.assign(1, control);
    m_stamp = nextSelectionStamp();
}

void ControlSelection::add(std::uint64_t document, ui::ControlId control)
{
    if (document != m_document)
    {
        select(document, control);
        return;
    }
    std::erase(m_controls, control);
    m_controls.push_back(control);
    m_stamp = nextSelectionStamp();
}

void ControlSelection::remove(std::uint64_t document, ui::ControlId control)
{
    if (document == m_document)
        std::erase(m_controls, control);
    m_stamp = nextSelectionStamp();
}

void ControlSelection::toggle(std::uint64_t document, ui::ControlId control)
{
    if (contains(document, control))
        remove(document, control);
    else
        add(document, control);
}

void ControlSelection::assign(std::uint64_t document, std::span<const ui::ControlId> controls)
{
    m_document = document;
    m_controls.clear();
    for (const auto control : controls)
    {
        std::erase(m_controls, control);
        m_controls.push_back(control);
    }
    m_stamp = nextSelectionStamp();
}

void ControlSelection::clear()
{
    m_document = 0;
    m_controls.clear();
    m_stamp = nextSelectionStamp();
}

auto ControlSelection::contains(std::uint64_t document, ui::ControlId control) const -> bool
{
    return document == m_document && std::ranges::contains(m_controls, control);
}

auto ControlSelection::active() const -> std::optional<ui::ControlId>
{
    if (m_controls.empty())
        return std::nullopt;
    return m_controls.back();
}

void ControlSelection::prune(const ui::ControlTree& tree)
{
    std::erase_if(m_controls, [&tree](ui::ControlId control) { return !tree.find(control); });
}

auto checkControlName(const ui::Control& control, std::string_view name) -> std::expected<void, Error>
{
    if (name.empty())
        return makeError(ErrorCode::InvalidName, "a control's name can't be empty");
    if (name.contains('/'))
        return makeError(ErrorCode::InvalidName, std::format("the control name '{}' has a '/'", name));
    if (const auto* parent = control.parent())
    {
        for (const auto& sibling : parent->children())
        {
            if (sibling.get() != &control && sibling->name() == name)
                return makeError(ErrorCode::InvalidName, std::format("a sibling is named '{}' already", name));
        }
    }
    return {};
}

auto newControlId(const ui::ControlTree& tree) -> ui::ControlId
{
    ui::ControlId id;
    while (!id.isValid() || tree.find(id))
        id = ui::ControlId{ assets::AssetId::generate().value }; // A random 64-bit value, as an asset ID is
    return id;
}

auto uniqueChildName(const ui::Control& parent, std::string_view base) -> std::string
{
    // "Button 2" counts from "Button"
    if (const auto space = base.rfind(' '); space != std::string_view::npos && space > 0 && space + 1 < base.size() && std::ranges::all_of(base.substr(space + 1), [](char c) { return c >= '0' && c <= '9'; }))
    {
        base = base.substr(0, space);
    }
    const auto taken = [&parent](std::string_view name) { return std::ranges::any_of(parent.children(), [name](const auto& child) { return child->name() == name; }); };
    std::string name{ base };
    for (int number = 2; taken(name); ++number)
        name = std::format("{} {}", base, number);
    return name;
}

namespace
{
// Adds the selected controls of the subtree of 'control' that have no selected ancestor to 'roots', in tree order.
void collectSelectedRoots(const ui::Control& control, const std::unordered_set<std::uint64_t>& selected, std::vector<ui::ControlId>& roots)
{
    if (selected.contains(control.id().value))
    {
        roots.push_back(control.id());
        return;
    }
    for (const auto& child : control.children())
        collectSelectedRoots(*child, selected, roots);
}
}

auto selectedRoots(const ui::ControlTree& tree, const ControlSelection& selection) -> std::vector<ui::ControlId>
{
    std::unordered_set<std::uint64_t> selected;
    for (const auto control : selection.controls())
    {
        if (control.isValid())
            selected.insert(control.value);
    }
    std::vector<ui::ControlId> roots;
    collectSelectedRoots(tree.root(), selected, roots);
    return roots;
}

auto creatableControls(const reflect::TypeRegistry& types) -> std::vector<const reflect::TypeInfo*>
{
    std::vector<const reflect::TypeInfo*> controls;
    for (const auto* type : types.types())
    {
        if (type->category == reflect::TypeCategory::Control && type->attachment<ui::ControlFactory>())
            controls.push_back(type);
    }
    std::ranges::sort(controls, {}, &reflect::TypeInfo::name);
    return controls;
}

auto controlDropAt(float y) -> ControlDrop
{
    if (y < 0.25f)
        return ControlDrop::Before;
    return y > 0.75f ? ControlDrop::After : ControlDrop::Into;
}

auto selectedRootsBelowRoot(const ui::ControlTree& tree, const ControlSelection& selection) -> std::vector<ui::ControlId>
{
    auto below = selection;
    below.remove(selection.document(), tree.root().id());
    return selectedRoots(tree, below);
}

auto checkControlDrop(const ui::ControlTree& tree, std::span<const ui::ControlId> controls, ui::ControlId target, ControlDrop zone)
    -> std::expected<ui::ControlId, Error>
{
    const auto* targetControl = tree.find(target);
    if (!targetControl)
        return makeError(ErrorCode::MissingControl, std::format("the document has no control {:016x} to drop on", target.value));
    if (!targetControl->parent() && zone != ControlDrop::Into)
        return makeError(ErrorCode::RootControl, "nothing goes beside the root control");
    const auto& parent = zone == ControlDrop::Into ? *targetControl : *targetControl->parent();

    std::vector<const ui::Control*> dragged;
    for (const auto id : controls)
    {
        const auto* control = tree.find(id);
        if (!control)
            return makeError(ErrorCode::MissingControl, std::format("the document has no control {:016x} to move", id.value));
        if (!control->parent())
            return makeError(ErrorCode::RootControl, "the root control can't be moved");
        for (const auto* above = targetControl; above; above = above->parent())
        {
            if (above == control)
                return makeError(ui::Error{ .code = ui::ErrorCode::InvalidMove, .message = std::format("'{}' can't go into itself", control->name()) },
                    std::format("cannot move '{}'", control->name()));
        }
        dragged.push_back(control);
    }

    // The parent's children that stay and the dragged controls all end up siblings: their names must differ
    std::unordered_set<std::string_view> names;
    for (const auto& child : parent.children())
    {
        if (!std::ranges::contains(dragged, child.get()))
            names.insert(child->name());
    }
    for (const auto* control : dragged)
    {
        if (!names.insert(control->name()).second)
            return makeError(ErrorCode::InvalidName, std::format("'{}' would have two children named '{}'", parent.name(), control->name()));
    }
    return parent.id();
}

auto offsetsKeepingRect(const ui::Sides& anchors, const ui::Rect& rect, const ui::Rect& parentRect, float scale) -> ui::Sides
{
    // The layout's edge = parent edge + anchor * parent size + offset * scale, solved for the offset
    const float unit = scale > 0.0f ? scale : 1.0f;
    return ui::Sides{
        .left = (rect.left() - parentRect.left() - anchors.left * parentRect.size.x) / unit,
        .top = (rect.top() - parentRect.top() - anchors.top * parentRect.size.y) / unit,
        .right = (rect.right() - parentRect.left() - anchors.right * parentRect.size.x) / unit,
        .bottom = (rect.bottom() - parentRect.top() - anchors.bottom * parentRect.size.y) / unit,
    };
}

auto newUiDocumentPath(std::string_view folder, const std::function<bool(std::string_view path)>& taken) -> std::string
{
    const std::string prefix = folder.empty() ? std::string{} : std::format("{}/", folder);
    std::string path = std::format("{}New UI Document.ui", prefix);
    for (int number = 2; taken(path); ++number)
        path = std::format("{}New UI Document {}.ui", prefix, number);
    return path;
}

auto newUiDocumentText(std::uint64_t asset, const reflect::TypeRegistry& types) -> std::expected<std::string, Error>
{
    ui::ControlTree tree;
    auto& root = tree.root();
    root.setName("Root");
    root.setId(newControlId(tree));
    root.setAnchors(ui::AnchorPreset::FullRect);
    return canonicalText(tree, types, asset);
}
}
