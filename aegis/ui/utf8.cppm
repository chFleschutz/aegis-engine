// aegis.ui:utf8: UTF-8 decoding and encoding one codepoint at a time, shared by the text layout and the text field.
// An implementation partition: aegis.ui's own, kept out of what its importers see.
module aegis.ui:utf8;
import std;

namespace aegis::ui
{
constexpr char32_t replacementCharacter = 0xFFFD;

// One codepoint of UTF-8 text and the bytes it takes
struct Utf8Unit
{
    char32_t codepoint{ 0 };
    std::size_t length{ 1 };
};

// The codepoint starting at byte `at` (below text.size()): U+FFFD and one byte for a byte that does not start a valid
// sequence (an overlong form, a surrogate, a value past U+10FFFF or a sequence cut short)
auto decodeUtf8At(std::string_view text, std::size_t at) -> Utf8Unit
{
    const auto lead = static_cast<std::uint8_t>(text[at]);
    if (lead < 0x80)
        return { .codepoint = lead, .length = 1 };
    std::size_t length = 0;
    char32_t codepoint = 0;
    char32_t smallest = 0;
    if ((lead & 0xE0) == 0xC0)
    {
        length = 2;
        codepoint = lead & 0x1Fu;
        smallest = 0x80;
    }
    else if ((lead & 0xF0) == 0xE0)
    {
        length = 3;
        codepoint = lead & 0x0Fu;
        smallest = 0x800;
    }
    else if ((lead & 0xF8) == 0xF0)
    {
        length = 4;
        codepoint = lead & 0x07u;
        smallest = 0x10000;
    }

    bool valid = length > 0 && at + length <= text.size();
    for (std::size_t k = 1; valid && k < length; ++k)
    {
        const auto next = static_cast<std::uint8_t>(text[at + k]);
        valid = (next & 0xC0) == 0x80;
        codepoint = (codepoint << 6) | (next & 0x3Fu);
    }
    valid = valid && codepoint >= smallest && codepoint <= 0x10FFFF && (codepoint < 0xD800 || codepoint > 0xDFFF);
    if (!valid)
        return { .codepoint = replacementCharacter, .length = 1 };
    return { .codepoint = codepoint, .length = length };
}

// Appends `codepoint` (a valid one, not a surrogate) to `text` as UTF-8
void appendUtf8(std::string& text, char32_t codepoint)
{
    const auto byte = [](char32_t value) { return static_cast<char>(static_cast<std::uint8_t>(value)); };
    if (codepoint < 0x80)
    {
        text += byte(codepoint);
    }
    else if (codepoint < 0x800)
    {
        text += byte(0xC0 | (codepoint >> 6));
        text += byte(0x80 | (codepoint & 0x3F));
    }
    else if (codepoint < 0x10000)
    {
        text += byte(0xE0 | (codepoint >> 12));
        text += byte(0x80 | ((codepoint >> 6) & 0x3F));
        text += byte(0x80 | (codepoint & 0x3F));
    }
    else
    {
        text += byte(0xF0 | (codepoint >> 18));
        text += byte(0x80 | ((codepoint >> 12) & 0x3F));
        text += byte(0x80 | ((codepoint >> 6) & 0x3F));
        text += byte(0x80 | (codepoint & 0x3F));
    }
}
}
