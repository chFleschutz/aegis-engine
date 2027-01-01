# The examples as one game (docs/adr/0007-engine-hosts-the-game.md). Its project is the samples, and the examples are
# their scene files: run one with --scene <path>, or without it the simple scene. Only the smoke scene is a
# `device` test: one scene with a large model, scene instances, the sky, scripts, static and dynamic entities,
# a changing light, rigid bodies falling onto a static collider and a looping sound, so the startup and asset load are
# paid once. The other scenes stay demos (built, not run).
aegis_add_game(
    Examples
    SOURCES
        game.cpp
        spawner.cpp
        character_input.cpp
        action_spawner.cpp
        oscillator.cpp
        contact_sound.cpp
        contact_mover.cpp
        launcher.cpp
        press_counter.cpp
        hud.cpp
        pause_menu.cpp
        quick_save.cpp
        clip_toggle.cpp
        controls_gallery.cpp
        first_person.cpp
        checkpoint.cpp
        jump_pad.cpp
        music_switch.cpp
        sound_pad.cpp
        game_flow.cpp
        weapon.cpp
        expire.cpp
        runner.cpp
    PROJECT project
    SCENES scenes/smoke.scene
    EDITOR_SELECT "Pulsing Light" # A point light with a script: its Inspector shows both
    EDITOR_UI
        scenes/gameplay.scene
        ui/hud.ui
        ui/pause.ui # The HUD's and the pause menu's controls in UI mode
    EDITOR_SKELETON
        scenes/animation.scene
        35e129819b99264f # The Fox's skeleton (models/fox/Fox.gltf, Skeleton/Fox) and its Hat socket
    EDITOR_ASSETS
        scenes/smoke.scene
        materials/brushed_metal.material
        materials/red_metal.material
        models/damaged_helmet/DamagedHelmet.gltf
        fox_mesh=1d1f535706f76af1 # models/fox/Fox.gltf, StaticMesh/fox1/0
        ui/hud.ui
        materials/textures/painting.png
        embedded_texture=a3b82adc02f1f5ec # models/embedded_texture/EmbeddedTexture.glb, Texture/Corners
)
