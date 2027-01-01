module aegis.test;

import std;
import aegis.animation;
import aegis.assets.data;
import aegis.engine;
import aegis.math;
import aegis.particles;
import aegis.platform;
import aegis.world;

namespace aegis::test
{
namespace
{
// The frame rates the scene is played at, and the one the run without the look is played and compared at
constexpr std::array locomotionRates{ 30, 60, 144 };
constexpr int compareRate{ 60 };
// The simulated time of a run, a multiple of each frame time
constexpr double locomotionSeconds{ 7.0 };

constexpr double tick{ 1.0 / 6.0 };         // The times are multiples of it (TimedInput)
constexpr double lookSeconds{ 6.0 * tick }; // When Look goes down

// How far the Animator's blend may lie from the share its speed asks for, and a joint's matrix in the run with the look from
// the same joint's in the run without: rounding
constexpr float blendTolerance{ 0.01f };
constexpr float jointTolerance{ 1e-4f }; // In the model's units, centimeters
// The fastest a clip may play while the Fox stands still and the walk fades out: the speed it has before its last update of
// slowing down, and some room
constexpr float stoppedClipSpeed{ 0.2f };
// How far the look must turn the head at least, in radians
constexpr float headTurn{ 0.7f };
// How far from the joint of its foot a particle of dust may be born, in meters: less than the feet are apart
constexpr float dustDistance{ 0.12f };

// The picture (--screenshot) is of the first step at least this long into the look, where Survey turns the head farthest,
// as the frame this many updates after it shows the dust
constexpr double pictureSeconds{ lookSeconds + 1.15 };
constexpr std::uint32_t pictureDelay{ 4 };

// The scene's entities the check reads, by name. A foot is called what its markers are.
constexpr std::string_view runnerName{ "Runner" };
struct Foot
{
    std::string_view name;
    std::string_view joint;
};
constexpr std::array feet{
    Foot{ "FrontLeft", "b_LeftHand_011" },
    Foot{ "FrontRight", "b_RightHand_08" },
    Foot{ "RearLeft", "b_LeftFoot02_018" },
    Foot{ "RearRight", "b_RightFoot02_022" },
};
// The joint the look plays on, and the one below it
constexpr std::string_view neckJoint{ "b_Neck_04" };
constexpr std::string_view headJoint{ "b_Head_05" };
// The clips, by the IDs in models/fox/Fox.gltf.meta
constexpr assets::AssetId surveyClip{ 0x59baf6d8f9d098b3ULL };
constexpr assets::AssetId walkClip{ 0x13f8e274af63faebULL };
constexpr assets::AssetId runClip{ 0xb529faafe250a26bULL };

// What the Animator plays
enum class Gait
{
    Stand,
    Walk,
    Between, // The walk blended with the run
    Run,
    Other,
};

auto describe(Gait gait) -> std::string_view
{
    switch (gait)
    {
    case Gait::Stand: return "stands";
    case Gait::Walk: return "walks";
    case Gait::Between: return "walks and runs";
    case Gait::Run: return "runs";
    case Gait::Other: break;
    }
    return "plays something else";
}

auto describe(std::span<const Gait> gaits) -> std::string
{
    std::string text;
    for (const auto gait : gaits)
        text += std::format("{}{}", text.empty() ? "" : ", ", describe(gait));
    return text;
}

// The gaits the input leads through, each once in a row
constexpr std::array expectedGaits{ Gait::Stand, Gait::Walk, Gait::Between, Gait::Run, Gait::Between, Gait::Walk, Gait::Stand, Gait::Walk, Gait::Stand };

auto key(platform::Key key, platform::KeyAction action) -> platform::InputEvent
{
    return platform::KeyEvent{ .key = key, .action = action };
}

auto down(platform::Key pressed) -> platform::InputEvent
{
    return key(pressed, platform::KeyAction::Press);
}

auto up(platform::Key released) -> platform::InputEvent
{
    return key(released, platform::KeyAction::Release);
}

// Stand, walk to the left, run, stop, and go on for a moment before the Fox has gone over to standing
const std::array steering{
    TimedInput{ 3 * tick, down(platform::Key::A) },
    TimedInput{ 15 * tick, down(platform::Key::LeftShift) },
    TimedInput{ 30 * tick, up(platform::Key::A) },
    TimedInput{ 31 * tick, up(platform::Key::LeftShift) },
    TimedInput{ 34 * tick, down(platform::Key::A) },
    TimedInput{ 35 * tick, up(platform::Key::A) },
};

// 'steering', with Look pressed while it walks: the clip it plays ends while it runs
auto lookingInput() -> std::vector<TimedInput>
{
    std::vector<TimedInput> input{ std::from_range, steering };
    input.push_back({ lookSeconds, down(platform::Key::Q) });
    input.push_back({ lookSeconds + tick, up(platform::Key::Q) });
    std::ranges::sort(input, {}, &TimedInput::seconds);
    return input;
}

// The Fox after one update
struct Sample
{
    math::Float3 place{ 0.0f };
    float speed{ 0.0f }; // Measured: how far it came in the update
    Gait gait{ Gait::Other };
    float blend{ 0.0f };
    float fadeLeft{ 0.0f };  // Of a running cross-fade, in seconds
    float clipSpeed{ 0.0f }; // Animator::speed
    float lookLevel{ 0.0f };
    std::vector<math::Float4x4> joints; // In the Pose's space
};

// What one run found, read once its engine is gone
struct LocomotionRun
{
    int rate{ 0 };
    std::vector<Sample> samples;                               // One per update
    std::vector<std::string> joints;                           // Their names, in the order of Sample::joints
    std::size_t steps{ 0 };                                    // The footstep markers its script read
    std::map<Gait, std::set<std::string, std::less<>>> landed; // The feet of them, by what the Animator played
    std::vector<std::byte> picture;                            // RGBA8, when the run takes it
    bool finished{ false };                                    // The run covered its frames
    std::vector<std::string> errors;
};

// Plays the input into the engine's headless input and watches the Fox (see runLocomotion).
class LocomotionShell final : public Shell
{
public:
    LocomotionShell(LocomotionRun& run, std::span<const TimedInput> input, std::uint32_t frames, bool takesPicture) :
        m_run{ run },
        m_timeline{ input },
        m_frames{ frames },
        m_takesPicture{ takesPicture }
    {
    }

    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, EngineError> override
    {
        m_input = engine.headlessInput();
        if (!m_input)
            return std::unexpected{ EngineError{ .code = EngineErrorCode::InvalidArguments, .message = "--locomotion needs the headless input" } };
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        auto& registry = frame.world.registry();
        // The simulation's time as of the last update: its fixed steps so far
        const auto& time = registry.time();
        const double now = static_cast<double>(time.steps) * time.fixedStepSeconds;

        // The engine updates the world once this returns, so each frame checks the update of the one before
        const auto soundsStarted = frame.engine.audio().stats().started;
        if (m_frame == 0)
            find(registry);
        else if (m_runner)
        {
            sample(registry);
            const auto steps = checkSteps(registry, soundsStarted - m_soundsStarted);
            if (m_takesPicture && !m_pictureFrame && steps > 0 && now + timelineEpsilon >= pictureSeconds)
                m_pictureFrame = m_frame + pictureDelay;
        }
        m_soundsStarted = soundsStarted;
        if (m_pictureFrame == m_frame) // The last frame's image, of the update just checked
        {
            if (auto pixels = frame.engine.readFrame())
                m_run.picture = std::move(*pixels);
            else
                error(std::format("reading the picture back failed: {}", describe(pixels.error())));
        }
        if (m_frame == m_frames)
        {
            finish();
            return;
        }

        m_input->beginFrame();
        for (; m_next < m_timeline.size() && m_timeline[m_next].seconds <= now + timelineEpsilon; ++m_next)
            m_input->apply(m_timeline[m_next].event);
        frame.update(frame.world, world::UpdateMode::Play);
        ++m_frame;
    }

private:
    void finish()
    {
        if (!m_runner)
            return;
        if (m_next != m_timeline.size())
            error("the run ended before its last input");
        if (m_takesPicture && m_run.picture.empty())
            error("no step came in time for the picture");
        m_run.finished = true;
    }

