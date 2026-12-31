module;

#include <imgui.h>
#include <imgui_internal.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.asset_library;
import aegis.assets;
import aegis.core;
import aegis.math;
import aegis.render_passes;
import aegis.rhi;
import :import_settings;
import :panels;
import :texture_preview;
import :theme;
import :widgets;

namespace aegis::editor
{
namespace
{
using Channels = render_passes::InspectChannels;

constexpr float wheelZoom{ 1.2f };      // The zoom's factor per notch of the mouse wheel
constexpr float checkerCell{ 8.0f };    // The checkerboard's cells, times theme::scale()
constexpr float minCanvasLines{ 6.0f }; // The image's least height in lines: a shorter window scrolls to it
constexpr std::uint64_t megabyte{ 1024 * 1024 };

// The GPU memory a texture takes: a small one in kilobytes, which formatMegabytes would show as 0.0 MB.
auto formatMemory(std::uint64_t bytes) -> std::string
{
    return bytes < megabyte ? std::format("{:.1f} KB", static_cast<double>(bytes) / 1024.0) : formatMegabytes(bytes);
}

// A checkerboard over the rectangle from 'min' to 'max', its cells counted from 'origin'.
void drawCheckerboard(ImDrawList& list, ImVec2 origin, ImVec2 min, ImVec2 max)
{
    list.AddRectFilled(min, max, theme::packed(theme::checkerDark));
    const float cell = checkerCell * theme::scale();
    const ImU32 light = theme::packed(theme::checkerLight);
    const int firstColumn = static_cast<int>(std::floor((min.x - origin.x) / cell));
    const int firstRow = static_cast<int>(std::floor((min.y - origin.y) / cell));
    for (int row = firstRow; origin.y + static_cast<float>(row) * cell < max.y; ++row)
    {
        const float top = origin.y + static_cast<float>(row) * cell;
        for (int column = firstColumn + ((firstColumn + row) & 1); origin.x + static_cast<float>(column) * cell < max.x; column += 2)
        {
            const float left = origin.x + static_cast<float>(column) * cell;
            list.AddRectFilled({ std::max(left, min.x), std::max(top, min.y) }, { std::min(left + cell, max.x), std::min(top + cell, max.y) }, light);
        }
    }
}

// How far the button that holds the active item dragged since the last call: nothing until it passes ImGui's drag
// threshold, so a click with an unsteady hand moves nothing. Another button held meanwhile doesn't count.
auto takeDrag() -> ImVec2
{
    const int button = ImGui::GetCurrentContext()->ActiveIdMouseButton;
    if (button < 0 || !ImGui::IsMouseDragging(button)) // Below 0: activated by the keyboard
        return {};
    const auto delta = ImGui::GetMouseDragDelta(button);
    ImGui::ResetMouseDragDelta(button);
    return delta;
}

// The editor of one texture, a file or one embedded in a model: its image, zoomed and panned, with its mips and channels
// to pick, and its size, format and memory. It draws the loaded texture's image through a view of its own, which picks
// the mip and the channels, so the frame graph has no part in it. Its colors are those a shader samples, encoded for the
// display: a texture read as sRGB looks as in an image viewer, one read as linear data brighter. Its color space is edited
// in the import settings of its file, the model for an embedded one: Save writes them and reimports it.
class TextureEditor final : public AssetEditor
{
public:
    TextureEditor(std::size_t root, std::string path, std::string key, assets::AssetRef<assets::Texture> ref) :
        AssetEditor{ ref.id().value },
        m_root{ root },
        m_path{ std::move(path) },
        m_key{ std::move(key) },
        m_ref{ std::move(ref) }
    {
    }
    TextureEditor(const TextureEditor&) = delete;
    TextureEditor(TextureEditor&&) = delete;
    ~TextureEditor() override { freeView(); } // At shutdown nothing else runs

    auto operator=(const TextureEditor&) -> TextureEditor& = delete;
    auto operator=(TextureEditor&&) -> TextureEditor& = delete;

    [[nodiscard]] auto icon() const -> const char* override { return theme::icons::texture; }

    [[nodiscard]] auto title(const EditorContext&) const -> std::string override
    {
        const auto file = m_path.substr(m_path.rfind('/') + 1); // The whole path without a '/': npos + 1 is 0
        return m_key.empty() ? file : std::format("{} · {}", file, m_key);
    }

