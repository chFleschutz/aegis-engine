module aegis.editor.core;
import std;

namespace aegis::editor
{
namespace
{
// The score of a matched character, and what a word start and a run of contiguous characters add; each character
// skipped between two matched ones takes the gap's away.
constexpr int matchScore = 16;
constexpr int wordStartBonus = 12;
constexpr int contiguousBonus = 10;
constexpr int gapPenalty = 1;

constexpr auto lower(char c) -> char
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

constexpr auto isUpper(char c) -> bool
{
    return c >= 'A' && c <= 'Z';
}

constexpr auto isLower(char c) -> bool
{
    return c >= 'a' && c <= 'z';
}

// Whether text[at] starts a word: the text's start, after a separator, or a capital after a lower case letter (camelCase).
auto wordStart(std::string_view text, std::size_t at) -> bool
{
    if (at == 0)
        return true;
    const char before = text[at - 1];
    return before == ' ' || before == '_' || before == '-' || before == '.' || before == '/' || (isLower(before) && isUpper(text[at]));
}

// Where 'pick' is in 'recent': 0 for the most recent; past the end for none.
auto recency(std::span<const PalettePick> recent, const PalettePick& pick) -> std::size_t
{
    return static_cast<std::size_t>(std::ranges::find(recent, pick) - recent.begin());
}
}

auto paletteSource(PaletteKind kind) -> PaletteSource
{
    switch (kind)
    {
    case PaletteKind::Action:
    case PaletteKind::Panel:
        return PaletteSource::Commands;
    case PaletteKind::Entity:
        return PaletteSource::Entities;
    case PaletteKind::Asset:
        return PaletteSource::Assets;
    case PaletteKind::Scene:
        return PaletteSource::Scenes;
    }
    std::unreachable();
}

auto palettePrefix(PaletteSource source) -> char
{
    switch (source)
    {
    case PaletteSource::Commands:
        return '>';
    case PaletteSource::Entities:
        return '@';
    case PaletteSource::Assets:
        return '#';
    case PaletteSource::Scenes:
        return ':';
    }
    std::unreachable();
}

auto parsePaletteQuery(std::string_view query) -> PaletteQuery
{
    const auto trimmed = [](std::string_view text) {
        while (!text.empty() && text.front() == ' ')
            text.remove_prefix(1);
        return std::string{ text };
    };
    for (const auto source : { PaletteSource::Commands, PaletteSource::Entities, PaletteSource::Assets, PaletteSource::Scenes })
    {
        if (query.starts_with(palettePrefix(source)))
            return { .source = source, .text = trimmed(query.substr(1)) };
    }
    return { .text = trimmed(query) };
}

auto paletteMatch(std::string_view pattern, std::string_view text) -> std::optional<int>
{
    if (pattern.empty())
        return 0;
    if (pattern.size() > text.size())
        return std::nullopt;

    // best[j]: the best score of the pattern's characters so far with the last one matched at text[j]
    constexpr int none = std::numeric_limits<int>::min();
    std::vector<int> best(text.size(), none);
    std::vector<int> next(text.size(), none);
    for (std::size_t j = 0; j < text.size(); ++j)
    {
        if (lower(text[j]) == lower(pattern[0]))
            best[j] = matchScore + (wordStart(text, j) ? wordStartBonus : 0);
    }
    for (std::size_t i = 1; i < pattern.size(); ++i)
    {
        std::ranges::fill(next, none);
        // The best of best[k] + gapPenalty * k over k < j - 1: the gap from k to j then costs gapPenalty * (j - 1 - k)
        int farthest = none;
        for (std::size_t j = 1; j < text.size(); ++j)
        {
            if (j >= 2 && best[j - 2] != none)
                farthest = std::max(farthest, best[j - 2] + gapPenalty * static_cast<int>(j - 2));
            if (lower(text[j]) != lower(pattern[i]))
                continue;
            int before = none;
            if (best[j - 1] != none)
                before = best[j - 1] + contiguousBonus;
            if (farthest != none)
                before = std::max(before, farthest - gapPenalty * static_cast<int>(j - 1));
            if (before != none)
                next[j] = before + matchScore + (wordStart(text, j) ? wordStartBonus : 0);
        }
        std::swap(best, next);
    }
    const int score = std::ranges::max(best);
    return score == none ? std::nullopt : std::optional{ score };
}

auto rankPalette(std::span<const PaletteEntry> entries, std::string_view query, std::span<const PalettePick> recent, std::size_t limit)
    -> std::vector<std::size_t>
{
    const auto parsed = parsePaletteQuery(query);
    std::vector<std::size_t> ranked;
    if (!parsed.source && parsed.text.empty())
    {
        for (const auto& pick : recent)
        {
            if (ranked.size() == limit)
                break;
            const auto found = std::ranges::find(entries, pick, &PaletteEntry::pick);
            if (found != entries.end())
                ranked.push_back(static_cast<std::size_t>(found - entries.begin()));
        }
        return ranked;
    }

    struct Candidate
    {
        std::size_t index;
        int score;
        std::size_t recency;
    };
    std::vector<Candidate> candidates;
    for (std::size_t index = 0; index < entries.size(); ++index)
    {
        const auto& entry = entries[index];
        if (!parsed.includes(entry.pick.kind))
            continue;
        if (const auto score = paletteMatch(parsed.text, entry.text))
            candidates.push_back({ .index = index, .score = *score, .recency = recency(recent, entry.pick) });
    }
    // The order is total (the text, then the index, last), so the rows don't swap places between two queries
    const auto better = [&entries](const Candidate& a, const Candidate& b) {
        if (a.score != b.score)
            return a.score > b.score;
        if (a.recency != b.recency)
            return a.recency < b.recency;
        const auto& textA = entries[a.index].text;
        const auto& textB = entries[b.index].text;
        if (textA.size() != textB.size())
            return textA.size() < textB.size();
        if (textA != textB)
            return textA < textB;
        return a.index < b.index;
    };
    const auto count = std::min(limit, candidates.size());
    std::ranges::partial_sort(candidates, candidates.begin() + static_cast<std::ptrdiff_t>(count), better);
    ranked.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
        ranked.push_back(candidates[i].index);
    return ranked;
}
}