    void find(world::Registry& registry)
    {
        const auto runner = findByName(registry, runnerName);
        m_pose = registry.first<animation::Pose>();
        for (std::size_t i = 0; i < feet.size(); ++i)
            m_feet[i] = findByName(registry, feet[i].name);
        const bool hasFeet = std::ranges::all_of(m_feet, [&](world::Entity foot) { return foot && registry.has<particles::ParticleEmitter>(foot); });
        if (!runner || !registry.has<animation::Animator, animation::AnimationLayer>(runner) || !m_pose || !hasFeet)
        {
            error(std::format("the scene lacks its '{}' with an Animator and an AnimationLayer, its Pose or a foot with a ParticleEmitter", runnerName));
            return;
        }
        m_runner = runner;
        m_lastPlace = registry.get<Transform>(runner).location;
    }

    void sample(world::Registry& registry)
    {
        const auto& animator = registry.get<animation::Animator>(m_runner);
        const auto& pose = registry.get<animation::Pose>(m_pose);
        if (m_run.joints.empty() && pose.builtFor)
            m_run.joints = { std::from_range, pose.builtFor->joints | std::views::transform(&assets::Joint::name) };
        const auto place = registry.get<Transform>(m_runner).location;
        m_run.samples.push_back({
            .place = place,
            .speed = math::length(place - m_lastPlace) / registry.time().deltaSeconds,
            .gait = gaitOf(animator),
            .blend = animator.blend,
            .fadeLeft = animator.fadeFrom.id().valid() ? animator.fadeDuration - animator.fadeElapsed : 0.0f,
            .clipSpeed = animator.speed,
            .lookLevel = registry.get<animation::AnimationLayer>(m_runner).level,
            .joints = pose.matrices,
        });
        m_lastPlace = place;
    }

