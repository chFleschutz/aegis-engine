module aegis.editor;
import std;
import aegis.core;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;

namespace aegis::editor
{
auto formatChannels(rhi::Format format) -> render_passes::InspectChannels
{
    using Channels = render_passes::InspectChannels;
    switch (format)
    {
    case rhi::Format::Unknown: return Channels::None;
    case rhi::Format::R8_UNORM:
    case rhi::Format::R16_UNORM:
    case rhi::Format::R32_SFLOAT:
    case rhi::Format::D32_SFLOAT:
    case rhi::Format::D24_UNORM_S8_UINT:
    case rhi::Format::D32_SFLOAT_S8_UINT: return Channels::Red;
    case rhi::Format::RG8_UNORM:
    case rhi::Format::RG16_UNORM:
    case rhi::Format::RG16_SFLOAT:
    case rhi::Format::RG32_SFLOAT: return Channels::Red | Channels::Green;
    case rhi::Format::B10G11R11_UFLOAT:
    case rhi::Format::RGB32_SFLOAT: return Channels::Rgb;
    case rhi::Format::RGBA8_UNORM:
    case rhi::Format::RGBA8_SRGB:
    case rhi::Format::BGRA8_UNORM:
    case rhi::Format::BGRA8_SRGB:
    case rhi::Format::RGB10A2_UNORM:
    case rhi::Format::RGBA16_UNORM:
    case rhi::Format::RGBA16_SFLOAT:
    case rhi::Format::RGBA32_SFLOAT: return Channels::Rgb | Channels::Alpha;
    }
    return Channels::None;
}

auto channelSwizzle(render_passes::InspectChannels shown) -> rhi::Swizzle
{
    using Channels = render_passes::InspectChannels;
    using Component = rhi::ComponentSwizzle;
    const auto grey = [](Component component) { return rhi::Swizzle{ component, component, component, Component::One }; };
    if (shown == Channels::Red)
        return grey(Component::Red);
    if (shown == Channels::Green)
        return grey(Component::Green);
    if (shown == Channels::Blue)
        return grey(Component::Blue);
    if (shown == Channels::Alpha)
        return grey(Component::Alpha);
    const auto component = [shown](Channels channel, Component read, Component hidden) { return core::hasFlag(shown, channel) ? read : hidden; };
    return {
        .r = component(Channels::Red, Component::Red, Component::Zero),
        .g = component(Channels::Green, Component::Green, Component::Zero),
        .b = component(Channels::Blue, Component::Blue, Component::Zero),
        .a = component(Channels::Alpha, Component::Alpha, Component::One),
    };
}

void resetInspection(render_passes::TextureInspection& inspection, rhi::Format format)
{
    const bool depth = format == rhi::Format::D32_SFLOAT || format == rhi::Format::D24_UNORM_S8_UINT || format == rhi::Format::D32_SFLOAT_S8_UINT;
    const auto channels = formatChannels(format) & render_passes::InspectChannels::Rgb;
    inspection.mip = 0;
    inspection.layer = 0;
    inspection.channels = channels == render_passes::InspectChannels::None ? render_passes::InspectChannels::Rgb : channels;
    inspection.rangeMin = 0.0f;
    inspection.rangeMax = depth ? 0.1f : 1.0f;
}

auto mipExtent(rhi::Extent2D extent, std::uint32_t mip) -> rhi::Extent2D
{
    const auto halved = [mip](std::uint32_t size) { return mip >= 32 ? 1u : std::max(size >> mip, 1u); };
    return { halved(extent.x), halved(extent.y) };
}

auto texelAt(float u, float v, rhi::Extent2D extent) -> std::array<std::uint32_t, 2>
{
    const auto texel = [](float at, std::uint32_t size) {
        const float position = std::clamp(at, 0.0f, 1.0f) * static_cast<float>(size);
        return std::min(static_cast<std::uint32_t>(position), std::max(size, 1u) - 1);
    };
    return { texel(u, extent.x), texel(v, extent.y) };
}

void TexturePreview::inspect(std::string_view name)
{
    if (name == m_inspection.name)
        return;
    m_inspection.name = name;
    ++m_revision;
}

void TexturePreview::clear()
{
    if (!inspecting())
        return;
    m_inspection.name.clear();
    m_settingsFor.clear(); // Inspected again, a texture starts at its format's settings
    ++m_revision;
}

auto TexturePreview::state() const -> State
{
    if (!inspecting())
        return State::None;
    if (m_builtName != m_inspection.name)
        return State::Pending;
    return m_built;
}

void TexturePreview::declare(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const render_passes::ViewContext& view)
{
    if (view.name != render_passes::names::mainView)
        return;
    m_builtName = m_inspection.name;
    if (!inspecting())
    {
        m_built = State::None;
        return;
    }
    const auto& declarations = graph.declarations();
    if (!render_passes::TextureInspectPass::canInspect(declarations, m_inspection.name))
    {
        m_built = declarations.find(m_inspection.name) ? State::Uninspectable : State::Missing;
        return;
    }
    if (m_settingsFor != m_inspection.name)
    {
        const auto source = *declarations.find(m_inspection.name);
        resetInspection(m_inspection, std::get<render_graph::TextureDesc>(declarations.entries()[source.index].info).format);
        m_settingsFor = m_inspection.name;
    }
    graph.add<render_passes::TextureInspectPass>(m_inspection, desc);
    m_built = State::Shown;
}
}
