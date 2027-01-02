#include "glm_oracle.h"

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

import std;
import aegis.math;

namespace math = aegis::math;
using math::Float3;
using math::Float4x4;
using math::Quat;
using DoubleQuat = math::Quaternion<double>;

TYPE_TO_STRING_AS("float", float);
TYPE_TO_STRING_AS("double", double);

namespace
{
template<typename T, typename Rng>
auto randomRotation(Rng& rng) -> math::Quaternion<T>
{
    const auto axis = math::normalize(oracle::randomVector<math::Vector<T, 3>>(rng));
    return math::Quaternion<T>::fromAxisAngle(axis, oracle::randomScalar<T>(rng));
}

/// @brief A scale with every component at least 0.1 away from zero, of random sign
template<typename T, typename Rng>
auto randomScale(Rng& rng) -> math::Vector<T, 3>
{
    auto scale = oracle::randomVector<math::Vector<T, 3>>(rng);
    for (unsigned i = 0; i < 3; ++i)
    {
        if (math::abs(scale[i]) < T{ 0.1 })
            scale[i] = T{ 1 };
    }
    return scale;
}

/// @brief The same projection with y flipped, as the engine's builders produce it
template<typename G>
auto flipY(G projection) -> G
{
    projection[1][1] = -projection[1][1];
    return projection;
}

// The axes and directions are usable in constant expressions.
static_assert(math::worldRight == Float3{ 1.0f, 0.0f, 0.0f });
static_assert(math::worldForward == Float3{ 0.0f, 1.0f, 0.0f });
static_assert(math::worldUp == Float3{ 0.0f, 0.0f, 1.0f });
static_assert(math::forward(Quat::identity()) == math::worldForward);
static_assert(math::transformMatrix(Float3{}, Quat::identity(), Float3{ 1.0f }) == Float4x4::identity());
}

TEST_SUITE("math::transform")
{
    TEST_CASE_TEMPLATE("an identity rotation yields the world axes", T, float, double)
    {
        const auto identity = math::Quaternion<T>::identity();
        CHECK(math::forward(identity) == math::world::forward<T>);
        CHECK(math::right(identity) == math::world::right<T>);
        CHECK(math::up(identity) == math::world::up<T>);
    }

    TEST_CASE_TEMPLATE("transformMatrix matches glm's translate * rotate * scale", T, float, double)
    {
        using V3 = math::Vector<T, 3>;
        using G4 = glm::mat<4, 4, T>;
        const double tolerance = oracle::tolerance<T> * 10.0;
        std::mt19937 rng{ 445 };
        for (int sample = 0; sample < 50; ++sample)
        {
            CAPTURE(sample);
            const V3 location = oracle::randomVector<V3>(rng);
            const auto rotation = randomRotation<T>(rng);
            const V3 scale = randomScale<T>(rng);

            const G4 expected = glm::translate(G4{ T{ 1 } }, oracle::toGlmVec(location)) * glm::mat4_cast(oracle::toGlmQuat(rotation)) *
                                glm::scale(G4{ T{ 1 } }, oracle::toGlmVec(scale));
            oracle::checkMat(math::transformMatrix(location, rotation, scale), expected, tolerance);
        }
    }
}

