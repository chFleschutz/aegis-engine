module aegis.asset_library;

import std;
import aegis.assets.data;
import aegis.assets.store;
import aegis.core;
import aegis.reflect;
import aegis.serialize;
import aegis.ui;

// The cook's walk and its pak (docs/asset-system.md, "Import cache and cooking"): which assets a shipped game needs, and
// the pak that holds them as the development store does.

namespace aegis
{
namespace
{
using assets::AssetEntry;
using assets::AssetId;
using assets::AssetStore;

// An entry as messages name it: its path, and its key for a part.
auto nameOf(const AssetEntry& entry) -> std::string
{
    return entry.key.empty() ? std::format("'{}'", entry.path) : std::format("'{}' ({})", entry.path, entry.key);
}

// The folder 'path' names as the start of the paths under it, with or without its '/'.
auto folderPrefix(std::string_view path) -> std::string
{
    std::string folder{ path };
    while (folder.ends_with('/'))
        folder.pop_back();
    return folder + '/';
}

// The folder of the engine content for the editor alone, which is no starting point of a cook.
constexpr std::string_view engineEditorFolder{ "editor/" };

// Whether 'id' names a material template, as MaterialTemplates::find has it: the cook makes none to ask.
auto isMaterialTemplate(AssetId id) -> bool
{
    return id == assets::engine::pbrTemplate || id == assets::engine::unlitTemplate;
}

// The failures of a cook, each its own line of one error.
class Failures
{
public:
    void add(AssetLibraryErrorCode code, std::string message)
    {
        if (m_messages.empty())
            m_code = code;
        m_messages.push_back(std::move(message));
    }

    [[nodiscard]] auto empty() const -> bool { return m_messages.empty(); }
    [[nodiscard]] auto size() const -> std::size_t { return m_messages.size(); }

    [[nodiscard]] auto error(std::string_view what) const -> std::unexpected<AssetLibraryError>
    {
        auto message = std::format("{} ({} failure{}):", what, m_messages.size(), m_messages.size() == 1 ? "" : "s");
        for (const auto& each : m_messages)
            message += std::format("\n  {}", each);
        return makeError(m_code, std::move(message));
    }

private:
    AssetLibraryErrorCode m_code{ AssetLibraryErrorCode::NotFound };
    std::vector<std::string> m_messages;
};

// Where a walk packs what it takes: the development store it walks, whose import cache entries a pak holds, and the pak.
struct Packing
{
    const assets::ProjectStore& store;
    assets::PakWriter& pak;
};

// The walk of collectCookSet and cookPak: what it took so far, and what it has yet to look into. With a Packing it adds
// each asset to the pak as it visits it, so a model file loads once: its load serves the walk and the pak, and goes
// when its visit ends.
class CookWalk
{
public:
    // The library's job system (none: the calling thread) imports the parts of a model file the import cache lacks.
    // 'exclude' is what the roots leave out (cookPak).
    CookWalk(AssetLibrary& library, const reflect::TypeRegistry& types, std::optional<Packing> packing = {}, std::span<const std::string> exclude = {}) :
        m_store{ library.store() },
        m_project{ library.projectStore() },
        m_types{ types },
        m_jobs{ library.jobs() },
        m_packing{ packing },
        m_exclude{ exclude }
    {
        for (const auto& entry : m_store.entries())
            m_files[{ entry.root, entry.path }].push_back(entry.id);
    }

