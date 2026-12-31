module aegis.editor.core;
import std;
import aegis.assets.data;

namespace aegis::editor
{
ImportSettingsDocument::ImportSettingsDocument(std::uint64_t file, std::string path, const assets::Sidecar& sidecar) :
    m_asset{ file },
    m_path{ std::move(path) },
    m_values{ readValues(sidecar) },
    m_saved{ m_values }
{
}

auto ImportSettingsDocument::fileName() const -> std::string_view
{
    const auto slash = m_path.rfind('/');
    return slash == std::string::npos ? std::string_view{ m_path } : std::string_view{ m_path }.substr(slash + 1);
}

auto ImportSettingsDocument::sidecarName() const -> std::string
{
    return std::format("{}.meta", fileName());
}

auto ImportSettingsDocument::value(std::string_view part, ImportSetting setting) const -> std::optional<bool>
{
    return valueIn(m_values, { .part = std::string{ part }, .setting = setting });
}

auto ImportSettingsDocument::set(std::string_view part, ImportSetting setting, std::optional<bool> value) -> bool
{
    if (setting == ImportSetting::StrictNames && value == false)
        value.reset(); // Off is the default
    if (value == this->value(part, setting))
        return false;
    Key key{ .part = std::string{ part }, .setting = setting };
    if (value)
        m_values.insert_or_assign(std::move(key), *value);
    else
        m_values.erase(key);
    return true;
}

auto ImportSettingsDocument::dirty() const -> bool
{
    return !m_removed && m_values != m_saved;
}

auto ImportSettingsDocument::dirty(std::string_view part) const -> bool
{
    return !m_removed && std::ranges::contains(edited(), part, &Key::part);
}

auto ImportSettingsDocument::reload(const assets::Sidecar& sidecar) -> bool
{
    auto saved = readValues(sidecar);
    auto values = saved;
    for (const auto& key : edited())
    {
        if (const auto edit = valueIn(m_values, key))
            values.insert_or_assign(key, *edit);
        else
            values.erase(key);
    }
    const bool changed = saved != m_saved;
    m_removed = false;
    m_values = std::move(values);
    m_saved = std::move(saved);
    return changed && dirty();
}

auto ImportSettingsDocument::markRemoved() -> bool
{
    const bool dropped = dirty();
    revert();
    m_removed = true;
    return dropped;
}

void ImportSettingsDocument::writeTo(assets::Sidecar& sidecar) const
{
    for (const auto& key : edited())
    {
        const auto value = valueIn(m_values, key);
        auto settings = sidecar.settings;
        if (!key.part.empty())
        {
            const auto part = sidecar.partSettings.find(key.part);
            settings = part == sidecar.partSettings.end() ? assets::ImportSettings{} : part->second;
        }
        switch (key.setting)
        {
        case ImportSetting::Srgb: settings.srgb = value; break;
        case ImportSetting::StrictNames: settings.strictNames = value.value_or(false); break;
        }
        if (key.part.empty())
            sidecar.settings = std::move(settings);
        else if (settings == assets::ImportSettings{})
            sidecar.partSettings.erase(key.part);
        else
            sidecar.partSettings.insert_or_assign(key.part, std::move(settings));
    }
}

auto ImportSettingsDocument::readValues(const assets::Sidecar& sidecar) -> Values
{
    Values values;
    if (sidecar.settings.srgb)
        values.emplace(Key{ .part = {}, .setting = ImportSetting::Srgb }, *sidecar.settings.srgb);
    if (sidecar.settings.strictNames)
        values.emplace(Key{ .part = {}, .setting = ImportSetting::StrictNames }, true);
    for (const auto& [part, settings] : sidecar.partSettings)
    {
        if (settings.srgb)
            values.emplace(Key{ .part = part, .setting = ImportSetting::Srgb }, *settings.srgb);
    }
    return values;
}

auto ImportSettingsDocument::valueIn(const Values& values, const Key& key) -> std::optional<bool>
{
    const auto found = values.find(key);
    return found == values.end() ? std::nullopt : std::optional{ found->second };
}

auto ImportSettingsDocument::edited() const -> std::vector<Key>
{
    std::vector<Key> keys;
    for (const auto& [key, value] : m_values)
    {
        if (valueIn(m_saved, key) != value)
            keys.push_back(key);
    }
    for (const auto& [key, value] : m_saved)
    {
        if (!m_values.contains(key))
            keys.push_back(key);
    }
    return keys;
}

auto ImportSettingsDocuments::open(std::uint64_t file, std::string path, const assets::Sidecar& sidecar) -> ImportSettingsDocument&
{
    if (auto* document = find(file))
        return *document;
    return m_documents.try_emplace(file, file, std::move(path), sidecar).first->second;
}

auto ImportSettingsDocuments::find(std::uint64_t file) -> ImportSettingsDocument*
{
    const auto found = m_documents.find(file);
    return found == m_documents.end() ? nullptr : &found->second;
}

auto ImportSettingsDocuments::find(std::uint64_t file) const -> const ImportSettingsDocument*
{
    const auto found = m_documents.find(file);
    return found == m_documents.end() ? nullptr : &found->second;
}

auto ImportSettingsDocuments::all() -> std::vector<ImportSettingsDocument*>
{
    std::vector<ImportSettingsDocument*> documents;
    for (auto& [asset, document] : m_documents)
        documents.push_back(&document);
    return documents;
}

auto ImportSettingsDocuments::dirty() const -> bool
{
    return std::ranges::any_of(m_documents, [](const auto& entry) { return entry.second.dirty(); });
}

auto ImportSettingsDocuments::unsaved() -> std::vector<ImportSettingsDocument*>
{
    auto documents = all();
    std::erase_if(documents, [](const auto* document) { return !document->dirty(); });
    return documents;
}

auto ImportSettingsDocuments::unsaved() const -> std::vector<const ImportSettingsDocument*>
{
    std::vector<const ImportSettingsDocument*> documents;
    for (const auto& [asset, document] : m_documents)
    {
        if (document.dirty())
            documents.push_back(&document);
    }
    return documents;
}

void ImportSettingsDocuments::revert()
{
    for (auto& [asset, document] : m_documents)
        document.revert();
}
}
