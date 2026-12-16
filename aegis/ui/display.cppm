export module aegis.ui:display;
import std;
import aegis.assets.data;
import aegis.math;
import :control;
import :draw_list;
import :text_layout;

export namespace aegis::ui
{
// A panel: draws its theme's `panel` style box over its rectangle. Its children are placed by their anchors and
// offsets, as in a plain Control.
class Box : public Control
{
public:
    [[nodiscard]] auto themeType() const -> std::string_view override { return "Box"; }
    void draw(DrawList& list) const override;
};

// How a TextureRect fits its texture into its rectangle.
enum class TextureStretch : std::uint8_t
{
    Stretch,    // Over the whole rectangle, whatever its aspect
    KeepAspect, // As large as fits, keeping the texture's aspect, in the middle
    Center,     // At its own size (a texture pixel per UI unit) in the middle, overflowing a smaller rectangle
};

// Shows a texture in its rectangle, fitted by its stretch mode and multiplied by a tint. It draws nothing while the
// texture is not ready, and with KeepAspect or Center while the draw list does not know the texture's size.
class TextureRect : public Control
{
public:
    [[nodiscard]] auto texture() const -> const assets::AssetRef<assets::Texture>& { return m_texture; }
    void setTexture(assets::AssetRef<assets::Texture> texture) { m_texture = std::move(texture); }

    [[nodiscard]] auto stretch() const -> TextureStretch { return m_stretch; }
    void setStretch(TextureStretch stretch) { m_stretch = stretch; }

    // Linear; multiplies the texture's color.
    [[nodiscard]] auto tint() const -> const math::Float4& { return m_tint; }
    void setTint(const math::Float4& tint) { m_tint = tint; }

    [[nodiscard]] auto themeType() const -> std::string_view override { return "TextureRect"; }
    void draw(DrawList& list) const override;

private:
    assets::AssetRef<assets::Texture> m_texture;
    TextureStretch m_stretch{ TextureStretch::Stretch };
    math::Float4 m_tint{ 1.0f, 1.0f, 1.0f, 1.0f };
};

// A bar filled from the left by how far its value is from its minimum to its maximum: its theme's `background` style
// box over its rectangle, the `fill` style box over the filled part, and, when it shows the percentage, that as text
// in the middle in its theme's font and `fontColor`.
class ProgressBar : public Control
{
public:
    [[nodiscard]] auto value() const -> float { return m_value; }
    void setValue(float value) { m_value = value; }
    [[nodiscard]] auto minimum() const -> float { return m_minimum; }
    void setMinimum(float minimum) { m_minimum = minimum; }
    [[nodiscard]] auto maximum() const -> float { return m_maximum; }
    void setMaximum(float maximum) { m_maximum = maximum; }

    // The filled part, from 0 to 1: the value's place between the minimum and the maximum, 0 when the maximum is not
    // above the minimum.
    [[nodiscard]] auto ratio() const -> float;

    [[nodiscard]] auto showPercentage() const -> bool { return m_showPercentage; }
    void setShowPercentage(bool show) { m_showPercentage = show; }

    [[nodiscard]] auto themeType() const -> std::string_view override { return "ProgressBar"; }
    void draw(DrawList& list) const override;

protected:
    // One line of the percentage's text high when it shows it
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;

private:
    float m_value{ 0.0f };
    float m_minimum{ 0.0f };
    float m_maximum{ 100.0f };
    bool m_showPercentage{ false };
    // The percentage as draw last laid it out, made again when it, the font, its size or the bar's size changes
    mutable TextLayoutCache m_percentage;
};
}
