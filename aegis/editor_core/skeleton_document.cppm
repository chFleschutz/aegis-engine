export module aegis.editor.core:skeleton_document;
import std;
import aegis.assets.data;
import aegis.reflect;
import :error;

export namespace aegis::editor
{
/// @brief The sockets of a skeleton the editor edits (the skeleton editor): a Skeleton part of a model file, whose sockets
///        its model's sidecar keeps (assets::Sidecar::partSockets), as they are now and as they were last read or saved.
class SkeletonDocument
{
public:
    /// @param model The model file's asset ID.
    /// @param path The model file's path in its asset root, with '/' (for titles).
    /// @param key The part's sub-asset key ("Skeleton/#0"), its entry in the sidecar.
    SkeletonDocument(std::uint64_t skeleton, std::uint64_t model, std::string path, std::string key, std::vector<assets::Socket> sockets);

    /// @brief The skeleton's asset ID (the part's).
    [[nodiscard]] auto asset() const -> std::uint64_t { return m_asset; }
    /// @brief The model file's asset ID.
    [[nodiscard]] auto model() const -> std::uint64_t { return m_model; }
    [[nodiscard]] auto path() const -> const std::string& { return m_path; }
    /// @brief The model file moved with its sidecar.
    void setPath(std::string path) { m_path = std::move(path); }
    [[nodiscard]] auto key() const -> const std::string& { return m_key; }
    /// @brief The model file's name without its folder ("Fox.gltf").
    [[nodiscard]] auto fileName() const -> std::string_view;
    /// @brief The sidecar Save writes, without its folder ("Fox.gltf.meta").
    [[nodiscard]] auto sidecarName() const -> std::string;

    [[nodiscard]] auto sockets() const -> const std::vector<assets::Socket>& { return m_sockets; }
    /// @return Null if the skeleton has no socket of that name.
    [[nodiscard]] auto socket(std::string_view name) const -> const assets::Socket*;
    /// @brief Gives the skeleton the sockets 'sockets', in their order.
    /// @return Whether they changed.
    auto setSockets(std::vector<assets::Socket> sockets) -> bool;

    /// @brief Whether the sockets differ from the ones last read or saved. Never for a removed skeleton.
    [[nodiscard]] auto dirty() const -> bool;
    /// @brief The sockets were written: they are the saved ones from now on.
    void markSaved();
    /// @brief The sidecar changed on disk (or the model was reimported), which gave the skeleton 'sockets': the saved ones
    ///        from now on. Without unsaved edits they are the sockets too; with them, the edits stay (and Save writes
    ///        them over the change). A removed skeleton that came back is the file's again, as it was read.
    /// @return Whether unsaved edits were kept.
    auto reload(std::vector<assets::Socket> sockets) -> bool;
    /// @brief Back to the sockets last read or saved (the unsaved-changes prompt's Don't Save).
    /// @return Whether the sockets changed.
    auto revert() -> bool;

    /// @brief A reimport removed the skeleton (its skin is gone from the file): the document is read-only from now on and
    ///        its unsaved edits are dropped, until a reload brings the skeleton back.
    /// @return Whether unsaved edits were dropped.
    auto markRemoved() -> bool;
    [[nodiscard]] auto removed() const -> bool { return m_removed; }

    /// @brief Why the sockets can't be edited here, for the editor's note: the engine content's, or a sidecar on disk
    ///        that is not in the written form (a write would drop what assets::writeSidecar leaves out). Empty if
    ///        they can.
    [[nodiscard]] auto readOnlyReason() const -> const std::string& { return m_readOnlyReason; }
    void setReadOnlyReason(std::string reason) { m_readOnlyReason = std::move(reason); }
    /// @brief Whether the sockets may be edited: not removed, with no read-only reason.
    [[nodiscard]] auto editable() const -> bool { return !m_removed && m_readOnlyReason.empty(); }

    /// @brief Holds the loaded skeleton for as long as the document lives, also while no window or scene uses it: the
    ///        asset library reloads only assets in use, so a sidecar changed on disk reaches the document (reload), and
    ///        unsaved edits stay on the skeleton.
    void keepLoaded(assets::AssetRef<assets::Skeleton> skeleton) { m_loaded = std::move(skeleton); }

    /// @brief Gives 'sidecar' (its model's, as read before a save) these sockets as its part's: a skeleton without any
    ///        has no entry in Sidecar::partSockets, so the written sidecar leaves it out.
    void writeTo(assets::Sidecar& sidecar) const;

private:
    std::uint64_t m_asset;
    std::uint64_t m_model;
    std::string m_path;
    std::string m_key;
    std::vector<assets::Socket> m_sockets;
    std::vector<assets::Socket> m_saved;
    std::string m_readOnlyReason;
    assets::AssetRef<assets::Skeleton> m_loaded;
    bool m_removed{ false };
};

/// @brief The skeletons whose sockets the editor has opened in this session, each with its edits, by asset ID. They outlive
///        the scenes: a skeleton belongs to the project, and its edits stay until they are saved or discarded.
class SkeletonDocuments
{
public:
    /// @brief Adds the skeleton 'skeleton' with the sockets it has now, or returns the one opened before, which keeps its
    ///        edits.
    auto open(std::uint64_t skeleton, std::uint64_t model, std::string path, std::string key, std::vector<assets::Socket> sockets)
        -> SkeletonDocument&;
    /// @return Null if 'skeleton' was not opened.
    [[nodiscard]] auto find(std::uint64_t skeleton) -> SkeletonDocument*;
    [[nodiscard]] auto find(std::uint64_t skeleton) const -> const SkeletonDocument*;
    /// @brief Every opened skeleton, by asset ID.
    [[nodiscard]] auto all() -> std::vector<SkeletonDocument*>;

    /// @brief Whether any skeleton has unsaved changes (SkeletonDocument::dirty).
    [[nodiscard]] auto dirty() const -> bool;
    /// @brief The skeletons with unsaved changes, by asset ID.
    [[nodiscard]] auto unsaved() -> std::vector<SkeletonDocument*>;
    [[nodiscard]] auto unsaved() const -> std::vector<const SkeletonDocument*>;
    /// @brief Reverts every skeleton with unsaved changes (SkeletonDocument::revert).
    /// @return The asset IDs of the skeletons that changed.
    auto revert() -> std::vector<std::uint64_t>;

private:
    std::map<std::uint64_t, SkeletonDocument> m_documents;
};

/// @brief Whether 'name' may name the socket at 'index' of 'sockets' (a new one for none): it is not empty and no other
///        socket of the skeleton has it.
/// @return InvalidName naming why not.
[[nodiscard]] auto checkSocketName(std::span<const assets::Socket> sockets, std::string_view name, std::optional<std::size_t> index = std::nullopt)
    -> std::expected<void, Error>;

/// @brief The name Add gives a new socket: "Socket", or "Socket 1" and up while 'sockets' has it.
[[nodiscard]] auto newSocketName(std::span<const assets::Socket> sockets) -> std::string;

/// @brief The registered type the skeleton editor draws a socket's offset with (the inspector's property widgets): its
///        translation, rotation (as Euler angles in degrees) and scale, read from an assets::Socket. It has no setter:
///        edits go through setSocketOffset.
[[nodiscard]] auto socketOffsetType() -> reflect::TypeInfo;
}