    static auto gaitOf(const animation::Animator& animator) -> Gait
    {
        const auto clip = animator.clip.id();
        // At the walk's own speed the blend's second clip is the run, without a share
        if (animator.blendClip.id().valid() && animator.blend > 0.0f)
            return clip == walkClip && animator.blendClip.id() == runClip ? Gait::Between : Gait::Other;
        return clip == surveyClip ? Gait::Stand : clip == walkClip ? Gait::Walk
                                              : clip == runClip    ? Gait::Run
                                                                   : Gait::Other;
    }

    // Holds the sounds and the dust of the last update against the markers the script read in it. Returns how many it read.
    auto checkSteps(world::Registry& registry, std::uint64_t sounds) -> std::size_t
    {
        std::multiset<std::string, std::less<>> markers;
        for (const auto& reached : registry.events().read<animation::ClipMarkerReached>())
        {
            if (reached.entity == m_runner)
                markers.insert(reached.marker);
        }
        if (sounds != markers.size())
            error(std::format("{} sounds started on {} footstep markers", sounds, markers.size()));
        for (std::size_t i = 0; i < feet.size(); ++i)
            checkDust(registry, feet[i], m_feet[i], markers.contains(feet[i].name));
        for (const auto& marker : markers)
        {
            if (!std::ranges::contains(feet, marker, &Foot::name))
                error(std::format("the marker '{}' names no foot", marker));
            m_run.landed[m_run.samples.back().gait].insert(marker);
        }
        m_run.steps += markers.size();
        return markers.size();
    }

    // The particles born in the last update: some at the foot's joint if it landed, else none
    void checkDust(world::Registry& registry, const Foot& foot, world::Entity entity, bool landed)
    {
        std::size_t born{ 0 };
        const auto joint = animation::jointMatrix(registry, m_pose, foot.joint);
        if (!joint)
            return error(std::format("the Pose has no joint '{}'", foot.joint));
        const auto place = math::Float3{ (registry.get<GlobalTransform>(m_pose).matrix * *joint).column(3) };
        if (registry.has<particles::EmitterState>(entity))
        {
            for (const auto& particle : registry.get<particles::EmitterState>(entity).simulation.particles())
            {
                if (particle.age > 0.0f)
                    continue;
                ++born;
                if (const float distance = math::length(particle.position - place); !(distance < dustDistance))
                    error(std::format("dust of '{}' was born {:.3f} m from its joint", foot.name, distance));
            }
        }
        if (landed != (born > 0))
            error(std::format("{} particles of dust were born at '{}', which {}", born, foot.name, landed ? "landed" : "didn't land"));
    }

    void error(std::string message)
    {
        // A broken check fails every frame
        if (m_run.errors.size() < 10)
            m_run.errors.push_back(std::format("frame {}: {}", m_frame, std::move(message)));
    }

