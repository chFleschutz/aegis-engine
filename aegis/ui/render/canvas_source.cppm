export module aegis.ui.render:canvas_source;
import std;
import aegis.assets.data;
import aegis.math;
import aegis.rhi;
import aegis.ui;

export namespace aegis::ui
{
// A texture a draw list names, resolved by the host for the canvas pass.
struct CanvasTexture
{
    rhi::SampledImageDescriptor descriptor{ 0 };
    // Its size in pixels, which a nine-slice box's margins are fractions of
    math::Float2 size;
};

// What the canvas passes draw in one frame: each view's draw lists, in order (later ones on top), and the textures
// they name. The host fills it each frame from its canvases; the draw lists must outlive the frame's binding.
struct CanvasFrame
{
    // By the view's index in the view plan (render_passes::ViewContext::index)
    std::unordered_map<std::uint32_t, std::vector<const DrawList*>> views;
    // By the texture asset (AssetRef<assets::Texture>::get()); a texture missing here is not drawn
    std::unordered_map<const assets::Texture*, CanvasTexture> textures;

    // The draw lists of the view at 'view'; empty when it draws none.
    [[nodiscard]] auto drawLists(std::uint32_t view) const -> std::span<const DrawList* const>
    {
        const auto found = views.find(view);
        return found == views.end() ? std::span<const DrawList* const>{} : std::span<const DrawList* const>{ found->second };
    }
};

// Where the canvas passes find the frame's canvases. Whoever builds the graph owns one, hands it to its canvas passes
// and points it at each frame's canvases (bind) around FrameGraph::prepare and execute, as the frame scene is bound
// (render_passes::FrameSceneSource). While nothing is bound the passes draw nothing.
class CanvasSource
{
public:
    // Keeps the source pointed at a frame until it ends, then points it back where it was.
    class [[nodiscard]] Scope
    {
    public:
        Scope(const Scope&) = delete;
        Scope(Scope&&) = delete;
        ~Scope() { m_source.m_current = m_previous; }

        auto operator=(const Scope&) -> Scope& = delete;
        auto operator=(Scope&&) -> Scope& = delete;

    private:
        friend class CanvasSource;

        Scope(CanvasSource& source, const CanvasFrame& frame) :
            m_source{ source },
            m_previous{ source.m_current }
        {
            m_source.m_current = &frame;
        }

        CanvasSource& m_source;
        const CanvasFrame* m_previous;
    };

    CanvasSource() = default;
    CanvasSource(const CanvasSource&) = delete;
    CanvasSource(CanvasSource&&) = delete;
    ~CanvasSource() = default;

    auto operator=(const CanvasSource&) -> CanvasSource& = delete;
    auto operator=(CanvasSource&&) -> CanvasSource& = delete;

    // Points the source at 'frame' for as long as the returned scope lives.
    [[nodiscard]] auto bind(const CanvasFrame& frame) -> Scope { return Scope{ *this, frame }; }
    auto bind(const CanvasFrame&& frame) -> Scope = delete;

    // The bound frame; null while none is.
    [[nodiscard]] auto current() const noexcept -> const CanvasFrame* { return m_current; }

private:
    const CanvasFrame* m_current{ nullptr };
};
}
