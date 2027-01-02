// The frame scene the passes draw: its instances (InstanceStore), its views (ViewPlan), the shadow views and the
// post-processing settings (FrameScene). Code that needs only the frame scene, like aegis.render_bridge, imports this
// instead of aegis.render_passes, which re-exports it. The namespace stays aegis::render_passes.
export module aegis.render_passes.scene;
export import :frame_scene;
export import :instance_store;
export import :instance_tint;
export import :instance_transform;
export import :shadows;
export import :view_plan;
