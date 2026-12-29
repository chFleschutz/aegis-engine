// The CPU side of aegis.assets: asset identity (IDs, references, keys), sidecars and the data an asset holds (models,
// meshes, textures, materials, skeletons, clips). What reads that data from a project or a pak, the asset stores, is
// aegis.assets.store, a module of its own so that its edits don't rebuild the code that only names assets. It imports
// aegis.rhi.types but not aegis.rhi, so none of it is rebuilt when an rhi interface changes, and nothing here may
// import aegis.rhi. aegis.assets re-exports it and adds what needs a device.
export module aegis.assets.data;
export import :animation_clip;
export import :audio_clip;
export import :collision_mesh;
export import :asset_id;
export import :asset_key;
export import :asset_ref;
export import :asset_types;
export import :embedded_images;
export import :engine_content;
export import :error;
export import :gpu_types;
export import :image_data;
export import :material;
export import :material_desc;
export import :mesh_blob;
export import :mesh_data;
export import :model;
export import :model_data;
export import :sidecar;
export import :skeleton;
export import :sub_asset_key;
export import :texture_blob;
export import :texture_data;