    // An embedded texture's for its own setting only, not for the model's others
    [[nodiscard]] auto dirty(const EditorContext& editor) const -> bool override
    {
        const auto* document = editor.importSettings().find(m_file.value);
        return document && document->dirty(m_key);
    }

    void draw(EditorContext& editor, FrameContext& frame) override
    {
        if (!followFile(frame))
        {
            const bool fileGone = m_key.empty() || !projectDatabase(frame.assets).find(m_root, m_path);
            drawWarning(fileGone ? std::format("'{}' is no longer in the project", m_path)
                                 : std::format("'{}' no longer has the texture {}", m_path, m_key));
        }

        if (m_ref.state() == assets::AssetState::Pending)
        {
            freeView();
            ImGui::TextDisabled("Loading the texture...");
            return;
        }
        const auto* texture = m_ref.get();
        if (m_ref.state() == assets::AssetState::Failed || !texture)
        {
            // The slot holds the checker fallback, which would pass for the texture
            freeView();
            drawWarning(std::format("The texture did not load: {}", m_ref.slot() ? m_ref.slot()->message : "it has no slot"));
            drawImportSettings(editor, frame);
            return;
        }

        auto& device = frame.frameGraph.pool().device();
        const auto& image = device.get(texture->image());
        const rhi::Extent2D extent{ image.extent().x, image.extent().y };
        const auto channels = formatChannels(image.format());
        if (m_mip) // A reload can bring fewer mips
            m_mip = std::min(*m_mip, image.mipLevels() - 1);
        drawToolbar(extent, image.mipLevels(), channels);
        drawInfo(image, extent);
        drawImportSettings(editor, frame);
        drawImage(frame, device, *texture, extent, image.mipLevels(), m_channels & channels);
    }

    // The window closes or is hidden: a texture costs nothing until it shows again. A hidden one's tab still shows its name.
    void finishEdits(EditorContext&, FrameContext& frame) override
    {
        freeView();
        followFile(frame);
    }

private:
    // What the view shows of which image; it is made again when one of them changes.
    struct ViewKey
    {
        rhi::ImageHandle image;
        std::optional<std::uint32_t> mip;
        Channels channels;

        [[nodiscard]] auto operator==(const ViewKey&) const -> bool = default;
    };

    // Takes the file's name from the project, since it may have moved, which keeps the ID; false when it is gone.
    auto followFile(FrameContext& frame) -> bool
    {
        const auto* entry = projectDatabase(frame.assets).find(m_ref.id());
        if (!entry)
            return false;
        m_root = entry->root;
        m_path = entry->path;
        m_key = entry->key;
        m_file = m_key.empty() ? m_ref.id() : projectDatabase(frame.assets).find(m_root, m_path).value_or(assets::AssetId{});
        return true;
    }

    static void drawWarning(const std::string& text)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::warning);
        ImGui::TextWrapped("%s", text.c_str());
        ImGui::PopStyleColor();
    }

