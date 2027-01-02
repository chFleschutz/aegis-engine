module aegis.platform;

import std;
import aegis.core;
import aegis.math;

namespace aegis::platform
{
namespace
{
// A gamepad axis bound to an action, or to one side of an axis pair, is down past this.
constexpr float AXIS_DOWN_THRESHOLD{ 0.5f };

// The first input of 'bits', which are indexed by the enum T. One without a name can't be bound: no file could hold it.
template<typename T, std::size_t N>
auto firstNamed(const std::bitset<N>& bits) -> std::optional<InputSource>
{
    for (std::size_t i = 0; i < N; ++i)
    {
        if (!bits[i])
            continue;
        const InputSource source{ static_cast<T>(i) };
        if (!inputSourceName(source).empty())
            return source;
    }
    return std::nullopt;
}
}

auto InputState::accumulate(const InputState& frame) -> void
{
    if (!frame.m_keyboardCaptured && !frame.m_textCaptured)
    {
        const auto readable = ~frame.m_keysCaptured;
        m_keysPressed |= frame.m_keysPressed & readable;
        m_keysRepeated |= frame.m_keysRepeated & readable;
        m_keysReleased |= frame.m_keysReleased & readable;
    }
    if (!frame.m_mouseCaptured)
    {
        m_buttonsPressed |= frame.m_buttonsPressed;
        m_buttonsReleased |= frame.m_buttonsReleased;
    }
    if (!frame.m_keyboardCaptured)
    {
        m_gamepadPressed |= frame.m_gamepadPressed;
        m_gamepadReleased |= frame.m_gamepadReleased;
        m_axesPressed |= frame.m_axesPressed;
        m_axesReleased |= frame.m_axesReleased;
    }
    const auto delta = frame.cursorDelta();
    m_cursorDelta.x += delta.x;
    m_cursorDelta.y += delta.y;
    const auto scrolled = frame.scroll();
    m_scroll.x += scrolled.x;
    m_scroll.y += scrolled.y;
    m_text += frame.text();

    m_keysDown = frame.m_keysDown;
    m_buttonsDown = frame.m_buttonsDown;
    m_gamepad = frame.m_gamepad;
    m_map = frame.m_map;
    m_cursor = frame.m_cursor;
    m_hasCursor = frame.m_hasCursor;
    m_modifiers = frame.m_modifiers;
    m_keysCaptured = frame.m_keysCaptured;
    m_keyboardCaptured = frame.m_keyboardCaptured;
    m_mouseCaptured = frame.m_mouseCaptured;
    m_textCaptured = frame.m_textCaptured;
}

auto InputState::action(std::string_view name) const -> ActionState
{
    const auto* sources = m_map->action(name);
    if (!sources)
    {
        warnUnknown("action", name);
        return {};
    }

    bool down = false;
    bool downBefore = false;
    bool pressed = false;
    bool released = false;
    for (const auto& source : *sources)
    {
        const auto state = sourceState(source);
        down = down || state.down;
        downBefore = downBefore || state.downBefore;
        pressed = pressed || state.pressed;
        released = released || state.released;
    }
    // Pressed: up as the frame started, and an input went down since. Released: up now, and an input went up.
    return { down, pressed && !downBefore, released && !down };
}

auto InputState::axis(std::string_view name) const -> float
{
    const auto* bindings = m_map->axis(name);
    if (!bindings)
    {
        warnUnknown("axis", name);
        return 0.0f;
    }

    float value = 0.0f;
    for (const auto& binding : *bindings)
    {
        const float bound = bindingValue(binding);
        if (std::abs(bound) > std::abs(value))
            value = bound;
    }
    return value;
}

auto InputState::axis2(std::string_view x, std::string_view y) const -> math::Float2
{
    return math::clampLength(math::Float2{ axis(x), axis(y) }, 1.0f);
}

auto InputState::firstPressed() const -> std::optional<InputSource>
{
    // The raw bits: keyPressed and the others leave out what is captured
    if (const auto key = firstNamed<Key>(m_keysPressed))
        return key;
    if (const auto button = firstNamed<MouseButton>(m_buttonsPressed))
        return button;
    if (const auto button = firstNamed<GamepadButton>(m_gamepadPressed))
        return button;
    return firstNamed<GamepadAxis>(m_axesPressed);
}

auto InputState::sourceState(const InputSource& source) const -> SourceState
{
    const auto bits = [](const auto& down, const auto& before, const auto& pressed, const auto& released,
                          std::optional<std::size_t> i) -> SourceState {
        if (!i)
            return {};
        return { down[*i], before[*i], pressed[*i], released[*i] };
    };

    return core::match(
        source,
        [&](Key key) -> SourceState {
            if (keyCaptured(key))
                return {};
            return bits(m_keysDown, m_keysDownBefore, m_keysPressed, m_keysReleased, index<KEY_COUNT>(static_cast<int>(key)));
        },
        [&](MouseButton button) -> SourceState {
            if (m_mouseCaptured)
                return {};
            return bits(m_buttonsDown, m_buttonsDownBefore, m_buttonsPressed, m_buttonsReleased,
                index<BUTTON_COUNT>(static_cast<int>(button)));
        },
        [&](GamepadButton button) -> SourceState {
            if (m_keyboardCaptured)
                return {};
            return bits(m_gamepad.buttons, m_gamepadBefore.buttons, m_gamepadPressed, m_gamepadReleased,
                index<GAMEPAD_BUTTON_COUNT>(static_cast<int>(button)));
        },
        [&](GamepadAxis axis) -> SourceState {
            if (m_keyboardCaptured)
                return {};
            const auto i = index<GAMEPAD_AXIS_COUNT>(static_cast<int>(axis));
            if (!i)
                return {};
            return { m_gamepad.axes[*i] > AXIS_DOWN_THRESHOLD, m_gamepadBefore.axes[*i] > AXIS_DOWN_THRESHOLD, m_axesPressed[*i],
                m_axesReleased[*i] };
        });
}

auto InputState::bindingValue(const AxisBinding& binding) const -> float
{
    const float value = core::match(
        binding.source,
        [&](const AxisPair& pair) -> float {
            const float negative = sourceState(pair.negative).down ? 1.0f : 0.0f;
            const float positive = sourceState(pair.positive).down ? 1.0f : 0.0f;
            return positive - negative;
        },
        [&](GamepadAxis axis) -> float {
            const float value = std::clamp(gamepadAxis(axis), -1.0f, 1.0f);
            const float deadZone = std::clamp(m_map->deadZone(), 0.0f, 1.0f);
            const float magnitude = std::abs(value);
            if (magnitude <= deadZone)
                return 0.0f;
            return std::copysign((magnitude - deadZone) / (1.0f - deadZone), value);
        });
    return std::clamp(value * binding.scale, -1.0f, 1.0f);
}

auto InputState::applyEvent(const GamepadEvent& e) -> void
{
    m_gamepad = e.connected ? e : GamepadEvent{};
    // Against the frame's start, not the last event: a gamepad is polled, so its edges are from frame to frame
    for (std::size_t i = 0; i < GAMEPAD_BUTTON_COUNT; ++i)
    {
        m_gamepadPressed[i] = m_gamepad.buttons[i] && !m_gamepadBefore.buttons[i];
        m_gamepadReleased[i] = !m_gamepad.buttons[i] && m_gamepadBefore.buttons[i];
    }
    for (std::size_t i = 0; i < GAMEPAD_AXIS_COUNT; ++i)
    {
        const bool down = m_gamepad.axes[i] > AXIS_DOWN_THRESHOLD;
        const bool downBefore = m_gamepadBefore.axes[i] > AXIS_DOWN_THRESHOLD;
        m_axesPressed[i] = down && !downBefore;
        m_axesReleased[i] = !down && downBefore;
    }
}

auto InputState::applyEvent(const CharEvent& e) -> void
{
    const auto c = static_cast<std::uint32_t>(e.codepoint);
    if (c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
        return;
    const auto put = [this](std::uint32_t byte) { m_text.push_back(static_cast<char>(byte)); };
    if (c < 0x80)
    {
        put(c);
    }
    else if (c < 0x800)
    {
        put(0xC0 | (c >> 6));
        put(0x80 | (c & 0x3F));
    }
    else if (c < 0x10000)
    {
        put(0xE0 | (c >> 12));
        put(0x80 | ((c >> 6) & 0x3F));
        put(0x80 | (c & 0x3F));
    }
    else
    {
        put(0xF0 | (c >> 18));
        put(0x80 | ((c >> 12) & 0x3F));
        put(0x80 | ((c >> 6) & 0x3F));
        put(0x80 | (c & 0x3F));
    }
}

auto InputState::warnUnknown(std::string_view kind, std::string_view name) const -> void
{
    if (m_warnedNames.insert(std::format("{}:{}", kind, name)).second)
        log::warn("Input: no input {} named '{}'", kind, name);
}
}