    // Every asset it took, sorted by ID; 'what' heads the error that lists the failures.
    auto run(std::span<const AssetId> roots, std::string_view what) -> std::expected<std::vector<AssetId>, AssetLibraryError>
    {
        for (const auto id : roots)
            take(id, nullptr);
        // Once the pak cannot be written (a full disk), every other asset would fail the same way
        const auto stopped = [this] { return m_packing && m_packing->pak.failed(); };
        while (!(m_pending.empty() && m_models.empty()) && !stopped())
        {
            const auto id = next();
            visit(*m_store.find(id));
        }
        // A model visited after the reference may have recorded the part it names
        for (auto& [id, message] : m_missing)
        {
            if (!stopped() && !m_store.find(id))
                m_failures.add(AssetLibraryErrorCode::NotFound, std::move(message));
        }
        if (!m_failures.empty())
        {
            auto failed = m_failures.error(what);
            for (const auto& sidecar : m_report.sidecars)
                failed.error().message += std::format("\n{}", describe(sidecar));
            return failed;
        }
        return std::vector<AssetId>{ m_taken.begin(), m_taken.end() };
    }

    // The sidecars it wrote and its warnings.
    [[nodiscard]] auto takeReport() -> CookReport { return std::move(m_report); }

private:
    // The next asset to visit: the model files last, by their IDs. A model leads to no other model, so the order, which
    // is that of the pak's blobs, does not depend on whether a reference to a model's part was known before the walk.
    // Nor does a part wait here while its model is visited, which replaces the store's entries of the file.
    auto next() -> AssetId
    {
        if (m_pending.empty())
            return m_models.extract(m_models.begin()).value();
        const auto id = m_pending.back();
        m_pending.pop_back();
        return id;
    }

    static auto isModelFile(const AssetEntry& entry) -> bool { return entry.key.empty() && assets::importerFor(entry.path) == "model"; }

    // The failure of 'referrer', which references the asset 'id' that no store has.
    static auto missingReference(const AssetEntry& referrer, AssetId id) -> std::string
    {
        return std::format("{} references the asset {}, which does not exist", nameOf(referrer), id);
    }

    // Takes 'id', which 'referrer' references (null for a root).
    void take(AssetId id, const AssetEntry* referrer)
    {
        if (!id.valid() || m_taken.contains(id))
            return;
        const auto* entry = m_store.find(id);
        if (!entry)
        {
            m_missing.emplace_back(id, referrer ? missingReference(*referrer, id) : std::format("the asset {} does not exist", id));
            return;
        }
        m_taken.insert(id);
        noteExcluded(*entry, referrer);
        if (isModelFile(*entry))
            m_models.insert(id);
        else
            m_pending.push_back(id);
    }

    // Warns that 'entry', which it takes for 'referrer' (null for a root), is cooked though cook.exclude names it. Once
    // per file, as a model's parts come with it, and never for a root's file: cook.include names that one itself.
    void noteExcluded(const AssetEntry& entry, const AssetEntry* referrer)
    {
        if (entry.root != AssetStore::projectRoot || !cookExcludes(m_exclude, entry.path))
            return;
        if (m_noted.insert(entry.path).second && referrer)
            m_report.warnings.push_back(std::format("'{}' is in cook.exclude but cooked all the same: {} references it", entry.path, nameOf(*referrer)));
    }

    void visit(const AssetEntry& entry)
    {
        if (isModelFile(entry))
            return visitModel(entry);
        const auto failures = m_failures.size();
        visitReferences(entry);
        // A file that failed is not packed: one that cannot be read would fail a second time. A template may have failed
        // before, for a material that names it
        const auto found = m_templates.find(entry.id);
        if (m_failures.size() == failures && (found == m_templates.end() || found->second))
            pack(entry);
    }

    // Takes what 'entry', not a model file, references.
    void visitReferences(const AssetEntry& entry)
    {
        if (!entry.key.empty())
        {
            // A part of a model file loads with its file
            if (const auto owner = m_store.find(entry.root, entry.path))
                take(*owner, &entry);
        }
        else if (entry.type == serialize::Scene::assetType)
            visitScene(entry);
        else if (entry.type == assets::Material::assetType)
            visitMaterial(entry);
        else if (isMaterialTemplate(entry.id))
            (void)templateOf(entry); // A file that fails is not packed
        else if (entry.type == serialize::UiDocument::assetType)
            visitUiDocument(entry);
        else if (entry.type == ui::Theme::assetType)
            visitTheme(entry);
    }