TEST_SUITE("math::lookRotation")
{
    TEST_CASE_TEMPLATE("faces along forward with its up axis as near to up as it can be", T, float, double)
    {
        using V3 = math::Vector<T, 3>;
        const T tolerance = T(oracle::tolerance<T> * 10.0);
        std::mt19937 rng{ 21 };
        for (int sample = 0; sample < 50; ++sample)
        {
            CAPTURE(sample);
            const V3 forward = oracle::randomVector<V3>(rng); // Of any length, as up is
            const V3 up = oracle::randomVector<V3>(rng);
            const V3 along = math::normalize(forward);
            REQUIRE(math::length(math::cross(along, math::normalize(up))) > T{ 0.01 });

            const auto rotation = math::lookRotation(forward, up);
            CHECK(math::nearlyEqual(math::length(rotation), T{ 1 }, tolerance));
            CHECK(math::nearlyEqual(math::forward(rotation), along, tolerance));
            // The nearest to up of all the directions across forward: up without its part along forward
            CHECK(math::nearlyEqual(math::up(rotation), math::normalize(up - along * math::dot(up, along)), tolerance * T{ 10 }));
        }
    }

    TEST_CASE("takes the world's up by default")
    {
        CHECK(math::nearlyEqual(math::lookRotation(math::worldForward), Quat::identity()));
        const auto right = math::lookRotation(math::worldRight * 3.0f);
        CHECK(math::nearlyEqual(math::forward(right), math::worldRight));
        CHECK(math::nearlyEqual(math::up(right), math::worldUp));
    }

    TEST_CASE("straight up and straight down it takes the world's forward as up")
    {
        for (const auto& forward : { math::worldUp, -math::worldUp, math::worldUp * 5.0f })
        {
            CAPTURE(forward.z);
            const auto rotation = math::lookRotation(forward);
            CHECK(math::nearlyEqual(math::forward(rotation), math::normalize(forward)));
            CHECK(math::nearlyEqual(math::up(rotation), math::worldForward));
        }
    }

    TEST_CASE("along an up that is the world's forward it takes the world's right as up")
    {
        for (const auto& forward : { math::worldForward, -math::worldForward })
        {
            CAPTURE(forward.y);
            const auto rotation = math::lookRotation(forward, math::worldForward);
            CHECK(math::nearlyEqual(math::forward(rotation), forward));
            CHECK(math::nearlyEqual(math::up(rotation), math::worldRight));
        }
    }

    TEST_CASE("a zero up counts as one along forward")
    {
        CHECK(math::lookRotation(math::worldRight, Float3{}) == math::lookRotation(math::worldRight, math::worldRight));
        CHECK(math::nearlyEqual(math::up(math::lookRotation(math::worldRight, Float3{})), math::worldForward));
    }

    TEST_CASE("faces exactly along a forward that is nearly along up")
    {
        const auto up = math::normalize(Float3{ 1.0f, 2.0f, 3.0f });
        for (const float off : { 1e-2f, 1e-4f, 1e-5f, 2e-6f, 1e-7f })
        {
            CAPTURE(off);
            const auto forward = math::normalize(up + Float3{ off, 0.0f, 0.0f });
            const auto rotation = math::lookRotation(forward, up);
            CHECK(math::nearlyEqual(math::length(rotation), 1.0f));
            CHECK(math::nearlyEqual(math::forward(rotation), forward));
        }
    }

    TEST_CASE("a zero forward gives the identity")
    {
        CHECK(math::lookRotation(Float3{}) == Quat::identity());
        CHECK(math::lookRotation(Float3{}, math::worldRight) == Quat::identity());
    }
}

TEST_SUITE("math::decomposeTRS")
{
    TEST_CASE_TEMPLATE("round-trips random transforms, mirrored ones included", T, float, double)
    {
        using V3 = math::Vector<T, 3>;
        const double tolerance = sizeof(T) == sizeof(float) ? 1e-4 : 1e-10;
        std::mt19937 rng{ 445 };
        for (int sample = 0; sample < 100; ++sample)
        {
            CAPTURE(sample);
            const auto m = math::transformMatrix(oracle::randomVector<V3>(rng), randomRotation<T>(rng), randomScale<T>(rng));
            const auto [location, rotation, scale] = math::decomposeTRS(m);
            CHECK(math::length(rotation) == oracle::near(1.0, tolerance));
            oracle::checkMat(math::transformMatrix(location, rotation, scale), oracle::toGlmMat(m), tolerance);
        }
    }

    TEST_CASE("keeps a mirror as a negative x scale")
    {
        const Quat rotation = Quat::fromAxisAngle(math::worldUp, math::radians(30.0f)) *
                              Quat::fromAxisAngle(math::worldRight, math::radians(50.0f));
        const Float3 location{ 1.0f, -2.0f, 3.0f };

        SUBCASE("mirrored x axis")
        {
            const auto [t, q, s] = math::decomposeTRS(math::transformMatrix(location, rotation, Float3{ -1.0f, 2.0f, 1.0f }));
            oracle::checkVec(s, glm::vec3{ -1.0f, 2.0f, 1.0f }, 1e-5);
            oracle::checkQuat(q, oracle::toGlmQuat(rotation), 1e-5);
        }
        SUBCASE("mirrored y axis")
        {
            const auto [t, q, s] = math::decomposeTRS(math::transformMatrix(location, rotation, Float3{ 1.5f, -2.0f, 1.0f }));
            CHECK(s.x < 0.0f);
            CHECK(s.y > 0.0f);
            CHECK(s.z > 0.0f);
        }
    }

    TEST_CASE("a zero scale gives the identity rotation and no NaN")
    {
        const Quat rotation = Quat::fromAxisAngle(math::worldUp, math::radians(30.0f));
        const Float3 location{ 1.0f, -2.0f, 3.0f };
        const auto [t, q, s] = math::decomposeTRS(math::transformMatrix(location, rotation, Float3{ 0.0f, 2.0f, 1.0f }));
        CHECK(t == location);
        CHECK(q == Quat::identity());
        CHECK(s.x == 0.0f);
        CHECK(s.y == oracle::near(2.0, 1e-5));
        CHECK(s.z == oracle::near(1.0, 1e-5));
    }
}

