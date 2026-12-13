export module aegis.ui.render:glyph_atlas_images;
import std;
import aegis.render_graph;
import aegis.rhi;
import aegis.ui;

export namespace aegis::ui
{
// The GPU image of one font's glyph atlas.
struct AtlasImage
{
    rhi::SampledImageDescriptor descriptor{ 0 };
    // The atlas's size when it was uploaded, which glyph rectangles turn into uv by
    std::int32_t width{ 0 };
    std::int32_t height{ 0 };
};

// The R8 images of the glyph atlases the canvases draw with, one per font, shared by every view's canvas pass. Each
// font is held weakly: its image goes once the font is freed. The host owns one beside its CanvasSource, and frees it
// before the device.
class GlyphAtlasImages
{
public:
    GlyphAtlasImages() = default;
    GlyphAtlasImages(const GlyphAtlasImages&) = delete;
    GlyphAtlasImages(GlyphAtlasImages&&) = delete;
    ~GlyphAtlasImages();

    auto operator=(const GlyphAtlasImages&) -> GlyphAtlasImages& = delete;
    auto operator=(GlyphAtlasImages&&) -> GlyphAtlasImages& = delete;

    // Gives every font that 'drawLists' draw glyphs of an image of its atlas, before the graph records: a font new to
    // it, or whose atlas grew since, gets a new image with the whole atlas, and the old one is freed once the GPU is
    // done with it; a font whose atlas changed (GlyphAtlas::takeChangedRegion) gets that region uploaded into its image.
    // Frees the images of fonts that are gone. What it uploads
    // is submitted before it returns (Device::flushUploads), so the frame recorded next samples it. Binds to the
    // device of its first call; every later one passes the same.
    [[nodiscard]] auto update(rhi::Device& device, std::span<const DrawList* const> drawLists) -> std::expected<void, render_graph::Error>;

    // The image of 'font''s atlas; none before update gave it one.
    [[nodiscard]] auto find(const Font& font) const -> std::optional<AtlasImage>;
    // The fonts it holds an image for.
    [[nodiscard]] auto size() const noexcept -> std::size_t { return m_images.size(); }

private:
    struct Entry
    {
        std::weak_ptr<Font> font;
        rhi::Texture texture;
        AtlasImage image;
    };

    [[nodiscard]] auto upload(Font& font, Entry& entry) -> std::expected<void, render_graph::Error>;
    [[nodiscard]] auto uploadRegion(const Font& font, const Entry& entry, const AtlasRect& region) -> std::expected<void, render_graph::Error>;
    auto free(Entry& entry) -> void;

    rhi::Device* m_device{ nullptr };
    std::unordered_map<const Font*, Entry> m_images;
};
}
