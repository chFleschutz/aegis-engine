module;

#include <cassert>

module aegis.ui;
import std;
import aegis.core;
import aegis.math;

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

// Whether `control` is `ancestor` or below it through children alone, no internal child on the way
auto isChildWithin(const Control& control, const Control& ancestor) -> bool
{
    for (const Control* current = &control; current; current = current->parent())
    {
        if (current == &ancestor)
            return true;
        if (current->isInternal())
            return false;
    }
    return false;
}

// A popup found in the tree, and whether it may be open: it and its ancestors are visible and enabled, and no ancestor
// is a closed popup
struct FoundPopup
{
    Popup* popup{ nullptr };
    bool available{ false };
};

// Every popup at or below `control`, in tree order
void findPopups(Control& control, bool available, std::vector<FoundPopup>& found)
{
    available = available && control.visible() && !control.disabled();
    if (auto* popup = dynamic_cast<Popup*>(&control))
    {
        found.push_back(FoundPopup{ .popup = popup, .available = available });
        available = available && popup->isOpen();
    }
    control.forEachChild([&](Control& child) { findPopups(child, available, found); });
}

// The first control at or below `control`, in tree order, that `accept` takes; null for none
auto findControl(Control& control, const auto& accept) -> Control*
{
    if (accept(control))
        return &control;
    Control* found = nullptr;
    control.forEachChild([&](Control& child) {
        if (!found)
            found = findControl(child, accept);
    });
    return found;
}
}

void ControlTree::drawSubtree(const Control& control, DrawList& list)
{
    const bool clips = control.clipChildren();
    if (clips)
        list.pushClip(control.rect());
    control.draw(list);
    // A second clip only for a control that cuts its children to less than its own rectangle
    const Rect childClip = control.childClip();
    const bool cutsChildren = clips && childClip != control.rect();
    if (cutsChildren)
        list.pushClip(childClip);
    control.forEachChild([&list](const Control& child) {
        // An open popup draws after the whole tree
        if (child.shown() && !child.isOpenPopup())
            drawSubtree(child, list);
    });
    if (cutsChildren)
        list.popClip();
    control.drawOverChildren(list);
    if (clips)
        list.popClip();
}