    // Adds 'entry' to the pak, if the walk packs; 'model' is the load of a model file, null for any other asset.
    void pack(const AssetEntry& entry, assets::ModelLoad* model = nullptr);

    // The text of the native file 'entry'; none after a failure.
    auto read(const AssetEntry& entry) -> std::optional<std::string>
    {
        auto text = m_store.read(entry);
        if (!text)
        {
            m_failures.add(AssetLibraryErrorCode::ReadFailed, std::format("{} cannot be read: {}", nameOf(entry), assets::describe(text.error())));
            return std::nullopt;
        }
        return std::move(*text);
    }

    void parseFailed(const AssetEntry& entry, const serialize::Error& error)
    {
        m_failures.add(AssetLibraryErrorCode::ReadFailed, std::format("{} cannot be parsed: {}", nameOf(entry), serialize::describe(error)));
    }

    // The AssetRef fields of 'fields', an object node of the type 'type' (whole or partial, as overrides hold it).
    void takeFields(const reflect::TypeInfo& type, const reflect::Node& fields, const AssetEntry& referrer)
    {
        for (const auto& member : fields.items)
        {
            const auto* field = type.findField(member.key);
            if (!field || field->kind != reflect::FieldKind::AssetRef || member.kind != reflect::Node::Kind::String || member.text.empty())
                continue;
            if (const auto id = AssetId::parse(member.text))
                take(*id, &referrer);
            else
                m_failures.add(AssetLibraryErrorCode::ReadFailed, std::format("{}: line {}: '{}' is no asset ID", nameOf(referrer), member.line, member.text));
        }
    }

    void takeTheme(const ui::ThemeStates& states, const AssetEntry& referrer)
    {
        for (const auto& properties : states.states)
        {
            if (properties.font)
                take(AssetId{ properties.font->id() }, &referrer);
            for (const auto& box : properties.styleBoxes | std::views::values)
            {
                if (const auto* texture = std::get_if<ui::TextureStyleBox>(&box))
                    take(AssetId{ texture->texture.id() }, &referrer);
            }
        }
    }

    void visitScene(const AssetEntry& entry)
    {
        const auto text = read(entry);
        if (!text)
            return;
        const auto scene = serialize::parseScene(*text, m_types);
        if (!scene)
            return parseFailed(entry, scene.error());
        for (const auto& entity : scene->entities)
        {
            for (const auto& component : entity.components)
                takeFields(*component.type, component.fields, entry);
            for (const auto& script : entity.scripts)
                takeFields(*script.type, script.fields, entry);
            for (const auto& overrides : entity.overrides)
            {
                for (const auto& component : overrides.components)
                    takeFields(*component.type, component.fields, entry);
            }
        }
    }

    void visitMaterial(const AssetEntry& entry)
    {
        const auto text = read(entry);
        if (!text)
            return;
        const auto material = serialize::parseMaterial(*text);
        if (!material)
            return parseFailed(entry, material.error());
        const AssetId templateId{ material->templateId };
        const auto* templateEntry = m_store.find(templateId);
        if (!isMaterialTemplate(templateId))
        {
            // Not left to the walk's end as take does: a part recorded by then is no template either
            if (templateEntry)
                m_failures.add(AssetLibraryErrorCode::InvalidValue, std::format("{}: {} is not a material template", nameOf(entry), templateId));
            else
                m_failures.add(AssetLibraryErrorCode::NotFound, missingReference(entry, templateId));
            return;
        }
        take(templateId, &entry);
        const auto* materialTemplate = templateEntry ? templateOf(*templateEntry) : nullptr;
        if (!materialTemplate)
            return;
        // Each value as the loader reads it, which draws the checker for a file with one it cannot take
        for (const auto& value : material->parameters.items)
        {
            const auto parameter = std::ranges::find(materialTemplate->parameters, value.key, &assets::TemplateParameter::name);
            const auto type = parameter != materialTemplate->parameters.end() ? std::optional{ assets::parameterType(parameter->defaultValue) } : std::nullopt;
            const auto read = detail::materialFileParameter(type, value);
            if (!read)
                m_failures.add(read.error().code, std::format("{}: line {}: {}", nameOf(entry), value.line, describe(read.error())));
            else if (const auto* texture = std::get_if<AssetId>(&*read))
                take(*texture, &entry);
        }
    }

