export module aegis.assets.importers:importer;
import aegis.assets.data;
import aegis.assets.store;

export namespace aegis::assets
{
/// @brief The importer: models by importModel, textures by decodeImage and textureFromImage. A launcher passes it to
///        the development store (openProjectStore); it lives as long as the process.
[[nodiscard]] auto importer() -> const Importer&;
}
