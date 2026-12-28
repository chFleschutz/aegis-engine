aegis_add_test(
    render_bridge
    SOURCES extract.test.cpp instance_bridge.test.cpp post_process.test.cpp worlds.test.cpp
    LIBS
        aegis-render-bridge
        aegis-animation # SkinnedMeshRenderer and Pose
        aegis-asset-library # Reserves a mesh slot and fills it later
        aegis-serialize # worlds.test.cpp copies a scene into two worlds
        aegis-assets
        aegis-assets-data # AssetRef, for a color lookup table
        aegis-core # Captures the bridge's warnings
        aegis-math
        aegis-particles # ParticleEmitter, whose particles extractFrameScene draws
        aegis-reflect
        aegis-render-passes-scene
        aegis-world
)