    // The material template of the file 'entry', read once per walk; null after a failure, which the first call adds.
    auto templateOf(const AssetEntry& entry) -> const assets::MaterialTemplateDesc*
    {
        const auto [found, added] = m_templates.try_emplace(entry.id);
        if (const auto text = added ? read(entry) : std::nullopt)
        {
            if (auto file = serialize::parseTemplate(*text))
                found->second = std::move(file->desc);
            else
                parseFailed(entry, file.error());
        }
        return found->second ? &*found->second : nullptr;
    }

    void takeControl(const serialize::UiControl& control, const AssetEntry& referrer)
    {
        takeFields(*control.type, control.fields, referrer);
        takeTheme(control.themeOverrides, referrer);
        for (const auto& child : control.children)
            takeControl(child, referrer);
    }

    void visitUiDocument(const AssetEntry& entry)
    {
        const auto text = read(entry);
        if (!text)
            return;
        const auto document = serialize::parseUiDocument(*text, m_types);
        if (!document)
            return parseFailed(entry, document.error());
        takeControl(document->root, entry);
    }

    void visitTheme(const AssetEntry& entry)
    {
        const auto text = read(entry);
        if (!text)
            return;
        const auto theme = serialize::parseTheme(*text);
        if (!theme)
            return parseFailed(entry, theme.error());
        for (const auto& each : theme->theme.entries | std::views::values)
            takeTheme(each.properties, entry);
    }

    // Every part of the model file 'file' (a pak holds them with their file), and the external images it names. A part
    // its import gives that the sidecar lacks is recorded there first, before the file is packed with its sidecar.
    void visitModel(const AssetEntry& file)
    {
        const auto entry = file; // Recording parts moves the store's entries
        auto imported = m_store.loadModel(entry, m_jobs);
        if (!imported)
        {
            m_failures.add(AssetLibraryErrorCode::ReadFailed, std::format("{} cannot be imported: {}", nameOf(entry), assets::describe(imported.error())));
            return;
        }
        const auto& model = imported->model;
        for (const auto& image : model.images)
        {
            if (image.uri.empty())
                continue;
            const auto path = assets::detail::externalImagePath(entry.path, image.uri);
            const auto id = path ? m_store.find(entry.root, *path) : std::nullopt;
            if (id)
                take(*id, &entry);
            else
                m_failures.add(AssetLibraryErrorCode::NotFound, std::format("{} names the image '{}', which is no asset", nameOf(entry), image.uri));
        }

        // The keys the library gives the parts as it loads the model (AssetLoaderContext::registerModelParts)
        assets::SubAssetKeys keys{ entry.settings.strictNames };
        const auto imageKeys = assets::embeddedImageKeys(model, keys);
        const auto partKeys = imageKeys.and_then([&](const auto& images) { return detail::modelPartKeys(images, detail::modelShape(model), keys); });
        if (!partKeys)
        {
            m_failures.add(AssetLibraryErrorCode::ReadFailed, std::format("{} has parts without keys: {}", nameOf(entry), assets::describe(partKeys.error())));
            return;
        }
        if (const auto warning = keys.warning(); !warning.empty())
            log::warn("{} has {}", nameOf(entry), warning);
        recordParts(entry, *partKeys);
        // Those of the sidecar that the import no longer gives too
        for (const auto id : m_files.at({ entry.root, entry.path }))
            take(id, &entry);
        pack(entry, &*imported);
    }