    LocomotionRun& m_run;
    std::span<const TimedInput> m_timeline;
    std::uint32_t m_frames; // The updates to play
    bool m_takesPicture;
    platform::InputState* m_input{ nullptr };
    std::uint32_t m_frame{ 0 };         // The updates so far
    std::uint64_t m_soundsStarted{ 0 }; // As of the last frame
    std::size_t m_next{ 0 };            // The first event of the timeline not applied yet
    std::optional<std::uint32_t> m_pictureFrame;
    world::Entity m_runner;
    world::Entity m_pose;
    std::array<world::Entity, feet.size()> m_feet;
    math::Float3 m_lastPlace{ 0.0f };
};

// Plays the scene with 'input' at 'rate' frames per second, taking the picture if asked to.
auto runOnce(int rate, std::span<const TimedInput> input, bool takesPicture) -> LocomotionRun
{
    LocomotionRun run{ .rate = rate };
    const auto frames = static_cast<std::uint32_t>(std::lround(locomotionSeconds * rate));
    playExamplesScene({ .scene = locomotionSceneFile, .extent = takesPicture ? locomotionPictureExtent : locomotionExtent, .rate = rate, .frames = frames + 1 }, [&](Engine&) { return std::make_unique<LocomotionShell>(run, input, frames, takesPicture); }, run.errors);
    if (!run.finished && run.errors.empty())
        run.errors.push_back("the run ended early");
    return run;
}

// What every run must have done. Its steps were checked as they came.
auto checkRun(const LocomotionRun& run) -> std::vector<std::string>
{
    auto errors = run.errors;
    if (!run.finished)
        return errors;

    std::vector<Gait> gaits;
    float walkSpeed{ 0.0f };
    float runSpeed{ 0.0f };
    for (const auto& sample : run.samples)
    {
        if (gaits.empty() || gaits.back() != sample.gait)
            gaits.push_back(sample.gait);
        if (sample.gait == Gait::Walk)
            walkSpeed = std::max(walkSpeed, sample.speed);
        runSpeed = std::max(runSpeed, sample.speed);
    }
    if (!std::ranges::equal(gaits, expectedGaits))
        errors.push_back(std::format("the Fox {}, and not: {}", describe(gaits), describe(expectedGaits)));
    if (!(walkSpeed > 0.0f && runSpeed > walkSpeed))
    {
        errors.push_back(std::format("it walks at {:.3f} m/s and runs at {:.3f} m/s", walkSpeed, runSpeed));
        return errors;
    }

    // The blend is where the speed lies between the walk's and the run's
    float worst{ 0.0f };
    for (const auto& sample : run.samples)
    {
        if (sample.gait == Gait::Walk || sample.gait == Gait::Between || sample.gait == Gait::Run)
        {
            const float blend = sample.gait == Gait::Run ? 1.0f : sample.blend;
            worst = std::max(worst, std::abs(blend - math::saturate((sample.speed - walkSpeed) / (runSpeed - walkSpeed))));
        }
    }
    if (!(worst <= blendTolerance))
        errors.push_back(std::format("the blend is up to {:.3f} off the share of its speed", worst));
    if (const auto& last = run.samples.back(); last.speed != 0.0f || last.fadeLeft > 0.0f)
        errors.push_back(std::format("it ends at {:.3f} m/s{}, not standing still", last.speed, last.fadeLeft > 0.0f ? " in a cross-fade" : ""));

    // A cross-fade that interrupts another starts its time over. One may start in the update the other ends in.
    for (const auto& [before, after] : run.samples | std::views::pairwise)
    {
        if (after.fadeLeft > before.fadeLeft && before.fadeLeft > 1.5f / static_cast<float>(run.rate))
            errors.push_back("a cross-fade started while another ran");
    }

    // The walk it fades from takes no steps on the spot
    float stepping{ 0.0f };
    for (const auto& sample : run.samples)
    {
        if (sample.gait == Gait::Stand && sample.fadeLeft > 0.0f && sample.speed == 0.0f)
            stepping = std::max(stepping, sample.clipSpeed);
    }
    if (!(stepping <= stoppedClipSpeed))
        errors.push_back(std::format("its clips play at a speed of {:.2f} while it has stopped and the walk fades out", stepping));

    for (const auto gait : { Gait::Walk, Gait::Run })
    {
        const auto landed = run.landed.find(gait);
        const auto count = landed == run.landed.end() ? 0 : landed->second.size();
        if (count != feet.size())
            errors.push_back(std::format("{} of its {} feet landed while it {}", count, feet.size(), describe(gait)));
    }
    return errors;
}

auto maxDifference(const math::Float4x4& a, const math::Float4x4& b) -> float
{
    float difference{ 0.0f };
    for (std::size_t row = 0; row < 4; ++row)
    {
        for (std::size_t column = 0; column < 4; ++column)
        {
            const float element = std::abs(a[row, column] - b[row, column]);
            difference = element <= difference ? difference : element; // A NaN stays
        }
    }
    return difference;
}

// The run that looks around against the same one that doesn't: only the neck and the head differ, while the look shows.
// Sets 'turned' to the farthest the head was turned, in radians.
auto checkLook(const LocomotionRun& looking, const LocomotionRun& plain, float& turned) -> std::vector<std::string>
{
    std::vector<std::string> errors;
    const auto head = static_cast<std::size_t>(std::ranges::find(looking.joints, headJoint) - looking.joints.begin());
    if (head == looking.joints.size() || looking.joints != plain.joints || looking.samples.size() != plain.samples.size())
        return { "the runs don't have the same joints, with a head, and the same frames" };

    bool looked{ false };
    std::uint32_t backFrames{ 0 }; // After the look
    for (std::size_t i = 0; i < looking.samples.size() && errors.size() < 10; ++i)
    {
        const auto& with = looking.samples[i];
        const auto& without = plain.samples[i];
        if (with.joints.size() != looking.joints.size() || without.joints.size() != looking.joints.size())
            return { std::format("frame {}: the Pose has no matrix for every joint", i) };
        if (with.place != without.place)
            errors.push_back(std::format("frame {}: the look moved the Fox", i));
        const bool shows = with.lookLevel > 0.0f;
        looked = looked || shows;
        backFrames += looked && !shows ? 1 : 0;

        for (std::size_t joint = 0; joint < looking.joints.size(); ++joint)
        {
            const auto& name = looking.joints[joint];
            if (shows && (name == neckJoint || name == headJoint))
                continue;
            if (const float difference = maxDifference(with.joints[joint], without.joints[joint]); !(difference <= jointTolerance))
                errors.push_back(std::format("frame {}: the joint '{}' is {} off the run without the look, at a level of {}", i, name, difference, with.lookLevel));
        }
        if (with.lookLevel == 1.0f && !(maxDifference(with.joints[head], without.joints[head]) > jointTolerance))
            errors.push_back(std::format("frame {}: the head is where it is without the look", i));
        // The head's x axis runs to the nose
        const auto nose = [head](const Sample& sample) { return math::normalize(math::Float3{ sample.joints[head].column(0) }); };
        turned = std::max(turned, std::acos(math::clamp(math::dot(nose(with), nose(without)), -1.0f, 1.0f)));
    }
    if (!looked || backFrames == 0)
        errors.push_back(looked ? "the look never ended" : "the Fox never looked around");
    if (!(turned > headTurn))
        errors.push_back(std::format("the look turned the head by {:.2f} rad at most", turned));
    return errors;
}
}

auto runLocomotion(const Options& options) -> int
{
    int exitCode{ exitSuccess };
    const auto report = [&](std::string_view what, std::span<const std::string> errors) {
        for (const auto& message : errors)
            std::println("Locomotion check failed {}: {}", what, message);
        if (!errors.empty())
            exitCode = exitFailure;
        return errors.empty();
    };

    const auto input = lookingInput();
    std::optional<LocomotionRun> looking; // At compareRate
    for (const auto rate : locomotionRates)
    {
        const bool takesPicture = rate == compareRate && !options.screenshot.empty();
        auto run = runOnce(rate, input, takesPicture);
        if (report(std::format("at 1/{} s", rate), checkRun(run)))
            std::println("Locomotion at 1/{} s: the Fox stood, walked and ran with its blend at its speed's, and each of its {} steps was heard and raised dust", rate, run.steps);
        if (!run.picture.empty())
        {
            if (auto saved = savePng(options.screenshot, run.picture, locomotionPictureExtent); !saved)
                report("saving the picture", std::array{ saved.error() });
        }
        if (rate == compareRate)
            looking = std::move(run);
    }

    const auto plain = runOnce(compareRate, steering, false);
    if (!report("without the look", checkRun(plain)) || !looking || !looking->finished)
        return exitFailure;
    float turned{ 0.0f };
    if (report("in the look", checkLook(*looking, plain, turned)))
        std::println("Locomotion look verified at 1/{} s: it turned the head by up to {:.2f} rad and moved no other joint but the neck, and the head came back", compareRate, turned);
    return exitCode;
}
}
