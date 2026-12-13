module;

#include <cassert>

module aegis.ui;
import std;
import aegis.core;
import aegis.math;
import aegis.paths;

namespace aegis::ui
{
namespace
{
// Whether `control` is `ancestor` or below it
auto isWithin(const Control& control, const Control& ancestor) -> bool
{
    for (const Control* current = &control; current; current = current->parent())
    {
        if (current == &ancestor)
            return true;
    }
    return false;
}

// Adds `control` and its visible subtree to `list`
void drawControl(const Control& control, DrawList& list)
{
    if (control.clipChildren())
        list.pushClip(control.rect());
    control.draw(list);
    for (const auto& child : control.children())
    {
        if (child->visible())
            drawControl(*child, list);
    }
    if (control.clipChildren())
        list.popClip();
}

// The engine content's Inter, or null after logging why it can't be read
auto loadDefaultFont() -> std::shared_ptr<Font>
{
    const std::filesystem::path path = paths::content() / "fonts/Inter-Regular.ttf";
    std::ifstream file{ path, std::ios::binary };
    if (!file)
    {
        log::warn("ui: the default font {} can't be opened, so text shows nothing", path.string());
        return nullptr;
    }
    std::vector<std::byte> bytes;
    for (auto it = std::istreambuf_iterator<char>{ file }; it != std::istreambuf_iterator<char>{}; ++it)
        bytes.push_back(static_cast<std::byte>(*it));
    auto font = Font::create(std::move(bytes));
    if (!font)
    {
        log::warn("ui: the default font {} can't be read, so text shows nothing: {}", path.string(), describe(font.error()));
        return nullptr;
    }
    return *std::move(font);
}
}

namespace
{
// What setDefaultFont gave; empty for the font read from the content
auto hostFont() -> assets::AssetRef<Font>&
{
    static assets::AssetRef<Font> font;
    return font;
}

// Read the first time a tree needs it without a host's font
auto contentFont() -> const std::shared_ptr<Font>&
{
    static const std::shared_ptr<Font> font = loadDefaultFont();
    return font;
}

// Built when first asked for, and again after setDefaultFont
auto defaultThemeStorage() -> std::optional<Theme>&
{
    static std::optional<Theme> theme;
    return theme;
}
}

auto ControlTree::defaultFont() -> std::shared_ptr<Font>
{
    if (auto font = hostFont().shared())
        return font;
    return contentFont();
}

auto ControlTree::defaultFontAsset() -> assets::AssetRef<Font>
{
    if (hostFont())
        return hostFont();
    return assets::AssetRef<Font>::ready(assets::AssetId{}, contentFont());
}

void ControlTree::setDefaultFont(assets::AssetRef<Font> font)
{
    hostFont() = std::move(font);
    defaultThemeStorage().reset();
}

auto ControlTree::defaultTheme() -> const Theme&
{
    auto& theme = defaultThemeStorage();
    if (!theme)
        theme = makeDefaultTheme();
    return *theme;
}

auto scaleFactor(const ScaleSettings& settings, math::Float2 targetSize, float contentScale) -> float
{
    switch (settings.mode)
    {
    case ScaleMode::ReferenceResolution:
    {
        const math::Float2 reference = settings.referenceSize;
        if (reference.x <= 0.0f || reference.y <= 0.0f || targetSize.x <= 0.0f || targetSize.y <= 0.0f)
            return 1.0f;
        const float match = std::clamp(settings.match, 0.0f, 1.0f);
        const float width = std::log2(targetSize.x / reference.x);
        const float height = std::log2(targetSize.y / reference.y);
        return std::exp2(std::lerp(width, height, match));
    }
    case ScaleMode::Dpi:
        return contentScale > 0.0f ? contentScale : 1.0f;
    }
    return 1.0f;
}

ControlTree::ControlTree(std::unique_ptr<Control> root, const ScaleSettings& settings) :
    m_root(std::move(root)),
    m_settings(settings)
{
    assert(m_root && !m_root->parent() && "a control tree needs a root without a parent");
}

auto ControlTree::find(ControlId id) -> Control*
{
    return const_cast<Control*>(std::as_const(*this).find(id));
}

auto ControlTree::find(ControlId id) const -> const Control*
{
    if (!id.isValid())
        return nullptr;
    std::vector<const Control*> pending{ m_root.get() };
    while (!pending.empty())
    {
        const Control* control = pending.back();
        pending.pop_back();
        if (control->id() == id)
            return control;
        const auto children = control->children();
        for (auto child = children.rbegin(); child != children.rend(); ++child)
            pending.push_back(child->get());
    }
    return nullptr;
}

auto ControlTree::find(std::string_view path) -> Control*
{
    return const_cast<Control*>(std::as_const(*this).find(path));
}

auto ControlTree::find(std::string_view path) const -> const Control*
{
    const Control* current = m_root.get();
    if (path.empty())
        return current;
    for (const auto part : std::views::split(path, '/'))
    {
        const std::string_view name{ part.begin(), part.end() };
        if (name.empty())
            return nullptr;
        const auto children = current->children();
        const auto child = std::ranges::find_if(children, [name](const std::unique_ptr<Control>& c) { return c->name() == name; });
        if (child == children.end())
            return nullptr;
        current = child->get();
    }
    return current;
}

void ControlTree::layout(math::Float2 targetSize, float contentScale)
{
    if (targetSize.x <= 0.0f || targetSize.y <= 0.0f || !m_root->visible())
        return;
    m_scale = scaleFactor(m_settings, targetSize, contentScale);
    m_root->updateMinimumSizes();
    m_root->m_rect = Rect{ .position = {}, .size = targetSize };
    m_root->layoutChildren(m_scale);
    // A wrapping label measures at the width the placement gave it; its height follows its width but its width never
    // follows its height, so a second placement settles
    if (m_root->updateMinimumSizes())
        m_root->layoutChildren(m_scale);
}

void ControlTree::draw(DrawList& list) const
{
    list.setScale(m_scale);
    if (m_root->visible())
        drawControl(*m_root, list);
}

auto ControlTree::contains(const Control& control) const -> bool
{
    return isWithin(control, *m_root);
}

auto ControlTree::moveControl(Control& control, Control& newParent, std::optional<std::size_t> index) -> std::expected<void, Error>
{
    if (!contains(control))
        return makeError(ErrorCode::NotInTree, std::format("control '{}' is not in this tree", control.name()));
    if (!contains(newParent))
        return makeError(ErrorCode::NotInTree, std::format("the new parent '{}' is not in this tree", newParent.name()));
    if (&control == m_root.get())
        return makeError(ErrorCode::InvalidMove, "the root control has no parent to move from");
    if (isWithin(newParent, control))
        return makeError(ErrorCode::InvalidMove, std::format("control '{}' cannot move into itself or its subtree", control.name()));

    std::unique_ptr<Control> moved = control.parent()->detachChild(control);
    newParent.insertChild(index.value_or(newParent.children().size()), std::move(moved));
    return {};
}
}