TEST_SUITE("math::viewMatrix")
{
    TEST_CASE_TEMPLATE("matches glm's lookAtRH and its inverse", T, float, double)
    {
        using V3 = math::Vector<T, 3>;
        const double tolerance = oracle::tolerance<T> * 100.0; // glm's inverse on top
        std::mt19937 rng{ 445 };
        for (int sample = 0; sample < 50; ++sample)
        {
            CAPTURE(sample);
            const V3 location = oracle::randomVector<V3>(rng);
            V3 forward = oracle::randomVector<V3>(rng);
            if (math::length(math::cross(math::normalize(forward), math::world::up<T>)) < T{ 0.1 })
                forward = math::world::forward<T>;

            const auto g = glm::lookAtRH(oracle::toGlmVec(location), oracle::toGlmVec(location + forward), oracle::toGlmVec(math::world::up<T>));
            oracle::checkMat(math::viewMatrix(location, forward), g, tolerance);
            oracle::checkMat(math::inverseViewMatrix(location, forward), glm::inverse(g), tolerance);
        }
    }

    TEST_CASE_TEMPLATE("with an up of its own matches glm's lookAtRH and its inverse", T, float, double)
    {
        using V3 = math::Vector<T, 3>;
        const double tolerance = oracle::tolerance<T> * 100.0; // glm's inverse on top
        std::mt19937 rng{ 1050 };
        for (int sample = 0; sample < 50; ++sample)
        {
            CAPTURE(sample);
            const V3 location = oracle::randomVector<V3>(rng);
            const V3 forward = sample == 0 ? -math::world::up<T> : oracle::randomVector<V3>(rng); // Straight down once
            V3 up = math::normalize(oracle::randomVector<V3>(rng));
            if (math::length(math::cross(math::normalize(forward), up)) < T{ 0.1 })
                up = math::normalize(math::cross(forward, V3{ T{ 1 }, T{ 2 }, T{ 3 } }));

            const auto g = glm::lookAtRH(oracle::toGlmVec(location), oracle::toGlmVec(location + forward), oracle::toGlmVec(up));
            oracle::checkMat(math::viewMatrix(location, forward, up), g, tolerance);
            oracle::checkMat(math::inverseViewMatrix(location, forward, up), glm::inverse(g), tolerance);
        }
    }

    TEST_CASE_TEMPLATE("an up along the view gives a view without NaN", T, float, double)
    {
        using V3 = math::Vector<T, 3>;
        const V3 location{ T{ 3 }, T{ -4 }, T{ 2.5 } };
        const T tolerance = T(oracle::tolerance<T> * 10.0);
        for (const V3 forward : { math::world::up<T>, -math::world::up<T>, math::world::forward<T>, V3{ T{ 1 }, T{ 1 }, T{ 1 } } })
        {
            CAPTURE(forward.x);
            CAPTURE(forward.z);
            const auto view = math::viewMatrix(location, forward, math::normalize(forward));
            CHECK(math::nearlyEqual(view * math::inverseViewMatrix(location, forward, math::normalize(forward)), math::Matrix<T, 4, 4>::identity(), tolerance));
            CHECK(math::nearlyEqual(-V3{ view.row(2) }, math::normalize(forward), tolerance));
        }
    }

    TEST_CASE_TEMPLATE("the inverse view times the view is the identity", T, float, double)
    {
        using V3 = math::Vector<T, 3>;
        const V3 location{ T{ 3 }, T{ -4 }, T{ 2.5 } };
        const V3 forward{ T{ 0.3 }, T{ 1 }, T{ -0.2 } };
        const auto view = math::viewMatrix(location, forward);
        const auto inverseView = math::inverseViewMatrix(location, forward);
        const T tolerance = T(oracle::tolerance<T> * 10.0);
        CHECK(math::nearlyEqual(view * inverseView, math::Matrix<T, 4, 4>::identity(), tolerance));
        CHECK(math::nearlyEqual(inverseView * view, math::Matrix<T, 4, 4>::identity(), tolerance));
    }
}