namespace
{
// What setDefaultFont gave; empty until a host gives one
auto hostFont() -> assets::AssetRef<Font>&
{
    static assets::AssetRef<Font> font;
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
    return hostFont().shared();
}

auto ControlTree::defaultFontAsset() -> assets::AssetRef<Font>
{
    return hostFont();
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
    updatePopups();
    if (targetSize.x <= 0.0f || targetSize.y <= 0.0f || !m_root->visible())
        return;
    m_scale = scaleFactor(m_settings, targetSize, contentScale);
    m_root->updateMinimumSizes();
    m_root->m_rect = Rect{ .position = {}, .size = targetSize };
    m_root->layoutChildren(m_scale);
    placePopups();
    // A wrapping label measures at the width the placement gave it; its height follows its width but its width never
    // follows its height, so a second placement settles
    if (m_root->updateMinimumSizes())
    {
        m_root->layoutChildren(m_scale);
        placePopups();
    }
}

void ControlTree::placePopups()
{
    for (const OpenPopup& open : m_popups)
        placePopup(*open.popup);
}

void ControlTree::placePopup(Popup& popup)
{
    const math::Float2 minimum = popup.m_minimumSize * m_scale;
    const math::Float2 size{ std::max(minimum.x, popup.m_anchor.size.x), minimum.y };
    popup.m_rect = popupRect(popup.m_anchor, size, m_root->m_rect);
    popup.layoutChildren(m_scale);
}

auto ControlTree::topmostPopup() -> const Popup*
{
    if (m_popups.empty())
        return nullptr;
    const OpenPopup& top = m_popups.back();
    // Compared before it is read: a hook may have removed and freed it
    const bool held = findControl(*m_root, [&top](const Control& control) { return &control == top.popup; }) != nullptr;
    if (!held || !top.popup->isOpen() || top.popup->m_order != top.order)
        updatePopups();
    return m_popups.empty() ? nullptr : m_popups.back().popup;
}

void ControlTree::draw(DrawList& list) const
{
    list.setScale(m_scale);
    if (!m_root->shown())
        return;
    drawSubtree(*m_root, list);

    // The open popups the tree has taken in, through shown controls only: a popup removed or hidden since stays out
    std::vector<const Popup*> popups;
    const auto collect = [&popups](this const auto& self, const Control& control) -> void {
        control.forEachChild([&](const Control& child) {
            if (!child.shown())
                return;
            if (const auto* popup = dynamic_cast<const Popup*>(&child); popup && popup->m_order != 0)
                popups.push_back(popup);
            self(child);
        });
    };
    collect(*m_root);
    std::ranges::sort(popups, std::less{}, [](const Popup* popup) { return popup->m_order; });
    for (const Popup* popup : popups)
    {
        list.pushClip(popup->rect());
        drawSubtree(*popup, list);
        list.popClip();
    }
}

auto ControlTree::contains(const Control& control) const -> bool
{
    return isChildWithin(control, *m_root);
}

auto ControlTree::canFocus(const Control& control) const -> bool
{
    if (!isWithin(control, *m_root) || control.disabled() || control.focusMode() == FocusMode::None)
        return false;
    for (const Control* each = &control; each; each = each->parent())
    {
        if (!each->shown())
            return false;
    }
    return true;
}

void ControlTree::focusOnly(Control* control)
{
    const auto clear = [](this const auto& self, Control& each) -> void {
        each.m_focused = false;
        each.forEachChild(self);
    };
    clear(*m_root);
    if (control)
        control->m_focused = true;
}

void ControlTree::updatePopups()
{
    std::vector<FoundPopup> found;
    findPopups(*m_root, true, found);
    for (const FoundPopup& each : found)
    {
        if (each.popup->isOpen() && !each.available)
            each.popup->close();
    }
    const auto stillOpen = [&found](const OpenPopup& open) -> Popup* {
        const auto at = std::ranges::find(found, open.popup, &FoundPopup::popup);
        return at != found.end() && at->popup->isOpen() && at->popup->m_order == open.order ? at->popup : nullptr;
    };

    // Those closed or removed since, the topmost first, so the focus ends where the lowest of them found it
    bool closed = false;
    for (std::size_t i = m_popups.size(); i-- > 0;)
    {
        if (stillOpen(m_popups[i]))
            continue;
        const auto at = std::ranges::find(found, m_popups[i].popup, &FoundPopup::popup);
        returnFocus(m_popups[i], at != found.end() ? at->popup : nullptr);
        m_popups.erase(m_popups.begin() + static_cast<std::ptrdiff_t>(i));
        closed = true;
    }
    if (closed)
        m_lastPress = {};

    // Those opened since, in tree order
    for (const FoundPopup& each : found)
    {
        Popup& popup = *each.popup;
        if (!popup.isOpen() || std::ranges::any_of(m_popups, [&](const OpenPopup& open) { return stillOpen(open) == &popup; }))
            continue;
        popup.m_order = ++m_openOrder;
        const Control* before = focused();
        m_popups.push_back(OpenPopup{ .popup = &popup, .order = popup.m_order, .focusBefore = before, .focusBeforeId = before ? before->id() : ControlId{} });
        // Placed now, at the last layout's scale, so input before the next layout hits it where it shows
        if (m_root->m_rect.size.x > 0.0f && m_root->m_rect.size.y > 0.0f)
        {
            popup.updateMinimumSizes();
            placePopup(popup);
        }
        Control* first = findControl(popup, [this](const Control& control) { return control.focusMode() == FocusMode::All && canFocus(control); });
        if (first)
            focusOnly(first);
    }
}

void ControlTree::closePopups(std::size_t keep)
{
    while (m_popups.size() > keep)
    {
        const OpenPopup closing = m_popups.back();
        m_popups.pop_back();
        closing.popup->close();
        returnFocus(closing, closing.popup);
    }
    // A popup's controls may be freed once it closes: no press counts on from one
    m_lastPress = {};
}

void ControlTree::returnFocus(const OpenPopup& closed, const Popup* popup)
{
    // Only a focus in the popup or nowhere goes back: one a script moved elsewhere stays
    const Control* current = focused();
    if (current && !(popup && isWithin(*current, *popup)))
        return;
    Control* before = closed.focusBefore ? findControl(*m_root, [&closed](const Control& control) { return &control == closed.focusBefore; }) : nullptr;
    if (before && before->id() == closed.focusBeforeId && canFocus(*before))
        focusOnly(before);
    else if (current)
        focusOnly(nullptr);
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