    // The mip, Fit, 1:1 and the zoom, and below them a toggle per channel in 'has'.
    void drawToolbar(rhi::Extent2D extent, std::uint32_t mips, Channels has)
    {
        const auto mipLabel = [&](std::uint32_t mip) {
            const auto size = mipExtent(extent, mip);
            return std::format("Mip {} ({} × {})", mip, size.x, size.y);
        };
        // Room for mip 0, the longest label, and the arrow
        ImGui::SetNextItemWidth(ImGui::CalcTextSize(mipLabel(0).c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f + ImGui::GetFrameHeight());
        if (ImGui::BeginCombo("##mip", m_mip ? mipLabel(*m_mip).c_str() : "Auto"))
        {
            if (ImGui::Selectable("Auto", !m_mip))
                m_mip.reset();
            for (std::uint32_t mip = 0; mip < mips; ++mip)
            {
                if (ImGui::Selectable(mipLabel(mip).c_str(), m_mip == mip))
                    m_mip = mip;
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("The mip shown; Auto picks them by the zoom, as in a scene");

        ImGui::SameLine();
        if (ImGui::Button("Fit"))
            m_zoom.fit();
        ImGui::SetItemTooltip("The whole texture in the window");
        ImGui::SameLine();
        if (ImGui::Button("1:1"))
            m_zoom.showActualSize();
        ImGui::SetItemTooltip("A pixel per texel of mip 0");
        ImGui::SameLine();
        ImGui::Text("%.0f%%", static_cast<double>(m_zoom.zoom()) * 100.0);

        // A row of their own: the window docks too narrow for one
        bool first = true;
        for (const auto& [label, channel] : { std::pair{ "R", Channels::Red }, std::pair{ "G", Channels::Green }, std::pair{ "B", Channels::Blue }, std::pair{ "A", Channels::Alpha } })
        {
            if (!core::hasFlag(has, channel))
                continue;
            if (!std::exchange(first, false))
                ImGui::SameLine();
            bool on = core::hasFlag(m_channels, channel);
            if (ImGui::Checkbox(label, &on))
                m_channels = on ? m_channels | channel : m_channels & ~channel;
        }
    }

    void drawInfo(const rhi::Image& image, rhi::Extent2D extent) const
    {
        auto info = std::format("{} × {}, {}, {} mip{}, {}", extent.x, extent.y, rhi::formatName(image.format()), image.mipLevels(),
            image.mipLevels() == 1 ? "" : "s", formatMemory(image.memorySize()));
        if (m_key.empty())
            info += image.format() == rhi::Format::RGBA8_SRGB ? ", sRGB" : ", not sRGB";
        ImGui::PushStyleColor(ImGuiCol_Text, theme::textMuted);
        ImGui::TextWrapped("%s", info.c_str());
        ImGui::PopStyleColor();
    }

    void drawImportSettings(EditorContext& editor, FrameContext& frame) const
    {
        const auto* document = openImportSettings(editor, frame, m_file.value);
        if (!document || !beginImportSettings(*document))
            return;
        drawColorSpaceRow(editor, *document, m_key, "Color Space",
            m_key.empty() ? "How the pixels are read: as colors (sRGB), or as data such as normals and roughness (Linear). Default is sRGB"
                          : "How the pixels are read: as colors (sRGB), or as data such as normals and roughness (Linear). Default is what the "
                            "model's materials use it for");
        endImportSettings();
    }

    // The image in the window's space left, which takes the mouse: the wheel zooms around the cursor, a drag pans.
    void drawImage(FrameContext& frame, rhi::Device& device, const assets::Texture& texture, rhi::Extent2D extent, std::uint32_t mips, Channels channels)
    {
        const ImVec2 space = ImGui::GetContentRegionAvail();
        const ImVec2 size{ std::max(space.x, 1.0f), std::max(space.y, ImGui::GetTextLineHeightWithSpacing() * minCanvasLines) };
        const ImVec2 min = ImGui::GetCursorScreenPos();
        const ImVec2 max{ min.x + size.x, min.y + size.y };
        ImGui::InvisibleButton("##image", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY); // The window doesn't scroll too
        const bool visible = ImGui::IsItemVisible();
        const bool hovered = ImGui::IsItemHovered();
        const bool dragged = ImGui::IsItemActive();
        const auto& io = ImGui::GetIO();

        m_zoom.update({ size.x, size.y }, { static_cast<float>(extent.x), static_cast<float>(extent.y) });
        if (dragged)
        {
            const auto delta = takeDrag();
            m_zoom.pan({ delta.x, delta.y });
        }
        if (hovered && io.MouseWheel != 0.0f)
            m_zoom.zoomAround({ io.MousePos.x - min.x, io.MousePos.y - min.y }, std::pow(wheelZoom, io.MouseWheel));

        const auto drawFailure = [&](const std::string& error) {
            ImGui::GetWindowDrawList()->AddText(min, theme::packed(theme::warning), std::format("The texture can't be shown: {}", error).c_str());
        };
        if (const auto view = updateView(device, texture.image(), mips, channels); !view)
        {
            drawFailure(describe(view.error()));
            return;
        }

        const auto rect = m_zoom.rect();
        // On whole pixels, so 1:1 is sharp
        const ImVec2 imageMin{ std::round(min.x + rect.min.x), std::round(min.y + rect.min.y) };
        // At least a pixel, or a very flat texture shows nothing
        const ImVec2 imageSize{ std::max(rect.size.x, 1.0f), std::max(rect.size.y, 1.0f) };
        const ImVec2 imageMax{ imageMin.x + imageSize.x, imageMin.y + imageSize.y };
        const std::uint32_t mip = m_mip.value_or(0);
        const auto shownExtent = mipExtent(extent, mip);
        // A texel larger than a pixel shows as it is; Auto's is mip 0's, which is the one sampled then
        const bool magnified = rect.size.x > static_cast<float>(shownExtent.x) || rect.size.y > static_cast<float>(shownExtent.y);
        const auto filter = magnified ? rhi::Filter::Nearest : rhi::Filter::Linear;

        auto& list = *ImGui::GetWindowDrawList();
        list.PushClipRect(min, max, true);
        const bool blended = core::hasFlag(channels, Channels::Alpha) && channels != Channels::Alpha;
        const ImVec2 clippedMin{ std::max(imageMin.x, min.x), std::max(imageMin.y, min.y) };
        const ImVec2 clippedMax{ std::min(imageMax.x, max.x), std::min(imageMax.y, max.y) };
        if (blended && visible)
            drawCheckerboard(list, min, clippedMin, clippedMax);
        std::expected<void, EngineError> drawn;
        if (channels == Channels::Alpha) // Coverage, not a color: no color space applies to it
        {
            if (const auto shown = frame.presentation.uiTexture(*m_view, filter))
                list.AddImage(ImTextureRef{ shown }, imageMin, imageMax);
        }
        else
            drawn = frame.presentation.drawLinearImage(*m_view, filter, { imageMin.x, imageMin.y }, { imageMax.x, imageMax.y });
        list.PopClipRect();
        if (!drawn)
        {
            drawFailure(describe(drawn.error()));
            return;
        }
        if (visible)
            markShown();

        const ImVec2 mouse = io.MousePos;
        if (hovered && !dragged && mouse.x >= imageMin.x && mouse.x < imageMax.x && mouse.y >= imageMin.y && mouse.y < imageMax.y)
        {
            const auto texel = texelAt((mouse.x - imageMin.x) / imageSize.x, (mouse.y - imageMin.y) / imageSize.y, shownExtent);
            ImGui::SetTooltip("Texel %u, %u of mip %u (%u × %u)", texel[0], texel[1], mip, shownExtent.x, shownExtent.y);
        }
    }

    // Makes the view of what is picked, unless it is there already.
    auto updateView(rhi::Device& device, rhi::ImageHandle image, std::uint32_t mips, Channels channels) -> std::expected<void, rhi::Error>
    {
        const ViewKey key{ .image = image, .mip = m_mip, .channels = channels };
        if (m_view && m_viewKey == key)
            return {};
        freeView();
        auto view = device.createImageView(image,
            rhi::ImageView::Desc{
                .name = "Texture Editor",
                .range = { .baseMipLevel = m_mip.value_or(0), .mipLevelCount = m_mip ? 1 : mips },
                .usage = rhi::ImageUsage::Sampled,
                .swizzle = channelSwizzle(channels),
            });
        if (!view)
            return std::unexpected{ view.error() };
        m_device = &device;
        m_view = *view;
        m_viewKey = key;
        return {};
    }

    // Frames in flight may still show it: the device keeps it until they are done, and the presentation drops its
    // registration, which no frame asks for any more.
    void freeView()
    {
        if (m_view)
            m_device->free(*m_view);
        m_view.reset();
        m_viewKey.reset();
    }

    std::size_t m_root;     // The content root the file is in
    std::string m_path;     // The file's, as of the last frame
    std::string m_key;      // The part's sub-asset key; empty for a texture file
    assets::AssetId m_file; // The file's main asset, whose import settings it edits: the texture itself, or the model
    assets::AssetRef<assets::Texture> m_ref;
    ImageZoom m_zoom;
    std::optional<std::uint32_t> m_mip;                     // None is Auto, the whole chain
    Channels m_channels{ Channels::Rgb | Channels::Alpha }; // Of those the format has
    rhi::Device* m_device{ nullptr };                       // Of m_view; it outlives the shell and its windows
    std::optional<rhi::ImageViewHandle> m_view;
    std::optional<ViewKey> m_viewKey;
};
}

auto makeTextureEditor(const assets::AssetEntry& entry, EditorContext&, FrameContext& frame) -> std::expected<std::unique_ptr<AssetEditor>, Error>
{
    // Copied first: the request may load a model, which moves the database's entries
    const auto root = entry.root;
    auto path = entry.path;
    auto key = entry.key;
    return std::make_unique<TextureEditor>(root, std::move(path), std::move(key), frame.assets.request<assets::Texture>(entry.id));
}
}
