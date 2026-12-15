// The CPU side of aegis.assets: asset identity, the asset database, sidecars, the import cache, the pak and the data
// they hold. The importer that decodes source files is only an interface here (:importer); its implementation, with
// the decoding libraries, is aegis.assets.importers, which a shipped game doesn't link. It imports aegis.rhi.types but not
// aegis.rhi, so none of it is rebuilt when an rhi interface changes, and nothing here may import aegis.rhi.
// aegis.assets re-exports it and adds what needs a device.
export module aegis.assets.data;
export import :animation_clip;
export import :asset_database;
export import :audio_clip;
export import :collision_mesh;
export import :asset_id;
export import :asset_key;
export import :asset_ref;
export import :asset_store;
export import :asset_types;
export import :embedded_images;
export import :engine_content;
export import :error;
export import :external_images;
export import :gpu_types;
export import :image_data;
export import :import_cache;
export import :importer;
export import :material;
export import :material_desc;
export import :mesh_blob;
export import :mesh_data;
export import :model;
export import :model_data;
export import :pak;
export import :project_store;
export import :sidecar;
export import :skeleton;
export import :sub_asset_key;
export import :texture_blob;
export import :texture_data;
