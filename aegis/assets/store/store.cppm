// The asset stores: where the asset library reads an asset's data from. The asset database (which file has which
// ID), the store interface, the development store with its import cache and importer interface, and the pak a
// shipped game reads, with the cooked forms the cache and the pak hold a mesh and a texture in (:mesh_blob,
// :texture_blob). The importer that decodes source files is only an interface here (:importer); its
// implementation, with the decoding libraries, is aegis.assets.importers, which a shipped game doesn't link.
//
// A module of its own, beside aegis.assets.data: components, scene files and UI documents name an asset by its ID and
// hold its data (aegis.assets.data), but only the asset library, the importers, the engine and the editor read a
// store. So an edit to an interface here rebuilds those and what imports aegis.game, which re-exports this module (the
// games and the launcher), and not the world, the UI, the physics or the scripts.
// It re-exports aegis.assets.data, whose types its interfaces name, and like it must not import aegis.rhi.
export module aegis.assets.store;
export import :asset_database;
export import :asset_store;
export import :external_images;
export import :import_cache;
export import :importer;
export import :mesh_blob;
export import :model_prepare;
export import :pak;
export import :project_store;
export import :texture_blob;
export import aegis.assets.data;
