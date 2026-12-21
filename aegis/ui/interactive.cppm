export module aegis.ui:interactive;
import std;
import aegis.math;
import :control;
import :draw_list;
import :input;
import :text_layout;
import :theme;

export namespace aegis::ui
{
// When the pointer activates a button (Godot's BaseButton.action_mode).
enum class ActionMode : std::uint8_t
{
    Press,   // The primary button going down on it
    Release, // The primary button going up over it, after a press on it
};

// The base of the controls a press activates (Button, CheckBox, OptionButton): an abstract control with one line of
// text. The pointer activates it by its action mode: with Release (the default) when the primary button goes down and up
// on it, a press dragged off it counting when it is released over it; with Press when the button goes down on it, and
// not again at the release. Enter or Space activate it while it has the focus. It starts with focus mode All and mouse
// filter Stop. It is not registered, so a UI document can't hold one, and its theme type is its derived control's.
class BaseButton : public Control
{
public:
    // UTF-8, one line.
    [[nodiscard]] auto text() const -> const std::string& { return m_text; }
    void setText(std::string text) { m_text = std::move(text); }

    [[nodiscard]] auto actionMode() const -> ActionMode { return m_actionMode; }
    void setActionMode(ActionMode mode) { m_actionMode = mode; }

    // Enter and Space
    [[nodiscard]] auto keysRead() const -> InputKey override { return InputKey::Enter | InputKey::Space; }

protected:
    BaseButton();
    explicit BaseButton(std::string text);

    void pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response) override;
    void pointerReleased(bool over, InputResponse& response) override;
    void keyPressed(InputKey key, InputModifiers modifiers, InputResponse& response) override;

    // What a press does: a Button emits Pressed, a CheckBox toggles, an OptionButton opens its list.
    virtual void activate(InputResponse& response) = 0;

    // The style box for the control's state (normal, hover, pressed or disabled; focus is drawn on top); null for none.
    [[nodiscard]] auto stateStyleBox() const -> const StyleBox*;
    // Draws the text in `area` (pixels), aligned to its start or middle, in the theme's font and font color; with
    // `ellipsis`, cut to the area's width with "…".
    void drawText(DrawList& list, const Rect& area, bool centered, bool ellipsis = false) const;
    // The size of the text in UI units with the theme's font; zero without one.
    [[nodiscard]] auto textSize() const -> math::Float2;

private:
    std::string m_text;
    ActionMode m_actionMode{ ActionMode::Release };
    // The text as drawText and textSize last laid it out, made again when the text, the font, its size or the area
    // changes
    mutable TextLayoutCache m_drawnText;
    mutable TextLayoutCache m_measuredText;
};

// A push button with text: a press emits Pressed. It draws its theme's `normal`, `hover`, `pressed` or `disabled` style
// box by its state, its text in the middle in its theme's font and `fontColor`, and the `focus` style box on top while
// it has the focus.
class Button : public BaseButton
{
public:
    Button() = default;
    explicit Button(std::string text) :
        BaseButton{ std::move(text) }
    {
    }

    [[nodiscard]] auto themeType() const -> std::string_view override { return "Button"; }
    void draw(DrawList& list) const override;

protected:
    // The text's size, inside the `normal` style box's content margins
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;
    void activate(InputResponse& response) override;
};

// A check box with text: a press flips whether it is checked and emits ValueChanged (1 checked, 0 not). It draws its
// state's style box, its theme's `checked` or `unchecked` style box as a square of the `checkSize` constant at its
// left, its text after a gap of the `separation` constant, and `focus` on top.
class CheckBox : public BaseButton
{
public:
    CheckBox() = default;
    explicit CheckBox(std::string text) :
        BaseButton{ std::move(text) }
    {
    }

    [[nodiscard]] auto checked() const -> bool { return m_checked; }
    void setChecked(bool checked) { m_checked = checked; }

    [[nodiscard]] auto themeType() const -> std::string_view override { return "CheckBox"; }
    void draw(DrawList& list) const override;

protected:
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;
    void activate(InputResponse& response) override;

private:
    // The check square's side and the gap after it, in UI units
    [[nodiscard]] auto checkSize() const -> float;
    [[nodiscard]] auto separation() const -> float;

    bool m_checked{ false };
};

// A horizontal slider: a value between a minimum and a maximum, in steps. Dragging its grabber moves it, keeping where
// the grabber was taken; pressing its track jumps it to the pointer and drags from there; Left and Right step it while
// it has the focus. Input snaps the value to the steps from the minimum (none for a step of 0) and keeps it between the
// minimum and the maximum, and emits ValueChanged when the value changes; the setters take any value.
// It draws its theme's `slider` style box as a track of the `trackHeight` constant across its middle, the
// `grabberArea` style box over the track's part up to the value, and the `grabber` style box as a square of the
// `grabberSize` constant at the value, the `focus` style box on top while it has the focus. It starts with focus mode
// All and mouse filter Stop.
class Slider : public Control
{
public:
    Slider();

    [[nodiscard]] auto value() const -> float { return m_value; }
    void setValue(float value) { m_value = value; }
    [[nodiscard]] auto minimum() const -> float { return m_minimum; }
    void setMinimum(float minimum) { m_minimum = minimum; }
    [[nodiscard]] auto maximum() const -> float { return m_maximum; }
    void setMaximum(float maximum) { m_maximum = maximum; }
    // The value's steps from the minimum, and what Left and Right move it by; 0 for none, when the keys move it by a
    // twentieth of the range.
    [[nodiscard]] auto step() const -> float { return m_step; }
    void setStep(float step) { m_step = step; }

    // The value's place between the minimum and the maximum, from 0 to 1; 0 when the maximum is not above the minimum.
    [[nodiscard]] auto ratio() const -> float;

    [[nodiscard]] auto themeType() const -> std::string_view override { return "Slider"; }
    // Left and Right
    [[nodiscard]] auto keysRead() const -> InputKey override { return InputKey::Left | InputKey::Right; }
    void draw(DrawList& list) const override;

protected:
    // The grabber's size high and two grabbers wide
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;
    void pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response) override;
    void pointerDragged(math::Float2 position, InputResponse& response) override;
    void keyPressed(InputKey key, InputModifiers modifiers, InputResponse& response) override;
    // Keeps the layout's scale, which turns the grabber's size into pixels for input
    void placeChildren(float scale) override;

private:
    // The grabber's side in UI units
    [[nodiscard]] auto grabberSize() const -> float;
    // The grabber's center in pixels, and the value with the grabber's center at `x`
    [[nodiscard]] auto grabberX() const -> float;
    [[nodiscard]] auto valueAt(float x) const -> float;
    // Snaps and clamps `value`, stores it, and emits ValueChanged when it changed
    void change(float value, InputResponse& response);

    float m_value{ 0.0f };
    float m_minimum{ 0.0f };
    float m_maximum{ 100.0f };
    float m_step{ 1.0f };
    // The pixels per UI unit of the last layout
    float m_scale{ 1.0f };
    // Where the pointer took the grabber, in pixels from its center, while a press is held
    float m_grabOffset{ 0.0f };
    // The pointer's x at the last press or drag, in pixels
    float m_dragX{ 0.0f };
};
}
