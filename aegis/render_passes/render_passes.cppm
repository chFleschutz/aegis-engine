module;
// MSVC needs <compare> wherever a defaulted operator<=> is instantiated, including Vulkan-Hpp's
// vk::Flags reached through aegis.rhi.

// The engine's render passes, IBL and the shader loader, in namespace aegis::render_passes. Re-exports the
// aegis.render_graph framework they are built on and the frame scene they draw (aegis.render_passes.scene:
// FrameScene, InstanceStore, ViewPlan).
export module aegis.render_passes;
import std;
export import aegis.render_graph;
export import aegis.render_passes.scene;
export import :ambient_occlusion;
export import :debug_lines;
export import :default_graph;
export import :depth;
export import :draw_order;
export import :forward_pass;
export import :geometry_pass;
export import :gpu_driven;
export import :gpu_types;
export import :ibl;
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
export import :skinning_pass;
export import :sprite_render_system;
export import :static_mesh_render_system;
export import :texture_inspect;
export import :ui_pass;
export import :view_draw_counts;
