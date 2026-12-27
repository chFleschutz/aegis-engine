// aegis.scripting: behaviour attached to entities, and the system that runs it.
//
// Partitions:
//   :script                        Script, its ScriptContext, the Scripts component, registerScript and attachScript.
//   :script_system                 ScriptSystem: runs the scripts' hooks.
//   :game_state                    GameState: a game's data that outlives its scenes, registerGameState, and
//                                  registerPlayerData for the game state a file keeps between runs.
//   :player_data                   PlayerDataSaves and PlayerDataSaved: the player data scripts ask to save.
//   :player_settings               PlayerSettingsRequests: that scripts ask to apply the player's settings.
//   :input_bindings                InputBindingRequests: the inputs scripts ask to bind to actions and axes.
//   :save_games                    SaveGames and SaveGameFinished: the save games scripts ask for.
//   :scene_changes                 SceneChanges and SceneChangeFinished: the scene changes and quits scripts ask for.
//   :kinematic_movement_controller KinematicMovementController: the fly-camera script.
export module aegis.scripting;

export import :kinematic_movement_controller;
export import :game_state;
export import :input_bindings;
export import :player_data;
export import :player_settings;
export import :save_games;
export import :scene_changes;
export import :script;
export import :script_system;