TEST_SUITE("math::projection")
{
    TEST_CASE_TEMPLATE("perspective is glm's perspectiveRH_ZO with y flipped and near and far swapped", T, float, double)
    {
        const double tolerance = oracle::tolerance<T> * 10.0;
        std::mt19937 rng{ 445 };
        for (int sample = 0; sample < 50; ++sample)
        {
            CAPTURE(sample);
            const T fovY = math::radians(T{ 20 } + math::abs(oracle::randomScalar<T>(rng)) * T{ 10 }); // 20..120 degrees
            const T aspect = T{ 0.25 } + math::abs(oracle::randomScalar<T>(rng)) / T{ 2 };
            const T near = T{ 0.01 } + math::abs(oracle::randomScalar<T>(rng));
            const T far = near + T{ 1 } + math::abs(oracle::randomScalar<T>(rng)) * T{ 100 };
            oracle::checkMat(math::perspective<T>(fovY, aspect, near, far), flipY(glm::perspectiveRH_ZO(fovY, aspect, far, near)), tolerance);
        }
    }

    TEST_CASE_TEMPLATE("orthographic is glm's orthoRH_ZO of a centred box with y flipped and near and far swapped", T, float, double)
    {
        const double tolerance = oracle::tolerance<T> * 10.0;
        std::mt19937 rng{ 445 };
        for (int sample = 0; sample < 50; ++sample)
        {
            CAPTURE(sample);
            const T halfWidth = T{ 0.1 } + math::abs(oracle::randomScalar<T>(rng));
            const T halfHeight = T{ 0.1 } + math::abs(oracle::randomScalar<T>(rng));
            const T near = oracle::randomScalar<T>(rng);
            const T far = near + T{ 1 } + math::abs(oracle::randomScalar<T>(rng)) * T{ 10 };
            oracle::checkMat(math::orthographic<T>(halfWidth, halfHeight, near, far),
                flipY(glm::orthoRH_ZO(-halfWidth, halfWidth, -halfHeight, halfHeight, far, near)), tolerance);
        }
    }

    TEST_CASE("maxScale is the longest column without shear")
    {
        const auto rotation = Quat::fromEuler(Float3{ 0.4f, -0.7f, 1.1f });
        const auto model = math::transformMatrix(Float3{ 5.0f, 6.0f, 7.0f }, rotation, Float3{ 1.0f, -3.0f, 2.0f });
        CHECK(math::maxScale(math::Float3x3{ model }) == oracle::near(3.0, 1e-5));
        CHECK(math::maxScale(math::Float3x3{ Float4x4::identity() }) == 1.0f);
    }

    TEST_CASE("maxScale holds every vector a sheared matrix lengthens")
    {
        // Turned by 45 degrees, then scaled along one axis: both columns in the plane are sqrt(5) long, the scale is 3
        const auto turned = math::transformMatrix(Float3{ 0.0f }, Quat::fromAxisAngle(Float3{ 0.0f, 0.0f, 1.0f }, math::radians(45.0f)), Float3{ 1.0f });
        const auto stretch = math::transformMatrix(Float3{ 0.0f }, Quat::identity(), Float3{ 3.0f, 1.0f, 1.0f });
        const auto sheared = math::Float3x3{ stretch * turned };
        CHECK(math::length(sheared.column(0)) < 2.5f);
        CHECK(math::maxScale(sheared) == oracle::near(3.0, 1e-5));

        // Bounds the growth of any direction, whatever the shear
        std::mt19937 rng{ 7 };
        for (int i = 0; i < 200; ++i)
        {
            const auto first = math::transformMatrix(Float3{ 0.0f }, randomRotation<float>(rng), randomScale<float>(rng));
            const auto second = math::transformMatrix(Float3{ 0.0f }, randomRotation<float>(rng), randomScale<float>(rng));
            const auto linear = math::Float3x3{ first * second };
            const float bound = math::maxScale(linear) * 1.0001f;
            for (int j = 0; j < 20; ++j)
                CHECK(math::length(linear * math::normalize(oracle::randomVector<Float3>(rng))) <= bound);
        }
    }

    TEST_CASE("perspective maps near to nearDepth, 1, far to farDepth, 0, and up to negative y")
    {
        CHECK(math::nearDepth == 1.0f);
        CHECK(math::farDepth == 0.0f);
        const float near = 0.1f;
        const float far = 100.0f;
        const auto projection = math::perspective<float>(math::radians(60.0f), 16.0f / 9.0f, near, far);
        const auto ndc = [&](Float3 view) {
            const auto clip = projection * math::Float4{ view, 1.0f };
            return Float3{ clip } / clip.w;
        };
        CHECK(ndc(Float3{ 0.0f, 0.0f, -near }).z == oracle::near(math::nearDepth, 1e-5));
        CHECK(ndc(Float3{ 0.0f, 0.0f, -far }).z == oracle::near(math::farDepth, 1e-5));
        CHECK(ndc(Float3{ 0.0f, 1.0f, -1.0f }).y < 0.0f);
    }

    TEST_CASE("orthographic matches the sun shadow's hand-written projection")
    {
        const float halfWidth = 12.5f;
        const float depth = 80.0f;
        auto expected = Float4x4::identity();
        expected[0, 0] = 1.0f / halfWidth;
        expected[1, 1] = -1.0f / halfWidth;
        expected[2, 2] = 1.0f / depth;
        expected[2, 3] = 1.0f;
        CHECK(math::orthographic<float>(halfWidth, halfWidth, 0.0f, depth) == expected);
    }
}
