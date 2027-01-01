#include <doctest/doctest.h>

import std;
import test_support;

namespace
{
constexpr std::uint32_t width{ 800 };
constexpr std::uint32_t height{ 600 };

using Image = std::vector<std::byte>;

// A gray image of width x height RGBA8 pixels
auto grayImage() -> Image
{
    return Image(std::size_t{ width } * height * 4, std::byte{ 128 });
}

// Sets the red, green and blue of the first 'pixels' pixels
void paint(Image& image, std::size_t pixels, int value)
{
    for (std::size_t pixel = 0; pixel < pixels; ++pixel)
    {
        for (std::size_t channel = 0; channel < 3; ++channel)
            image[pixel * 4 + channel] = static_cast<std::byte>(value);
    }
}

auto compare(const Image& reference, const Image& frame) -> test_support::ImageComparison
{
    return test_support::compareImages(reference, frame, width, height);
}
}

TEST_SUITE("test_support::compareImages")
{
    TEST_CASE("an image matches itself")
    {
        const auto image = grayImage();
        const auto result = compare(image, image);
        CHECK(result.matches);
        CHECK(result.visiblePixels == 0);
        CHECK(result.rootMeanSquare == 0.0);
        CHECK(result.largest == 0);
    }

    TEST_CASE("a frame may have 48 visible pixels, not 49")
    {
        const auto reference = grayImage();
        auto frame = reference;
        SUBCASE("48 pixels off by 20 match")
        {
            paint(frame, 48, 148);
            const auto result = compare(reference, frame);
            CHECK(result.matches);
            CHECK(result.visiblePixels == 48);
            CHECK(result.largest == 20);
        }
        SUBCASE("49 pixels off by 20 don't, though their root mean square is within its limit")
        {
            paint(frame, 49, 148);
            const auto result = compare(reference, frame);
            CHECK_FALSE(result.matches);
            CHECK(result.visiblePixels == 49);
            CHECK(result.rootMeanSquare <= test_support::maxRootMeanSquare);
        }
        SUBCASE("a darker frame counts as a brighter one does")
        {
            paint(frame, 49, 108);
            CHECK(compare(reference, frame).visiblePixels == 49);
        }
        SUBCASE("a pixel off by 8 is not visible, one off by 9 is")
        {
            paint(frame, 2, 136);
            paint(frame, 1, 137);
            CHECK(compare(reference, frame).visiblePixels == 1);
        }
    }

    TEST_CASE("the root mean square refuses what the count of visible pixels lets through")
    {
        auto reference = grayImage();
        SUBCASE("48 pixels off by 255")
        {
            paint(reference, 48, 0);
            auto frame = reference;
            paint(frame, 48, 255);
            const auto result = compare(reference, frame);
            CHECK_FALSE(result.matches);
            CHECK(result.visiblePixels == 48);
            CHECK(result.largest == 255);
            CHECK(result.rootMeanSquare == doctest::Approx(2.55));
        }
        SUBCASE("every pixel off by 1")
        {
            auto frame = reference;
            paint(frame, std::size_t{ width } * height, 129);
            const auto result = compare(reference, frame);
            CHECK_FALSE(result.matches);
            CHECK(result.visiblePixels == 0);
            CHECK(result.rootMeanSquare == doctest::Approx(1.0));
        }
    }

    TEST_CASE("48 pixels off by 25 in every channel are just within the root mean square, by 26 they are not")
    {
        const auto reference = grayImage();
        auto frame = reference;
        paint(frame, 48, 153);
        CHECK(compare(reference, frame).matches);
        paint(frame, 48, 154);
        CHECK_FALSE(compare(reference, frame).matches);
    }

    TEST_CASE("one channel makes a pixel visible")
    {
        const auto reference = grayImage();
        for (std::size_t channel = 0; channel < 3; ++channel)
        {
            CAPTURE(channel);
            auto frame = reference;
            frame[channel] = std::byte{ 148 };
            const auto result = compare(reference, frame);
            CHECK(result.visiblePixels == 1);
            CHECK(result.largest == 20);
        }
    }

    TEST_CASE("alpha is ignored")
    {
        const auto reference = grayImage();
        auto frame = reference;
        for (std::size_t alpha = 3; alpha < frame.size(); alpha += 4)
            frame[alpha] = std::byte{ 0 };
        const auto result = compare(reference, frame);
        CHECK(result.matches);
        CHECK(result.visiblePixels == 0);
        CHECK(result.largest == 0);
    }

    TEST_CASE("an image of another size, or of no pixels, doesn't match")
    {
        const auto image = grayImage();
        CHECK_FALSE(test_support::compareImages(image, std::span{ image }.first(image.size() - 4), width, height).matches);
        CHECK_FALSE(test_support::compareImages(image, image, width, height - 1).matches);
        CHECK_FALSE(test_support::compareImages({}, {}, 0, 0).matches);
    }
}