    // Records the parts 'keys' of the model file 'entry' (a copy) as a load does, and takes them. A part its sidecar
    // lacks and cannot get is a failure: a shipped game could not record it either.
    void recordParts(const AssetEntry& entry, const detail::ModelPartKeys& keys)
    {
        const auto recorded = detail::recordModelParts(m_project, entry, detail::readFileSidecar(m_store, m_project, entry), keys);
        if (!recorded)
        {
            m_failures.add(AssetLibraryErrorCode::ReadFailed, std::format("{}: its parts cannot be recorded: {}", nameOf(entry), assets::describe(recorded.error())));
            return;
        }
        const auto sidecar = assets::sidecarPath(entry.path).generic_string();
        if (!recorded->saved)
        {
            // As the lines to add by hand: the editor would not write them either
            std::string lines;
            for (const auto& key : recorded->added)
                lines += std::format("{}\"{}\": \"{}\"", lines.empty() ? "" : ", ", key, recorded->ids.at(key));
            m_failures.add(AssetLibraryErrorCode::ReadFailed,
                std::format("{}: its sidecar '{}' lacks the parts {} and is not rewritten ({}); add them to it by hand", nameOf(entry), sidecar, lines,
                    assets::describe(recorded->saved.error())));
            return;
        }
        if (!recorded->added.empty())
            m_report.sidecars.push_back({ .file = sidecar, .parts = recorded->added });
        for (const auto id : recorded->ids | std::views::values)
            take(id, &entry);
    }

