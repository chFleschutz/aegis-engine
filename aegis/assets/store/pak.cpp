module aegis.assets.store;
import std;
import aegis.core;

namespace aegis::assets
{
namespace
{
static_assert(std::endian::native == std::endian::little, "The pak is written and read as little-endian memory");

constexpr std::array<char, 4> pakMagic{ 'A', 'E', 'G', 'P' };
constexpr std::size_t headerSize{ 64 };
constexpr std::size_t entryRowSize{ 40 };
constexpr std::size_t pathRowSize{ 24 };
constexpr std::size_t blobRowSize{ 16 };
constexpr std::uint64_t blobAlignment{ 16 };
// The root of the named blobs, after AssetStore::projectRoot and AssetStore::engineRoot
constexpr std::size_t metaRoot{ 2 };
constexpr std::uint32_t none{ 0xffff'ffff };
// How much of a file is in memory at once as blobs are copied and paks compared
constexpr std::size_t chunkSize{ 4 * 1024 * 1024 };

auto alignUp(std::uint64_t value, std::uint64_t alignment) -> std::uint64_t
{
    return (value + alignment - 1) / alignment * alignment;
}

// Appends little-endian values to a byte vector.
class ByteWriter
{
public:
    explicit ByteWriter(std::vector<std::byte>& out) :
        m_out{ out }
    {
    }

    template<typename T>
    auto put(T value) -> void
    {
        const auto bytes = std::as_bytes(std::span{ &value, 1 });
        m_out.insert(m_out.end(), bytes.begin(), bytes.end());
    }

    auto putBytes(std::span<const std::byte> bytes) -> void { m_out.insert(m_out.end(), bytes.begin(), bytes.end()); }

private:
    std::vector<std::byte>& m_out;
};

// Reads little-endian values at offsets of a byte span; the caller checks the span holds them.
template<typename T>
auto get(std::span<const std::byte> bytes, std::size_t offset) -> T
{
    T value{};
    std::memcpy(&value, bytes.data() + offset, sizeof(T));
    return value;
}

// The strings of a pak, each written once.
class StringBlock
{
public:
    auto add(std::string_view text) -> std::uint32_t
    {
        if (const auto found = m_offsets.find(text); found != m_offsets.end())
            return found->second;
        const auto offset = static_cast<std::uint32_t>(m_bytes.size());
        ByteWriter writer{ m_bytes };
        writer.put(static_cast<std::uint32_t>(text.size()));
        writer.putBytes(std::as_bytes(std::span{ text }));
        m_offsets.emplace(std::string{ text }, offset);
        return offset;
    }

    [[nodiscard]] auto bytes() const -> std::span<const std::byte> { return m_bytes; }

private:
    std::vector<std::byte> m_bytes;
    std::map<std::string, std::uint32_t, std::less<>> m_offsets;
};

struct PakTables
{
    std::span<const std::byte> bytes; // From the start of the pak to the end of its string block
    std::uint64_t stringsOffset{ 0 };
    std::uint64_t stringsSize{ 0 };
};

// The string at 'offset' of the string block, or none if it reaches past the block.
auto readString(const PakTables& tables, std::uint32_t offset) -> std::optional<std::string>
{
    if (std::uint64_t{ offset } + 4 > tables.stringsSize)
        return std::nullopt;
    const auto start = tables.stringsOffset + offset;
    const auto length = get<std::uint32_t>(tables.bytes, start);
    if (std::uint64_t{ offset } + 4 + length > tables.stringsSize)
        return std::nullopt;
    const auto* chars = reinterpret_cast<const char*>(tables.bytes.data() + start + 4);
    return std::string{ chars, length };
}

auto cannotWrite(const std::filesystem::path& path) -> std::unexpected<Error>
{
    return makeError(ErrorCode::FileNotFound, std::format("Cannot write '{}'", path.generic_string()));
}

auto writeBytes(std::ostream& stream, std::span<const std::byte> bytes) -> void
{
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

// The next bytes of 'stream', as many as 'buffer' holds unless the stream ends.
auto readChunk(std::istream& stream, std::span<std::byte> buffer) -> std::span<const std::byte>
{
    stream.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
    return buffer.first(static_cast<std::size_t>(stream.gcount()));
}

// Whether both files can be read and hold the same bytes.
auto sameContents(const std::filesystem::path& a, const std::filesystem::path& b) -> bool
{
    std::error_code errorA;
    std::error_code errorB;
    const auto size = std::filesystem::file_size(a, errorA);
    if (size != std::filesystem::file_size(b, errorB) || errorA || errorB)
        return false;
    std::ifstream streamA{ a, std::ios::binary };
    std::ifstream streamB{ b, std::ios::binary };
    std::vector<std::byte> bufferA(chunkSize);
    std::vector<std::byte> bufferB(chunkSize);
    for (std::uintmax_t compared = 0; compared < size;)
    {
        const auto chunk = readChunk(streamA, bufferA);
        if (chunk.empty() || !std::ranges::equal(chunk, readChunk(streamB, bufferB)))
            return false;
        compared += chunk.size();
    }
    return true;
}
}

// A file opened for writing and reading back, truncated, and deleted with this object unless it was moved into place.
class TemporaryFile
{
public:
    explicit TemporaryFile(std::filesystem::path path) :
        m_path{ std::move(path) },
        m_stream{ m_path, std::ios::binary | std::ios::in | std::ios::out | std::ios::trunc },
        m_owned{ m_stream.is_open() }
    {
    }
    ~TemporaryFile()
    {
        m_stream.close(); // Windows deletes no open file
        std::error_code error;
        if (m_owned)
            std::filesystem::remove(m_path, error);
    }
    TemporaryFile(const TemporaryFile&) = delete;
    auto operator=(const TemporaryFile&) -> TemporaryFile& = delete;

    [[nodiscard]] auto path() const -> const std::filesystem::path& { return m_path; }
    [[nodiscard]] auto stream() -> std::fstream& { return m_stream; }

    // Renames the closed file to 'target', replacing it.
    auto moveTo(const std::filesystem::path& target) -> std::error_code
    {
        std::error_code error;
        std::filesystem::rename(m_path, target, error);
        m_owned = static_cast<bool>(error);
        return error;
    }

private:
    std::filesystem::path m_path;
    std::fstream m_stream;
    bool m_owned; // Whether the file is this object's to delete
};

struct PakWriter::Output
{
    Output(std::filesystem::path pakPath, std::filesystem::path blobsPath) :
        pak{ std::move(pakPath) },
        blobs{ std::move(blobsPath) }
    {
    }

    std::filesystem::path pak;
    TemporaryFile blobs;
    std::uint64_t size{ 0 }; // The temporary file's
};

PakWriter::PakWriter(std::unique_ptr<Output> output) :
    m_output{ std::move(output) }
{
}

PakWriter::~PakWriter() = default;
PakWriter::PakWriter(PakWriter&&) noexcept = default;
auto PakWriter::operator=(PakWriter&&) noexcept -> PakWriter& = default;

auto PakWriter::create(const std::filesystem::path& pak) -> std::expected<PakWriter, Error>
{
    // What a writer killed in write left; its blob file is truncated below
    auto left = pak;
    left += ".tmp";
    std::error_code error;
    if (std::filesystem::is_regular_file(left, error))
        std::filesystem::remove(left, error);

    auto blobs = pak;
    blobs += ".blobs.tmp";
    auto output = std::make_unique<Output>(pak, blobs);
    if (!output->blobs.stream())
        return cannotWrite(blobs);
    return PakWriter{ std::move(output) };
}

auto PakWriter::failed() const -> bool
{
    return m_output && !m_output->blobs.stream();
}

auto PakWriter::append(std::span<const std::span<const std::byte>> blobs) -> std::expected<std::vector<Blob>, Error>
{
    if (!m_output)
        return makeError(ErrorCode::InvalidArgument, "The pak is written already");
    auto& stream = m_output->blobs.stream();
    auto& size = m_output->size;
    std::vector<Blob> written;
    written.reserve(blobs.size());
    for (const auto blob : blobs)
    {
        constexpr std::array<std::byte, blobAlignment> padding{};
        const auto offset = alignUp(size, blobAlignment);
        writeBytes(stream, std::span{ padding }.first(offset - size));
        writeBytes(stream, blob);
        size = offset + blob.size();
        written.push_back({ .offset = offset, .size = blob.size() });
    }
    // A full disk is the error of the add that filled it, not of a later one
    if (!stream.flush())
        return cannotWrite(m_output->blobs.path());
    return written;
}

auto PakWriter::add(const AssetEntry& entry, const std::vector<std::vector<std::byte>>& blobs, std::string sidecar) -> std::expected<void, Error>
{
    const std::vector<std::span<const std::byte>> spans{ std::from_range, blobs };
    return addBlobs(entry, spans, std::move(sidecar));
}

auto PakWriter::addBlobs(const AssetEntry& entry, std::span<const std::span<const std::byte>> blobs, std::string sidecar) -> std::expected<void, Error>
{
    if (!entry.id.valid())
        return makeError(ErrorCode::InvalidArgument, std::format("The asset '{}' '{}' has no ID", entry.path, entry.key));
    if (entry.root != AssetStore::projectRoot && entry.root != AssetStore::engineRoot)
        return makeError(ErrorCode::InvalidArgument, std::format("The asset {} ('{}') is in root {}, not the project's or the engine's", entry.id, entry.path, entry.root));
    if (m_ids.contains(entry.id))
        return makeError(ErrorCode::InvalidArgument, std::format("The pak has an asset with the ID {} ('{}') already", entry.id, entry.path));
    if (m_paths.contains({ entry.root, entry.path, entry.key }))
        return makeError(ErrorCode::InvalidArgument, std::format("The pak has an asset at '{}' '{}' already ({} is another)", entry.path, entry.key, entry.id));
    if (!sidecar.empty())
    {
        if (!entry.key.empty())
            return makeError(ErrorCode::InvalidArgument, std::format("The part {} ('{}' of '{}') has a sidecar; only a file's main asset has one", entry.id, entry.key, entry.path));
        if (auto parsed = parseSidecar(sidecar); !parsed)
            return makeError(parsed.error().code, std::format("The sidecar of {} ('{}'): {}", entry.id, entry.path, parsed.error().message));
    }
    auto written = append(blobs);
    if (!written)
        return std::unexpected{ std::move(written.error()) };
    m_ids.insert(entry.id);
    m_paths.insert({ entry.root, entry.path, entry.key });
    auto kept = entry;
    kept.settings = {};
    m_assets.push_back({ .entry = std::move(kept), .sidecar = std::move(sidecar), .blobs = std::move(*written) });
    return {};
}

auto PakWriter::addModel(const AssetEntry& entry, std::span<const std::byte> modelEntry, const std::map<std::string, std::vector<std::byte>, std::less<>>& files,
    std::string sidecar) -> std::expected<void, Error>
{
    const auto names = modelEntryFiles(modelEntry, entry.path);
    if (!names)
        return std::unexpected{ names.error() };
    std::vector<std::span<const std::byte>> blobs;
    blobs.reserve(names->size() + 1);
    blobs.push_back(modelEntry);
    for (const auto& name : *names)
    {
        const auto found = files.find(name);
        if (found == files.end())
            return makeError(ErrorCode::InvalidArgument, std::format("The model entry of {} ('{}') names the file '{}', which is not given", entry.id, entry.path, name));
        blobs.push_back(found->second);
    }
    return addBlobs(entry, blobs, std::move(sidecar));
}

auto PakWriter::addNamed(std::string name, std::span<const std::byte> bytes) -> std::expected<void, Error>
{
    if (name.empty())
        return makeError(ErrorCode::InvalidArgument, "A named blob needs a name");
    if (m_named.contains(name))
        return makeError(ErrorCode::InvalidArgument, std::format("The pak has a blob named '{}' already", name));
    const auto written = append(std::span{ &bytes, 1 });
    if (!written)
        return std::unexpected{ written.error() };
    m_named.emplace(std::move(name), written->front());
    return {};
}

auto PakWriter::write() -> std::expected<void, Error>
{
    if (!m_output)
        return makeError(ErrorCode::InvalidArgument, "The pak is written already");
    const auto output = std::move(m_output); // Its temporary file goes when this returns
    if (!output->blobs.stream())
        return cannotWrite(output->blobs.path());

    std::vector<const Asset*> assets;
    for (const auto& asset : m_assets)
        assets.push_back(&asset);
    std::ranges::sort(assets, {}, [](const Asset* asset) { return asset->entry.id; });

    struct PathRow
    {
        std::size_t root{ 0 };
        std::string_view path;
        std::string_view key;
        AssetId id;
        std::uint32_t blob{ none };
    };

    StringBlock strings;
    std::vector<std::byte> entryTable;
    std::vector<Blob> blobs;
    std::vector<PathRow> paths;
    ByteWriter entryWriter{ entryTable };
    for (const auto* asset : assets)
    {
        const auto& entry = asset->entry;
        entryWriter.put(entry.id.value);
        entryWriter.put(strings.add(entry.type));
        entryWriter.put(static_cast<std::uint32_t>(entry.root));
        entryWriter.put(strings.add(entry.path));
        entryWriter.put(strings.add(entry.key));
        entryWriter.put(asset->sidecar.empty() ? none : strings.add(asset->sidecar));
        entryWriter.put(static_cast<std::uint32_t>(blobs.size()));
        entryWriter.put(static_cast<std::uint32_t>(asset->blobs.size()));
        entryWriter.put(std::uint32_t{ 0 });
        blobs.append_range(asset->blobs);
        paths.push_back({ .root = entry.root, .path = entry.path, .key = entry.key, .id = entry.id });
    }
    for (const auto& [name, blob] : m_named)
    {
        paths.push_back({ .root = metaRoot, .path = name, .key = {}, .id = {}, .blob = static_cast<std::uint32_t>(blobs.size()) });
        blobs.push_back(blob);
    }
    std::ranges::sort(paths, {}, [](const PathRow& row) { return std::tie(row.root, row.path, row.key); });

    std::vector<std::byte> pathTable;
    ByteWriter pathWriter{ pathTable };
    for (const auto& row : paths)
    {
        pathWriter.put(static_cast<std::uint32_t>(row.root));
        pathWriter.put(strings.add(row.path));
        pathWriter.put(strings.add(row.key));
        pathWriter.put(row.blob);
        pathWriter.put(row.id.value);
    }

    const std::uint64_t entriesOffset{ headerSize };
    const auto pathsOffset = entriesOffset + entryTable.size();
    const auto blobTableOffset = pathsOffset + pathTable.size();
    const auto stringsOffset = blobTableOffset + blobs.size() * blobRowSize;
    const auto stringsSize = strings.bytes().size();

    std::vector<std::byte> blobTable;
    ByteWriter blobWriter{ blobTable };
    const auto blobsOffset = alignUp(stringsOffset + stringsSize, blobAlignment);
    for (const auto& blob : blobs)
    {
        blobWriter.put(blobsOffset + blob.offset);
        blobWriter.put(blob.size);
    }

    std::vector<std::byte> out;
    ByteWriter writer{ out };
    writer.putBytes(std::as_bytes(std::span{ pakMagic }));
    writer.put(pakVersion);
    writer.put(static_cast<std::uint32_t>(assets.size()));
    writer.put(static_cast<std::uint32_t>(paths.size()));
    writer.put(static_cast<std::uint32_t>(blobs.size()));
    writer.put(std::uint32_t{ 0 });
    writer.put(entriesOffset);
    writer.put(pathsOffset);
    writer.put(blobTableOffset);
    writer.put(stringsOffset);
    writer.put(static_cast<std::uint64_t>(stringsSize));
    writer.putBytes(entryTable);
    writer.putBytes(pathTable);
    writer.putBytes(blobTable);
    writer.putBytes(strings.bytes());
    if (!blobs.empty())
        out.resize(blobsOffset);

    auto path = output->pak;
    path += ".tmp";
    TemporaryFile file{ path };
    writeBytes(file.stream(), out);
    auto& source = output->blobs.stream();
    source.seekg(0);
    std::vector<std::byte> buffer(chunkSize);
    for (std::uint64_t copied = 0; copied < output->size && file.stream();)
    {
        const auto chunk = readChunk(source, buffer);
        if (chunk.empty())
            return makeError(ErrorCode::FileNotFound, std::format("Cannot read back '{}'", output->blobs.path().generic_string()));
        writeBytes(file.stream(), chunk);
        copied += chunk.size();
    }
    file.stream().close();
    if (!file.stream())
        return cannotWrite(path);

    // A cook that changes nothing leaves the pak, and its write time, as it was
    if (sameContents(path, output->pak))
        return {};
    if (const auto error = file.moveTo(output->pak))
        return makeError(ErrorCode::FileNotFound, std::format("Cannot replace '{}': {}", output->pak.generic_string(), error.message()));
    return {};
}

PakStore::PakStore(std::filesystem::path path) :
    m_path{ std::move(path) }
{
}

auto PakStore::open(const std::filesystem::path& path) -> std::expected<std::unique_ptr<PakStore>, Error>
{
    const auto name = path.generic_string();
    const auto invalid = [&](std::string message) { return makeError(ErrorCode::InvalidData, std::format("Pak '{}': {}", name, message)); };

    std::error_code error;
    const auto fileSize = std::filesystem::file_size(path, error);
    std::ifstream stream{ path, std::ios::binary };
    if (error || !stream)
        return makeError(ErrorCode::FileNotFound, std::format("Cannot read the pak '{}'", name));

    std::vector<std::byte> header(headerSize);
    if (fileSize < headerSize || !stream.read(reinterpret_cast<char*>(header.data()), headerSize))
        return invalid(std::format("truncated: {} bytes, less than its header", fileSize));
    if (!std::ranges::equal(std::span{ header }.first(4), std::as_bytes(std::span{ pakMagic })))
        return makeError(ErrorCode::DecodeFailed, std::format("'{}' is no pak (wrong magic)", name));
    if (const auto version = get<std::uint32_t>(header, 4); version != pakVersion)
        return makeError(ErrorCode::UnsupportedFormat, std::format("Pak '{}' is version {}, not {}", name, version, pakVersion));

    const auto entryCount = get<std::uint32_t>(header, 8);
    const auto pathCount = get<std::uint32_t>(header, 12);
    const auto blobCount = get<std::uint32_t>(header, 16);
    const auto entriesOffset = get<std::uint64_t>(header, 24);
    const auto pathsOffset = get<std::uint64_t>(header, 32);
    const auto blobTableOffset = get<std::uint64_t>(header, 40);
    const auto stringsOffset = get<std::uint64_t>(header, 48);
    const auto stringsSize = get<std::uint64_t>(header, 56);

    // The tables follow the header in order, the string block last
    if (entriesOffset != headerSize || pathsOffset != entriesOffset + std::uint64_t{ entryCount } * entryRowSize || blobTableOffset != pathsOffset + std::uint64_t{ pathCount } * pathRowSize || stringsOffset != blobTableOffset + std::uint64_t{ blobCount } * blobRowSize)
    {
        return invalid("corrupt header: its table offsets do not match its counts");
    }
    const auto tablesEnd = stringsOffset + stringsSize;
    if (stringsSize > fileSize || tablesEnd > fileSize)
        return invalid(std::format("truncated: its tables end at {}, past its {} bytes", tablesEnd, fileSize));

    std::vector<std::byte> tableBytes(tablesEnd);
    std::ranges::copy(header, tableBytes.begin());
    if (!stream.read(reinterpret_cast<char*>(tableBytes.data() + headerSize), static_cast<std::streamsize>(tablesEnd - headerSize)))
        return invalid("truncated tables");
    const PakTables tables{ .bytes = tableBytes, .stringsOffset = stringsOffset, .stringsSize = stringsSize };

    std::unique_ptr<PakStore> store{ new PakStore{ path } };

    store->m_blobs.reserve(blobCount);
    for (std::uint32_t i = 0; i < blobCount; ++i)
    {
        const auto row = blobTableOffset + std::uint64_t{ i } * blobRowSize;
        const Blob blob{ .offset = get<std::uint64_t>(tableBytes, row), .size = get<std::uint64_t>(tableBytes, row + 8) };
        if (blob.offset < tablesEnd || blob.size > fileSize || blob.offset > fileSize - blob.size)
            return invalid(std::format("blob {} at {} ({} bytes) is outside its blobs, which end at {}", i, blob.offset, blob.size, fileSize));
        store->m_blobs.push_back(blob);
    }

    store->m_entries.reserve(entryCount);
    store->m_records.reserve(entryCount);
    for (std::uint32_t i = 0; i < entryCount; ++i)
    {
        const auto row = entriesOffset + std::uint64_t{ i } * entryRowSize;
        const AssetId id{ get<std::uint64_t>(tableBytes, row) };
        const auto root = get<std::uint32_t>(tableBytes, row + 12);
        const auto type = readString(tables, get<std::uint32_t>(tableBytes, row + 8));
        auto entryPath = readString(tables, get<std::uint32_t>(tableBytes, row + 16));
        auto key = readString(tables, get<std::uint32_t>(tableBytes, row + 20));
        const auto sidecarOffset = get<std::uint32_t>(tableBytes, row + 24);
        const Record record{
            .firstBlob = get<std::uint32_t>(tableBytes, row + 28),
            .blobCount = get<std::uint32_t>(tableBytes, row + 32),
            .sidecar = sidecarOffset == none ? std::nullopt : readString(tables, sidecarOffset),
        };
        if (!id.valid())
            return invalid(std::format("entry {} has no ID", i));
        if (!store->m_entries.empty() && id <= store->m_entries.back().id)
        {
            const auto what = id == store->m_entries.back().id ? "a duplicate ID" : "an ID out of order";
            return invalid(std::format("entry {} ({}) has {}", i, id, what));
        }
        if (!type || !entryPath || !key || (sidecarOffset != none && !record.sidecar))
            return invalid(std::format("entry {} ({}) names a string past its string block", i, id));
        if (root != projectRoot && root != engineRoot)
            return invalid(std::format("entry {} ({}, '{}') is in the unknown root {}", i, id, *entryPath, root));
        if (std::uint64_t{ record.firstBlob } + record.blobCount > blobCount)
            return invalid(std::format("entry {} ({}, '{}') names blobs past its blob table", i, id, *entryPath));

        AssetEntry entry{ .id = id, .root = root, .path = std::move(*entryPath), .key = std::move(*key), .type = *type, .settings = {} };
        if (record.sidecar)
        {
            const auto parsed = parseSidecar(*record.sidecar);
            if (!parsed)
                return invalid(std::format("entry {} ({}, '{}') has an unreadable sidecar: {}", i, id, entry.path, describe(parsed.error())));
            entry.settings = parsed->settings;
        }
        store->m_entries.push_back(std::move(entry));
        store->m_records.push_back(record);
    }

    store->m_paths.reserve(pathCount);
    for (std::uint32_t i = 0; i < pathCount; ++i)
    {
        const auto row = pathsOffset + std::uint64_t{ i } * pathRowSize;
        const auto root = get<std::uint32_t>(tableBytes, row);
        auto rowPath = readString(tables, get<std::uint32_t>(tableBytes, row + 4));
        auto key = readString(tables, get<std::uint32_t>(tableBytes, row + 8));
        const auto blob = get<std::uint32_t>(tableBytes, row + 12);
        const AssetId id{ get<std::uint64_t>(tableBytes, row + 16) };
        if (!rowPath || !key)
            return invalid(std::format("path {} names a string past its string block", i));
        PathRow pathRow{ .root = root, .path = std::move(*rowPath), .key = std::move(*key), .id = id, .blob = blob };
        if (root != projectRoot && root != engineRoot && root != metaRoot)
            return invalid(std::format("path {} ('{}' '{}') is in the unknown root {}", i, pathRow.path, pathRow.key, root));
        if (root == metaRoot ? blob >= blobCount : !store->find(id))
            return invalid(std::format("path {} ('{}' '{}') names an asset or blob the pak lacks", i, pathRow.path, pathRow.key));
        if (!store->m_paths.empty())
        {
            const auto& last = store->m_paths.back();
            const auto order = std::tie(pathRow.root, pathRow.path, pathRow.key) <=> std::tie(last.root, last.path, last.key);
            if (order <= 0)
                return invalid(std::format("path {} ('{}' '{}') is {}", i, pathRow.path, pathRow.key, order == 0 ? "a duplicate path" : "out of order"));
        }
        store->m_paths.push_back(std::move(pathRow));
    }
    // One path per asset: each entry's own, and no other
    for (const auto& entry : store->m_entries)
    {
        if (store->find(entry.root, entry.path, entry.key) != entry.id)
            return invalid(std::format("the path table lacks the asset {} ('{}' '{}')", entry.id, entry.path, entry.key));
    }
    const auto assetPaths = std::ranges::count_if(store->m_paths, [](const PathRow& row) { return row.root != metaRoot; });
    if (static_cast<std::size_t>(assetPaths) != entryCount)
        return invalid(std::format("the path table has {} paths of assets for its {} entries", assetPaths, entryCount));
    return store;
}

auto PakStore::find(AssetId id) const -> const AssetEntry*
{
    const auto found = std::ranges::lower_bound(m_entries, id, {}, &AssetEntry::id);
    return found != m_entries.end() && found->id == id ? &*found : nullptr;
}

auto PakStore::findPath(std::size_t root, std::string_view path, std::string_view key) const -> const PathRow*
{
    const auto wanted = std::tie(root, path, key);
    const auto found = std::ranges::lower_bound(m_paths, wanted, {}, [](const PathRow& row) {
        return std::tuple<const std::size_t&, std::string_view, std::string_view>{ row.root, row.path, row.key };
    });
    if (found == m_paths.end() || found->root != root || found->path != path || found->key != key)
        return nullptr;
    return &*found;
}

auto PakStore::find(std::size_t root, std::string_view path, std::string_view key) const -> std::optional<AssetId>
{
    if (root == metaRoot)
        return std::nullopt;
    const auto* row = findPath(root, path, key);
    return row ? std::optional{ row->id } : std::nullopt;
}

auto PakStore::entries() const -> std::span<const AssetEntry>
{
    return m_entries;
}

auto PakStore::record(const AssetEntry& entry, std::uint32_t blobs) const -> std::expected<const Record*, Error>
{
    const auto* found = find(entry.id);
    if (!found)
        return makeError(ErrorCode::InvalidArgument, std::format("Pak '{}' has no asset {} ('{}')", m_path.generic_string(), entry.id, entry.path));
    const auto& record = m_records[static_cast<std::size_t>(found - m_entries.data())];
    if (record.blobCount < blobs)
    {
        return makeError(ErrorCode::InvalidData,
            std::format("Pak '{}': the asset {} ('{}' '{}') has {} blobs, not {}", m_path.generic_string(), entry.id, entry.path, entry.key, record.blobCount, blobs));
    }
    return &record;
}

auto PakStore::readBlob(std::uint32_t blob, std::string_view owner) const -> std::expected<std::vector<std::byte>, Error>
{
    const auto& range = m_blobs[blob];
    std::ifstream stream{ m_path, std::ios::binary };
    if (!stream)
        return makeError(ErrorCode::FileNotFound, std::format("Cannot read the pak '{}' for {}", m_path.generic_string(), owner));
    std::vector<std::byte> bytes(range.size);
    if (!stream.seekg(static_cast<std::streamoff>(range.offset)) || !stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(range.size)))
    {
        return makeError(ErrorCode::InvalidData,
            std::format("Pak '{}': blob {} of {} ends past the file ({} bytes at {})", m_path.generic_string(), blob, owner, range.size, range.offset));
    }
    return bytes;
}

auto PakStore::loadModel(const AssetEntry& entry, core::JobSystem*) const -> std::expected<ModelLoad, Error>
{
    const auto found = record(entry, 1);
    if (!found)
        return std::unexpected{ found.error() };
    const auto& model = **found;
    const auto owner = std::format("the model {} ('{}')", entry.id, entry.path);
    const auto json = readBlob(model.firstBlob, owner);
    if (!json)
        return std::unexpected{ json.error() };
    const auto name = std::format("{}:{}", m_path.generic_string(), entry.path);
    const auto files = modelEntryFiles(*json, name);
    if (!files)
        return std::unexpected{ files.error() };
    if (files->size() + 1 != model.blobCount)
    {
        return makeError(ErrorCode::InvalidData,
            std::format("Pak '{}': the model {} ('{}') names {} files and has {} blobs besides its entry", m_path.generic_string(), entry.id, entry.path, files->size(), model.blobCount - 1));
    }
    auto loaded = readModelEntry(*json, name, [&](std::string_view file) -> std::optional<std::vector<std::byte>> {
        const auto index = std::ranges::find(*files, file) - files->begin();
        auto bytes = readBlob(model.firstBlob + 1 + static_cast<std::uint32_t>(index), owner);
        return bytes ? std::optional{ std::move(*bytes) } : std::nullopt;
    });
    if (!loaded)
        return makeError(loaded.error().code, std::format("Pak '{}': the model {} ('{}'): {}", m_path.generic_string(), entry.id, entry.path, loaded.error().message));
    return ModelLoad{ .model = std::move(*loaded), .cached = true };
}

auto PakStore::modelImages(const AssetEntry& entry) const -> std::expected<std::vector<std::string>, Error>
{
    const auto found = record(entry, 1);
    if (!found)
        return std::unexpected{ found.error() };
    const auto json = readBlob((*found)->firstBlob, std::format("the model {} ('{}')", entry.id, entry.path));
    if (!json)
        return std::unexpected{ json.error() };
    return modelEntryImages(*json, std::format("{}:{}", m_path.generic_string(), entry.path));
}

auto PakStore::loadTexture(const AssetEntry& entry, const TextureImport&) const -> std::expected<TextureLoad, Error>
{
    const auto found = record(entry, 1);
    if (!found)
        return std::unexpected{ found.error() };
    const auto blob = readBlob((*found)->firstBlob, std::format("the texture {} ('{}')", entry.id, entry.path));
    if (!blob)
        return std::unexpected{ blob.error() };
    auto texture = readTextureBlob(*blob);
    if (!texture)
        return makeError(texture.error().code, std::format("Pak '{}': the texture {} ('{}'): {}", m_path.generic_string(), entry.id, entry.path, texture.error().message));
    return TextureLoad{ .texture = std::move(*texture), .cached = true };
}

auto PakStore::loadEmbeddedTexture(std::span<const std::byte> encoded, const TextureImport& import, const ImageData*) const -> std::expected<TextureLoad, Error>
{
    auto texture = readTextureBlob(encoded);
    if (!texture)
        return makeError(texture.error().code, std::format("Pak '{}': the embedded texture '{}': {}", m_path.generic_string(), import.name, texture.error().message));
    return TextureLoad{ .texture = std::move(*texture), .cached = true };
}

auto PakStore::loadAudio(const AssetEntry& entry) const -> std::expected<AudioLoad, Error>
{
    const auto found = record(entry, 1);
    if (!found)
        return std::unexpected{ found.error() };
    auto blob = readBlob((*found)->firstBlob, std::format("the audio clip {} ('{}')", entry.id, entry.path));
    if (!blob)
        return std::unexpected{ blob.error() };
    return AudioLoad{ .bytes = std::move(*blob), .cached = true };
}

auto PakStore::read(const AssetEntry& entry) const -> std::expected<std::string, Error>
{
    const auto found = record(entry, 1);
    if (!found)
        return std::unexpected{ found.error() };
    const auto blob = readBlob((*found)->firstBlob, std::format("the asset {} ('{}')", entry.id, entry.path));
    if (!blob)
        return std::unexpected{ blob.error() };
    return std::string{ reinterpret_cast<const char*>(blob->data()), blob->size() };
}

auto PakStore::sidecar(const AssetEntry& entry) const -> std::optional<std::string>
{
    // A part's sidecar is its file's
    const auto main = find(entry.root, entry.path);
    if (!main)
        return std::nullopt;
    const auto* found = find(*main);
    if (!found)
        return std::nullopt;
    return m_records[static_cast<std::size_t>(found - m_entries.data())].sidecar;
}

auto PakStore::readNamed(std::string_view name) const -> std::expected<std::vector<std::byte>, Error>
{
    const auto* row = findPath(metaRoot, name, {});
    if (!row)
        return makeError(ErrorCode::FileNotFound, std::format("Pak '{}' has no blob named '{}'", m_path.generic_string(), name));
    return readBlob(row->blob, std::format("the blob named '{}'", name));
}
}
