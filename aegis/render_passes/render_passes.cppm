module;
// MSVC needs <compare> wherever a defaulted operator<=> is instantiated, including Vulkan-Hpp's
// vk::Flags reached through aegis.rhi.

// The engine's render passes, the frame scene they draw (FrameScene, InstanceStore), IBL and the shader
// loader, built on the aegis.render_graph framework (re-exported). They share its namespace,
// aegis::render_graph.
export module aegis.render_passes;
import std;
export import aegis.render_graph;
export import :ambient_occlusion;
export import :default_graph;
export import :draw_order;
export import :forward_pass;
export import :frame_scene;
export import :geometry_pass;
export import :gpu_driven;
export import :gpu_types;
export import :ibl;
export import :instance_store;
export import :instance_transform;
export import :lighting_pass;
export import :names;
export import :pass_settings;
export import :pipeline_cache;
export import :pipeline_library;
export import :post_effects;
export import :render_system;
export import :scene_update_pass;
export import :screen_passes;
export import :shader;
export import :shadows;
export import :skinning_pass;
export import :static_mesh_render_system;
export import :ui_pass;
export import :view_draw_counts;
export import :view_plan;
