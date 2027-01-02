export module aegis.world:timer;

import std;
import aegis.reflect;

export namespace aegis
{
/// @brief Counts down seconds for what waits: started with a time, ticked by its owner, and over once that has passed
///
/// A registered field type: as a state field of a script it goes on in a loaded save game where it was. onCreate runs
/// again there, so it starts only a timer that has not started:
///
///     AEGIS_FIELD(wait, .state = true) aegis::Timer wait;
///
///     void onCreate() override
///     {
///         if (!wait.started())
///             wait.start(2.0f);
///     }
///     void onFixedUpdate(float stepSeconds) override
///     {
///         if (wait.tick(stepSeconds))
///             open();
///     }
///
/// @note Nothing else ticks it, so it follows the clock of the hook that does: ticked in onFixedUpdate it runs out in the
///       same step at any frame rate. Tick it in one hook only, and not at all to hold it.
class Timer
{
public:
    /// @brief Starts it, or starts it again, to run out once 'seconds' were ticked
    /// @note With 0 or less, or a value that is not finite, it runs out in the next tick above 0 s.
    void start(float seconds);

    /// @brief Counts 'deltaSeconds' down. True once per start: in the tick it runs out in.
    /// @note It runs out when what is left is at most a thousandth of 'deltaSeconds', so 2 s are 120 ticks of 1/60 s
    ///       whatever they round to. A tick of 0 (the game is paused) changes nothing, nor does one of a timer that
    ///       isn't running.
    auto tick(float deltaSeconds) -> bool;

    /// @brief Starts a timer that just ran out again, from the moment it did so and not from the tick that noticed: a
    ///        timer of 0.1 s comes ten times a second at any frame rate
    /// @note It carries over at most 'seconds'. So after a long frame it runs out once more in the next tick and then
    ///       goes on from there, instead of making up for every time it missed. Otherwise as start().
    void repeat(float seconds);

    /// @brief Ends it without tick() ever returning true for it. Does nothing to one that was never started.
    void stop();

    /// @brief Whether it was started and has neither run out nor been stopped since
    [[nodiscard]] auto running() const -> bool { return m_left > 0.0; }
    /// @brief Whether it was started since it was made, also when it has run out or was stopped since
    [[nodiscard]] auto started() const -> bool { return m_left != 0.0; }
    /// @brief The seconds until it runs out, 0 when it isn't running
    [[nodiscard]] auto left() const -> float { return running() ? static_cast<float>(m_left) : 0.0f; }

private:
    friend struct reflect::FieldConversion<Timer>;

    // All of its state, so that it is one field. Above 0 the seconds left, below 0 it is over, by how much it overshot,
    // and 0 is a timer that was never started.
    double m_left{ 0.0 };
};
}

// A Timer field holds the timer's one number
export template<>
struct aegis::reflect::FieldConversion<aegis::Timer>
{
    static constexpr FieldKind kind = FieldKind::Double;
    static auto toValue(const aegis::Timer& timer) -> Value { return timer.m_left; }
    static auto fromValue(const Value& value) -> std::expected<aegis::Timer, Error>
    {
        return FieldConversion<double>::fromValue(value).transform([](double left) {
            aegis::Timer timer;
            timer.m_left = left;
            return timer;
        });
    }
};