    const AssetStore& m_store;
    assets::ProjectStore* m_project; // m_store if it is the development store, else null
    const reflect::TypeRegistry& m_types;
    core::JobSystem* m_jobs;
    std::optional<Packing> m_packing;                                            // None for a walk that only collects
    std::map<std::pair<std::size_t, std::string>, std::vector<AssetId>> m_files; // The IDs of each file's assets
    std::span<const std::string> m_exclude;
    std::set<std::string> m_noted;                                              // The excluded files it took (noteExcluded)
    std::map<AssetId, std::optional<assets::MaterialTemplateDesc>> m_templates; // Those read (templateOf), none for one that failed
    std::set<AssetId> m_taken;
    std::vector<AssetId> m_pending;                         // Taken but not visited yet, without the model files
    std::set<AssetId> m_models;                             // The model files taken but not visited yet
    std::vector<std::pair<AssetId, std::string>> m_missing; // References no asset had when they were found, and their failures
    Failures m_failures;
    CookReport m_report;
};

auto bytesOf(std::string_view text) -> std::vector<std::byte>
{
    const auto bytes = std::as_bytes(std::span{ text });
    return { bytes.begin(), bytes.end() };
}

// The model file 'entry' as a pak holds it: its import cache entry (model.json and the files it names), an embedded
// image's file replaced by its texture blob. 'model' is the file's load, which gets the embedded images' settings.
auto addModel(const Packing& packing, const AssetEntry& entry, assets::ModelData& model, std::string sidecar) -> std::expected<void, std::string>
{
    const auto& store = packing.store;
    // The embedded images' settings are in the sidecar, as the loader reads them (gpu_assets.cpp's prepareModel)
    const auto parsed = assets::parseSidecar(sidecar);
    if (!parsed)
        return std::unexpected{ std::format("its sidecar: {}", assets::describe(parsed.error())) };
    assets::SubAssetKeys keys{ parsed->settings.strictNames };
    const auto imageKeys = assets::embeddedImageKeys(model, keys);
    if (!imageKeys)
        return std::unexpected{ assets::describe(imageKeys.error()) };
    assets::applyEmbeddedImageSettings(*parsed, *imageKeys, model);

    const auto directory = store.importCache().entryDirectory(store.absolutePath(entry), entry.settings);
    if (!directory)
        return std::unexpected{ assets::describe(directory.error()) };
    auto json = core::readFile(*directory / "model.json");
    if (!json)
        return std::unexpected{ std::move(json.error()) };
    const auto names = assets::modelEntryFiles(*json, entry.path);
    if (!names)
        return std::unexpected{ assets::describe(names.error()) };
    std::map<std::string, std::vector<std::byte>, std::less<>> files;
    for (const auto& name : *names)
    {
        auto bytes = core::readFile(*directory / name);
        if (!bytes)
            return std::unexpected{ std::move(bytes.error()) };
        files.emplace(name, std::move(*bytes));
    }
    // The embedded images' files are the last ones, in the images' order
    const auto embeddedCount = std::ranges::count_if(model.images, [](const auto& image) { return !image.encoded.empty(); });
    auto embedded = names->end() - embeddedCount;
    for (const auto& image : model.images)
    {
        if (image.encoded.empty())
            continue;
        // An import that just ran decoded the image already; a load from the import cache has no pixels
        const auto* decoded = image.data.pixels.empty() ? nullptr : &image.data;
        const auto texture = store.loadEmbeddedTexture(image.encoded, { .name = image.name, .srgb = assets::textureSrgb(image.settings, image.srgb) }, decoded);
        if (!texture)
            return std::unexpected{ std::format("its image '{}': {}", image.name, assets::describe(texture.error())) };
        auto blob = assets::writeTextureBlob(texture->texture, 0);
        if (!blob)
            return std::unexpected{ std::format("its image '{}': {}", image.name, assets::describe(blob.error())) };
        files[*embedded++] = std::move(*blob);
    }
    return packing.pak.addModel(entry, *json, files, std::move(sidecar)).transform_error([](const assets::Error& error) { return assets::describe(error); });
}

using Blobs = std::vector<std::vector<std::byte>>;

// The blobs of the asset 'entry' (not a model file's main asset): none for a part, a texture blob for a texture or an
// environment, the bytes of an audio file or of a file read as it is.
auto blobsOf(const assets::ProjectStore& store, const AssetEntry& entry) -> std::expected<Blobs, std::string>
{
    Blobs blobs;
    if (!entry.key.empty())
        return blobs;
    const auto importer = assets::importerFor(entry.path);
    if (importer == "texture" || importer == "environment")
    {
        const auto texture = importer == "texture"
                                 ? store.loadTexture(entry, { .name = entry.path, .srgb = assets::textureSrgb(entry.settings, true) })
                                 : store.loadTexture(entry, { .name = entry.path, .environment = true });
        if (!texture)
            return std::unexpected{ assets::describe(texture.error()) };
        auto blob = assets::writeTextureBlob(texture->texture, 0);
        if (!blob)
            return std::unexpected{ assets::describe(blob.error()) };
        blobs.push_back(std::move(*blob));
        return blobs;
    }
    if (importer == "audio")
    {
        auto audio = store.loadAudio(entry);
        if (!audio)
            return std::unexpected{ assets::describe(audio.error()) };
        blobs.push_back(std::move(audio->bytes));
        return blobs;
    }
    const auto text = store.read(entry);
    if (!text)
        return std::unexpected{ assets::describe(text.error()) };
    blobs.push_back(bytesOf(*text));
    return blobs;
}

void CookWalk::pack(const AssetEntry& entry, assets::ModelLoad* model)
{
    if (!m_packing)
        return;
    auto sidecar = entry.key.empty() ? m_packing->store.sidecar(entry).value_or("") : std::string{};
    auto added = std::expected<void, std::string>{};
    if (model)
        added = addModel(*m_packing, entry, model->model, std::move(sidecar));
    else
        added = blobsOf(m_packing->store, entry).and_then([&](const Blobs& blobs) {
            return m_packing->pak.add(entry, blobs, std::move(sidecar)).transform_error([](const assets::Error& error) { return assets::describe(error); });
        });
    if (!added)
        m_failures.add(AssetLibraryErrorCode::ReadFailed, std::format("{} cannot be cooked: {}", nameOf(entry), added.error()));
}
}

auto cookExcludes(std::span<const std::string> exclude, std::string_view path) -> bool
{
    return std::ranges::any_of(exclude, [&](const std::string& each) { return path == each || path.starts_with(folderPrefix(each)); });
}

auto cookRoots(const AssetLibrary& library, std::span<const std::string> include, std::span<const std::string> exclude)
    -> std::expected<std::vector<assets::AssetId>, AssetLibraryError>
{
    const auto& store = library.store();
    std::set<AssetId> roots;
    for (const auto& entry : store.entries())
    {
        const auto scene = entry.root == AssetStore::projectRoot && entry.key.empty() && entry.path.ends_with(".scene");
        const auto engine = entry.root == AssetStore::engineRoot && !entry.path.starts_with(engineEditorFolder);
        if ((scene && !cookExcludes(exclude, entry.path)) || engine)
            roots.insert(entry.id);
    }
    Failures failures;
    for (const auto& path : include)
    {
        if (const auto id = store.find(AssetStore::projectRoot, path))
        {
            roots.insert(*id);
            continue;
        }
        // A folder: every asset under it
        const auto folder = folderPrefix(path);
        auto found = false;
        for (const auto& entry : store.entries())
        {
            if (entry.root != AssetStore::projectRoot || !entry.path.starts_with(folder))
                continue;
            found = true;
            if (!cookExcludes(exclude, entry.path))
                roots.insert(entry.id);
        }
        if (!found)
            failures.add(AssetLibraryErrorCode::NotFound, std::format("the project file names '{}' to cook (in cook.include or as its icon), which is neither an asset of the project nor a folder of assets", path));
    }
    for (const auto& path : exclude)
    {
        const auto named = [&](const AssetEntry& entry) { return entry.root == AssetStore::projectRoot && cookExcludes({ &path, 1 }, entry.path); };
        if (std::ranges::none_of(store.entries(), named))
            failures.add(AssetLibraryErrorCode::NotFound, std::format("cook.exclude of the project file names '{}', which is neither an asset of the project nor a folder of assets", path));
    }
    if (!failures.empty())
        return failures.error("The cook cannot find what the project file names");
    return std::vector<AssetId>{ roots.begin(), roots.end() };
}

auto describe(const RecordedSidecar& sidecar) -> std::string
{
    auto text = std::format("Recorded new parts in the sidecar '{}': ", sidecar.file);
    for (std::size_t i = 0; i < sidecar.parts.size(); ++i)
        text += std::format("{}{}", i == 0 ? "" : ", ", sidecar.parts[i]);
    return text;
}

auto collectCookSet(AssetLibrary& library, const reflect::TypeRegistry& types, std::span<const assets::AssetId> roots)
    -> std::expected<std::vector<assets::AssetId>, AssetLibraryError>
{
    return CookWalk{ library, types }.run(roots, "The cook cannot collect the game's assets");
}

auto cookPak(AssetLibrary& library, const reflect::TypeRegistry& types, std::span<const assets::AssetId> roots,
    const std::filesystem::path& pak, std::span<const std::string> exclude) -> std::expected<CookedPak, AssetLibraryError>
{
    const auto* store = library.projectStore();
    if (!store)
        return makeError(AssetLibraryErrorCode::Unsupported, "cannot cook: the asset store is not the development store");
    auto writer = assets::PakWriter::create(pak);
    if (!writer)
        return makeError(AssetLibraryErrorCode::ReadFailed, writer.error(), "The cook cannot start the pak");
    CookWalk walk{ library, types, Packing{ .store = *store, .pak = *writer }, exclude };
    if (const auto packed = walk.run(roots, "The cook cannot pack the game's assets"); !packed)
        return std::unexpected{ packed.error() };
    return CookedPak{ .pak = std::move(*writer), .report = walk.takeReport() };
}
}
