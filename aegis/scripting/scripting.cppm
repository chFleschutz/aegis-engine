// aegis.scripting: behaviour attached to entities, and the system that runs it.
//
// Partitions:
//   :script                        Script, its ScriptContext, the Scripts component, registerScript and attachScript.
//   :script_system                 ScriptSystem: runs the scripts' hooks.
//   :save_games                    SaveGames and SaveGameFinished: the save games scripts ask for.
//   :scene_changes                 SceneChanges and SceneChangeFinished: the scene changes and quits scripts ask for.
//   :kinematic_movement_controller KinematicMovementController: the fly-camera script.
export module aegis.scripting;

export import :kinematic_movement_controller;
export import :save_games;
export import :scene_changes;
export import :script;
export import :script_system;
