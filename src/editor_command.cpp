#include "editor_command.h"

#include <cctype>
#include <cstdio>
#include <set>

namespace {

constexpr InputContext G = InputContext::Global;
constexpr InputContext B = InputContext::Build;
constexpr InputContext T = InputContext::Terrain;
constexpr InputContext W = InputContext::Walk;

const EditorCommandDef kCommands[] = {
    {EditorCommandId::CommandPalette, "command_palette", "Command search", "/", "Ctrl+K", "", "Search and run any editor command", G},
    {EditorCommandId::Undo, "undo", "Undo", "U", "Ctrl+Z", "", "Undo the last edit", G},
    {EditorCommandId::Redo, "redo", "Redo", "R", "Ctrl+Y", "", "Redo the last undone edit", G},
    {EditorCommandId::UndoDelete, "undo_delete", "Undo last delete", "D", "Ctrl+Shift+Z", "", "Restore the most recently deleted object", G},
    {EditorCommandId::TogglePanel, "toggle_panel", "Toggle editor panel", "P", "F1", "`", "Show or hide the editor panel", G},
    {EditorCommandId::ToggleInventory, "toggle_inventory", "Toggle asset drawer", "I", "Tab", "", "Open or close the assets, terrain and break drawer", G},
    {EditorCommandId::InventoryAssets, "inventory_assets", "Open Assets tab", "A", "F2", "", "Open the asset browser drawer", G},
    {EditorCommandId::InventoryTerrain, "inventory_terrain", "Open Terrain tab", "T", "F3", "", "Open the terrain tools drawer", G},
    {EditorCommandId::InventoryBreak, "inventory_break", "Open Break tab", "B", "F4", "", "Open the destruction tools drawer", G},
    {EditorCommandId::ToggleMenu, "toggle_menu", "Pause and settings menu", "M", "Escape", "", "Open or close the settings menu", G},
    {EditorCommandId::ToggleFullscreen, "toggle_fullscreen", "Toggle fullscreen", "F", "F11", "", "Switch between windowed and fullscreen", G},
    {EditorCommandId::ReloadConfig, "reload_config", "Reload config", "L", "F5", "", "Reload optics and lighting configuration", G},
    {EditorCommandId::Save, "save", "Save scene", "S", "F6", "", "Save the current scene manifest", G},
    {EditorCommandId::Load, "load", "Load scene", "O", "F7", "", "Load the quick save scene manifest", G},
    {EditorCommandId::ResetSite, "reset_site", "Reset starter site", "X", "F8", "", "Clear the manifest and rebuild the starter site", G},
    {EditorCommandId::Duplicate, "duplicate", "Duplicate selection", "D", "Ctrl+D", "F9", "Duplicate the selected object or group", G},
    {EditorCommandId::Repair, "repair", "Repair selected object", "R", "F10", "", "Restore the selected object to its intact state", G},
    {EditorCommandId::StructureCheck, "structure_check", "Check structure", "C", "F12", "", "Check that every anchored piece is supported", G},
    {EditorCommandId::Copy, "copy", "Copy selection", "C", "Ctrl+C", "", "Copy the selected object to the clipboard", G},
    {EditorCommandId::Paste, "paste", "Paste at crosshair", "V", "Ctrl+V", "", "Paste the clipboard object at the crosshair", G},
    {EditorCommandId::Delete, "delete", "Delete selection", "D", "Delete", "Backspace", "Delete the selected object or group", G},
    {EditorCommandId::TogglePlayerMode, "toggle_player_mode", "Toggle walk / fly", "T", "T", "", "Switch between walking and flying", G},
    {EditorCommandId::ToggleCamera, "toggle_camera", "Toggle first / third camera", "V", "V", "", "Switch the player camera view (V or scroll wheel)", G},
    {EditorCommandId::ToggleChat, "toggle_chat", "Toggle steward chat", "Y", "Y", "", "Open or close the local steward chat", G},
    {EditorCommandId::ToggleSnap, "toggle_snap", "Toggle snapping", "G", "", "", "Enable or disable build snapping", G},
    {EditorCommandId::CycleGrid, "cycle_grid", "Cycle build grid", "G", "", "", "Step the build grid between 0.5, 1.0 and 2.0 m", G},
    {EditorCommandId::Grid05, "grid_0_5", "Grid 0.5 m", "0", "", "", "Set the build grid step to 0.5 m", G},
    {EditorCommandId::Grid10, "grid_1_0", "Grid 1.0 m", "1", "", "", "Set the build grid step to 1.0 m", G},
    {EditorCommandId::Grid20, "grid_2_0", "Grid 2.0 m", "2", "", "", "Set the build grid step to 2.0 m", G},
    {EditorCommandId::RotateYawPos, "rotate_yaw_pos", "Rotate yaw +90", "R", "R", "", "Rotate the build piece 90 degrees clockwise", G},
    {EditorCommandId::RotateYawNeg, "rotate_yaw_neg", "Rotate yaw -90", "R", "Shift+R", "", "Rotate the build piece 90 degrees anticlockwise", G},
    {EditorCommandId::RotatePitchPos, "rotate_pitch_pos", "Pitch +90", "X", "X", "", "Pitch the build piece 90 degrees forward", G},
    {EditorCommandId::RotatePitchNeg, "rotate_pitch_neg", "Pitch -90", "X", "Shift+X", "", "Pitch the build piece 90 degrees back", G},
    {EditorCommandId::RotateRollPos, "rotate_roll_pos", "Roll +90", "Z", "Z", "", "Roll the build piece 90 degrees clockwise", G},
    {EditorCommandId::RotateRollNeg, "rotate_roll_neg", "Roll -90", "Z", "Shift+Z", "", "Roll the build piece 90 degrees anticlockwise", G},
    {EditorCommandId::FlipBuild, "flip_build", "Flip 180", "F", "F", "", "Flip the build piece 180 degrees", B},
    {EditorCommandId::ResetOrientation, "reset_orientation", "Reset orientation", "0", "", "", "Reset the build piece rotation and scale", B},
    {EditorCommandId::SelectAtCrosshair, "select_at_crosshair", "Select at crosshair", "S", "", "", "Pick the object under the crosshair", G},
    {EditorCommandId::SelectAdd, "select_add", "Add to selection", "S", "", "", "Toggle the object under the crosshair in the multi-selection", G},
    {EditorCommandId::ClearSelection, "clear_selection", "Clear selection", "X", "", "", "Clear the current object selection", G},
    {EditorCommandId::ApplyName, "apply_name", "Apply name", "N", "", "", "Apply the typed name to the selected object", G},
    {EditorCommandId::ApplyTransform, "apply_transform", "Apply transform", "T", "", "", "Apply typed position, yaw and scale to the selection", G},
    {EditorCommandId::DropToSurface, "drop_to_surface", "Drop to surface", "D", "Ctrl+Shift+D", "", "Drop the selected object onto the terrain", G},
    {EditorCommandId::HitSelected, "hit_selected", "Hit selected", "H", "", "", "Apply one pickaxe strike to the selected object", G},
    {EditorCommandId::BreakSelected, "break_selected", "Break selected", "B", "", "", "Break the selected object with the current tool", G},
    {EditorCommandId::AlignX, "align_x", "Align X", "X", "", "", "Align selected objects on the X axis", G},
    {EditorCommandId::AlignY, "align_y", "Align Y", "Y", "", "", "Align selected objects on the Y axis", G},
    {EditorCommandId::AlignZ, "align_z", "Align Z", "Z", "", "", "Align selected objects on the Z axis", G},
    {EditorCommandId::DistributeX, "distribute_x", "Distribute X", "X", "", "", "Distribute selected objects evenly along X", G},
    {EditorCommandId::DistributeY, "distribute_y", "Distribute Y", "Y", "", "", "Distribute selected objects evenly along Y", G},
    {EditorCommandId::DistributeZ, "distribute_z", "Distribute Z", "Z", "", "", "Distribute selected objects evenly along Z", G},
    {EditorCommandId::HistoryStart, "history_start", "Undo to start", "H", "", "", "Undo every step back to the empty scene", G},
    {EditorCommandId::CreateArray, "create_array", "Create array", "A", "", "", "Create a linear array with one undo step", G},
    {EditorCommandId::ToggleFavourite, "toggle_favourite", "Toggle favourite asset", "F", "", "", "Favourite or unfavourite the selected asset", G},
    {EditorCommandId::RenameLock, "rename_lock", "Rename and lock", "R", "", "", "Rename the selected object and lock it", G},
    {EditorCommandId::CarveCellar, "carve_cellar", "Carve cellar at crosshair", "C", "Ctrl+E", "", "Carve a 5 x 2.8 x 5 m cellar at the crosshair", T},
    {EditorCommandId::ExportHeightmap, "export_heightmap", "Export heightmap", "E", "Ctrl+G", "", "Export the terrain heightmap to PNG", T},
    {EditorCommandId::ImportHeightmap, "import_heightmap", "Import heightmap", "I", "Ctrl+H", "", "Import a grayscale PNG heightmap", T},
    {EditorCommandId::ClearHeightmap, "clear_heightmap", "Clear heightmap", "X", "", "", "Remove the active heightmap and rebuild base terrain", T},
    {EditorCommandId::TerrainToolCarve, "terrain_tool_carve", "Dig / Carve", "C", "", "", "Select the terrain carve brush", T},
    {EditorCommandId::TerrainToolRaise, "terrain_tool_raise", "Raise", "R", "", "", "Select the terrain raise brush", T},
    {EditorCommandId::TerrainToolFlatten, "terrain_tool_flatten", "Flatten", "F", "", "", "Select the terrain flatten brush", T},
    {EditorCommandId::TerrainToolSmooth, "terrain_tool_smooth", "Smooth", "S", "", "", "Select the terrain smooth brush", T},
    {EditorCommandId::TerrainToolPaint, "terrain_tool_paint", "Material Paint", "P", "", "", "Select the terrain material paint brush", T},
    {EditorCommandId::ActivateTerrainTool, "activate_terrain_tool", "Activate terrain tool", "T", "", "", "Activate the terrain tool and close the drawer", T},
    {EditorCommandId::BreakToolPickaxe, "break_tool_pickaxe", "Pickaxe", "P", "", "", "Select the pickaxe break tool", G},
    {EditorCommandId::BreakToolSledgehammer, "break_tool_sledgehammer", "Sledgehammer", "S", "", "", "Select the sledgehammer break tool", G},
    {EditorCommandId::BreakToolDemolish, "break_tool_demolish", "Demolish", "D", "", "", "Select the demolish break tool", G},
    {EditorCommandId::BreakToolSpade, "break_tool_spade", "Spade", "S", "", "", "Select the spade break tool", G},
    {EditorCommandId::BreakToolAxe, "break_tool_axe", "Axe", "A", "", "", "Select the axe break tool", G},
    {EditorCommandId::ActivateBreakTool, "activate_break_tool", "Activate break tool", "B", "", "", "Activate the break tool and close the drawer", G},
    {EditorCommandId::SelectWarmLight, "select_warm_light", "Select warm light", "W", "", "", "Select the warm editor light for placement", G},
    {EditorCommandId::SelectCoolLight, "select_cool_light", "Select cool light", "C", "", "", "Select the cool editor light for placement", G},
    {EditorCommandId::SelectSpotLight, "select_spot_light", "Select spot light", "S", "", "", "Select the spot editor light for placement", G},
    {EditorCommandId::SelectFireLight, "select_fire_light", "Select fire light", "F", "", "", "Select the fire editor light for placement", G},
    {EditorCommandId::LightPresetNoon, "light_preset_noon", "Noon", "N", "", "", "Apply the noon sun and local light preset", G},
    {EditorCommandId::LightPresetSunset, "light_preset_sunset", "Sunset", "S", "", "", "Apply the sunset sun and local light preset", G},
    {EditorCommandId::LightPresetMoonlight, "light_preset_moonlight", "Moonlight", "M", "", "", "Apply the moonlight and local light preset", G},
    {EditorCommandId::LightPresetCandlelit, "light_preset_candlelit", "Candlelit", "C", "", "", "Apply the candlelit local light preset", G},
    {EditorCommandId::WeatherClear, "weather_clear", "Clear", "C", "", "", "Apply the clear weather and sky preset", G},
    {EditorCommandId::WeatherOvercast, "weather_overcast", "Overcast", "O", "", "", "Apply the overcast weather and sky preset", G},
    {EditorCommandId::WeatherRain, "weather_rain", "Rain", "R", "", "", "Apply the rain weather and sky preset", G},
    {EditorCommandId::WeatherStorm, "weather_storm", "Storm", "S", "", "", "Apply the storm weather and sky preset", G},
    {EditorCommandId::WeatherMisty, "weather_misty", "Misty", "M", "", "", "Apply the misty weather and sky preset", G},
    {EditorCommandId::WeatherDusk, "weather_dusk", "Dusk", "D", "", "", "Apply the dusk weather and sky preset", G},
    {EditorCommandId::SaveAs, "save_as", "Save As", "S", "", "", "Save the scene to the typed project path", G},
    {EditorCommandId::LoadPath, "load_path", "Load path", "L", "", "", "Load the scene from the typed project path", G},
    {EditorCommandId::SaveTemplate, "save_template", "Save current as template", "T", "", "", "Save the scene as a reusable launcher template", G},
    {EditorCommandId::ReturnToLauncher, "return_to_launcher", "Return to Launcher", "L", "", "", "Leave the editor and reopen the launcher", G},
    {EditorCommandId::OpenSettings, "open_settings", "Settings", "S", "", "", "Open the settings menu", G},
    {EditorCommandId::Quit, "quit", "Quit", "Q", "", "", "Close the application", G},
    {EditorCommandId::Resume, "resume", "Resume", "R", "", "", "Close the settings menu", G},
    {EditorCommandId::RefreshTemplates, "refresh_templates", "Refresh Templates", "R", "", "", "Rescan the template and scene folders", G},
    {EditorCommandId::OpenAssetFile, "open_asset_file", "Open Asset File", "O", "", "", "Import a glb, gltf, zip or fbx asset file", G},
    {EditorCommandId::LaunchEditor, "launch_editor", "Launch Editor", "E", "", "", "Enter the editor with the chosen world", G},
    {EditorCommandId::LaunchSim, "launch_sim", "Launch Sim", "P", "", "", "Enter walk mode with the chosen world", G},
    {EditorCommandId::PrimaryToolAction, "primary_tool_action", "Use primary tool", "P", "", "", "Run the primary tool action at the crosshair", G},
    {EditorCommandId::PickaxeStrike, "pickaxe_strike", "Strike with pickaxe", "K", "", "", "Apply a pickaxe strike at the crosshair", G},
    {EditorCommandId::ToggleAutoWalk, "toggle_auto_walk", "Toggle auto-walk", "W", "", "", "Toggle scripted forward walking", G},
    {EditorCommandId::ToggleSword, "toggle_sword", "Toggle sword", "H", "H", "", "Equip or unequip the sword", G},
    {EditorCommandId::HorseMount, "horse_mount", "Mount / dismount horse", "M", "E", "", "Mount or dismount the horse when in range", W},
    {EditorCommandId::DodgeRoll, "dodge_roll", "Dodge roll", "D", "Alt", "", "Roll to dodge in walk mode", W},
    {EditorCommandId::SwordKick, "sword_kick", "Sword kick", "K", "F", "", "Kick a guard open with the sword", W},
    {EditorCommandId::NpcDuel, "npc_duel", "NPC duel", "G", "G", "", "Start the NPC duel scenario", G},
    {EditorCommandId::NpcBrawl, "npc_brawl", "NPC brawl", "L", "L", "", "Start the NPC brawl scenario", G},
    {EditorCommandId::NpcSit, "npc_sit", "NPC sit", "I", "I", "", "Start the NPC sit scenario", G},
    {EditorCommandId::NpcEmote, "npc_emote", "NPC emote", "O", "O", "", "Start the NPC emote scenario", G},
    {EditorCommandId::NpcJump, "npc_jump", "NPC jump", "P", "P", "", "Start the NPC jump scenario", G},
    {EditorCommandId::NpcArcher, "npc_archer", "NPC archer", "J", "J", "", "Start the NPC archer scenario", G},
    {EditorCommandId::NpcMove, "npc_move", "Move NPC", "M", "", "", "Move the NPC near the camera", G},
    {EditorCommandId::NpcBlock, "npc_block", "NPC block", "C", "C", "", "Play the NPC block clip", G},
    {EditorCommandId::NpcAttack, "npc_attack", "NPC attack", "Q", "Q", "", "Play the NPC attack clip", G},
    {EditorCommandId::NpcReact, "npc_react", "NPC react", "J", "", "", "Play the NPC react clip", G},
    {EditorCommandId::ProbeTerrain, "probe_terrain", "Probe terrain height", "V", "", "", "Log the terrain height under the crosshair", G},
    {EditorCommandId::Hotbar1, "hotbar_1", "Hotbar 1 - Place", "1", "1", "", "Activate hotbar slot 1 (Place)", G},
    {EditorCommandId::Hotbar2, "hotbar_2", "Hotbar 2 - Terrain", "2", "2", "", "Activate hotbar slot 2 (Terrain)", G},
    {EditorCommandId::Hotbar3, "hotbar_3", "Hotbar 3 - Pickaxe", "3", "3", "", "Activate hotbar slot 3 (Pickaxe)", G},
    {EditorCommandId::Hotbar4, "hotbar_4", "Hotbar slot 4", "4", "4", "", "Activate hotbar slot 4", G},
    {EditorCommandId::Hotbar5, "hotbar_5", "Hotbar slot 5", "5", "5", "", "Activate hotbar slot 5", G},
    {EditorCommandId::Hotbar6, "hotbar_6", "Hotbar slot 6", "6", "6", "", "Activate hotbar slot 6", G},
    {EditorCommandId::Hotbar7, "hotbar_7", "Hotbar slot 7", "7", "7", "", "Activate hotbar slot 7", G},
    {EditorCommandId::Hotbar8, "hotbar_8", "Hotbar slot 8", "8", "8", "", "Activate hotbar slot 8", G},
    {EditorCommandId::Hotbar9, "hotbar_9", "Hotbar slot 9", "9", "9", "", "Activate hotbar slot 9", G},
    {EditorCommandId::Hotbar0, "hotbar_0", "Hotbar slot 10", "0", "0", "", "Activate hotbar slot 10", G},
    {EditorCommandId::LlmClearMemory, "llm_clear_memory", "Clear Memory", "C", "", "", "Clear the steward conversation memory", G},
    {EditorCommandId::NpcComeHere, "npc_come_here", "Come Here", "C", "", "", "Send the NPC to a spot in front of the camera", G},
    {EditorCommandId::NpcStop, "npc_stop", "Stop", "S", "", "", "Stop the NPC path following", G},
    {EditorCommandId::NpcGreet, "npc_greet", "Greet", "G", "", "", "Make the NPC greet and speak", G},
    {EditorCommandId::LlmSend, "llm_send", "Send", "S", "", "", "Send the typed message to the steward", G},
    {EditorCommandId::AutosaveRecover, "autosave_recover", "Recover", "R", "", "", "Load the last autosave", G},
    {EditorCommandId::AutosaveDiscard, "autosave_discard", "Discard", "D", "", "", "Discard the autosave recovery candidate", G},
    {EditorCommandId::LauncherRegenerate, "launcher_regenerate", "Regenerate with seed / voxel", "R", "", "", "Regenerate the launcher world preview", InputContext::Launcher},
    {EditorCommandId::LauncherTogglePainter, "launcher_toggle_painter", "Toggle Painter", "P", "", "", "Toggle the launcher preview painter brush", InputContext::Launcher},
    {EditorCommandId::LauncherPlaceFocus, "launcher_place_focus", "Place at focus", "P", "", "", "Place the selected asset near the launcher focus", InputContext::Launcher},
    {EditorCommandId::LauncherScatter8, "launcher_scatter_8", "Scatter 8", "S", "", "", "Scatter eight copies of the selected asset around focus", InputContext::Launcher},
    {EditorCommandId::LauncherPlaceTree, "launcher_place_tree", "Place selected tree", "T", "", "", "Place the selected tree near focus", InputContext::Launcher},
    {EditorCommandId::LauncherScatterTrees, "launcher_scatter_trees", "Scatter 5 trees", "T", "", "", "Scatter five trees around focus", InputContext::Launcher},
    {EditorCommandId::LauncherScatterGrass, "launcher_scatter_grass", "Scatter 24 grass tufts", "G", "", "", "Scatter 24 grass tufts around focus", InputContext::Launcher},
    {EditorCommandId::LauncherPlaceGrass, "launcher_place_grass", "Place selected grass", "G", "", "", "Place the selected grass near focus", InputContext::Launcher},
    {EditorCommandId::LauncherScatterRocks, "launcher_scatter_rocks", "Scatter 8 rocks", "R", "", "", "Scatter eight rocks around focus", InputContext::Launcher},
    {EditorCommandId::LauncherPlaceStone, "launcher_place_stone", "Place selected stone", "S", "", "", "Place the selected stone near focus", InputContext::Launcher},
    {EditorCommandId::LauncherPlaceAnimal, "launcher_place_animal", "Place selected animal", "A", "", "", "Place the selected animal near focus", InputContext::Launcher},
    {EditorCommandId::LauncherScatterAnimals, "launcher_scatter_animals", "Scatter 3 animals", "A", "", "", "Scatter three animals around focus", InputContext::Launcher},
    {EditorCommandId::LauncherPopulatePools, "launcher_populate_pools", "Populate Selected Pools", "P", "", "", "Populate the selected world pools", InputContext::Launcher},
    {EditorCommandId::LauncherImportFauna, "launcher_import_fauna", "Import Fauna", "I", "", "", "Show the fauna import hint", InputContext::Launcher},
    {EditorCommandId::ApplyGroup, "apply_group", "Apply group", "G", "", "", "Assign the selected objects to the typed group name", G},
    {EditorCommandId::MakePrefab, "make_prefab", "Make prefab", "P", "", "", "Make the selected object a prefab root whose copies follow its edits", G},
    {EditorCommandId::PlacePrefabCopy, "place_prefab_copy", "Place prefab copy", "P", "", "", "Place a linked prefab copy of the selected prefab", G},
    {EditorCommandId::FocusSelection, "focus_selection", "Focus", "F", "", "", "Aim the camera at the selected object", G},
    {EditorCommandId::ToggleLock, "toggle_lock", "Lock / unlock", "L", "", "", "Lock or unlock the selected object", G},
    {EditorCommandId::SelectSimilar, "select_similar", "Select similar", "S", "", "", "Select every object that uses the same asset", G},
    {EditorCommandId::ReplaceSelected, "replace_selected", "Replace with selected asset", "R", "", "", "Replace the selected object with the active asset", G},
    {EditorCommandId::PinAsset, "pin_asset", "Pin asset", "P", "", "", "Pin the active asset to the next hotbar slot", G},
    {EditorCommandId::ShowAsset, "show_asset", "Show asset", "S", "", "", "Reveal the active asset in the asset browser", G},
    {EditorCommandId::ApplyRebind, "apply_rebind", "Apply rebind", "R", "", "", "Save a new shortcut for the chosen command", G},
    {EditorCommandId::ResetBindings, "reset_bindings", "Reset bindings", "R", "", "", "Clear all rebound shortcuts", G},
    {EditorCommandId::ApplyMaterialOverride, "apply_material_override", "Apply material override", "M", "", "", "Apply the chosen material override to the selected object", G},
    {EditorCommandId::PlaceWaterPlane, "place_water_plane", "Place water plane", "W", "", "", "Place a 24 m water plane at the crosshair", G},
    {EditorCommandId::ModeBuild, "mode_build", "Build mode", "B", "", "", "Build mode: place, move, align, array, prefabs and wall drawing", G},
    {EditorCommandId::ModeTerrain, "mode_terrain", "Terrain mode", "T", "", "", "Terrain mode: sculpt, paint, cellar, heightmap, water plane", G},
    {EditorCommandId::ModeNature, "mode_nature", "Nature mode", "N", "", "", "Nature mode: foliage and rock brush, rules and regrowth", G},
    {EditorCommandId::ModeStructure, "mode_structure", "Structure mode", "S", "", "", "Structure mode: load view, fracture settings, bonds and structure check", G},
    {EditorCommandId::ModeLight, "mode_light", "Light mode", "L", "", "", "Light mode: lights, sky, weather, exposure and lighting presets", G},
    {EditorCommandId::ModeTest, "mode_test", "Test mode", "P", "", "", "Test mode: play from here, damage sandbox, repair and replay", G},
    {EditorCommandId::TestKeepDamage, "test_keep_damage", "Keep test damage", "K", "", "", "Keep damage done in Test mode instead of restoring the scene copy on leave", G},
    {EditorCommandId::WorldRegenerate, "world_regenerate", "Regenerate world", "R", "", "", "Apply the shared world generation settings and rebuild the sandbox", G},
    {EditorCommandId::ResetLayout, "reset_layout", "Reset panel layout", "L", "", "", "Restore the default docked panel layout for the current mode", G},
    {EditorCommandId::FractureRecook, "fracture_recook", "Recook fracture", "R", "", "", "Recook the selected object's fracture chunks in place with the chosen settings", G},
    {EditorCommandId::FracturePreview, "fracture_preview", "Preview fracture chunks", "V", "", "", "Count the chunks the selected object will break into with the chosen settings", G},
    {EditorCommandId::SplineAddPoint, "spline_add_point", "Add spline point", "+", "", "", "Add the terrain point under the crosshair as the next spline control point", T},
    {EditorCommandId::SplineClear, "spline_clear", "Clear spline", "X", "", "", "Remove every spline control point", T},
    {EditorCommandId::SplineFence, "spline_fence", "Spline fence", "F", "", "", "Build a breakable fence along the spline following the terrain", T},
    {EditorCommandId::SplineRoad, "spline_road", "Spline road", "R", "", "", "Shape and paint a road along the spline following the terrain", T},
    {EditorCommandId::DecalPlace, "decal_place", "Place decal", "D", "", "", "Place the selected decal type on the surface under the crosshair", T},
    {EditorCommandId::DecalClear, "decal_clear", "Clear decals", "C", "", "", "Remove every manually placed decal", T},
};

std::string lowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool shortcutMatches(const char* spec, const std::string& key) {
    return spec != nullptr && spec[0] != '\0' && lowerCopy(spec) == key;
}

} // namespace

const EditorCommandDef* editorCommandList(size_t& count) {
    count = sizeof(kCommands) / sizeof(kCommands[0]);
    return kCommands;
}

const EditorCommandDef* findEditorCommand(EditorCommandId id) {
    size_t count = 0;
    const EditorCommandDef* list = editorCommandList(count);
    for (size_t i = 0; i < count; ++i) {
        if (list[i].id == id) return &list[i];
    }
    return nullptr;
}

const EditorCommandDef* findEditorCommandByToken(const std::string& token) {
    const std::string key = lowerCopy(token);
    size_t count = 0;
    const EditorCommandDef* list = editorCommandList(count);
    for (size_t i = 0; i < count; ++i) {
        if (lowerCopy(list[i].idName) == key) return &list[i];
    }
    for (size_t i = 0; i < count; ++i) {
        if (lowerCopy(list[i].name) == key) return &list[i];
    }
    for (size_t i = 0; i < count; ++i) {
        if (shortcutMatches(list[i].shortcut, key) || shortcutMatches(list[i].altShortcut, key)) {
            return &list[i];
        }
    }
    return nullptr;
}

std::vector<const EditorCommandDef*> searchEditorCommands(const std::string& query) {
    std::vector<const EditorCommandDef*> out;
    size_t count = 0;
    const EditorCommandDef* list = editorCommandList(count);
    const std::string needle = lowerCopy(query);
    for (size_t i = 0; i < count; ++i) {
        if (needle.empty()) {
            out.push_back(&list[i]);
            continue;
        }
        const std::string hay = lowerCopy(std::string(list[i].name) + " " +
            list[i].idName + " " + list[i].shortcut + " " + list[i].altShortcut + " " +
            list[i].tooltip);
        if (hay.find(needle) != std::string::npos) out.push_back(&list[i]);
    }
    return out;
}

std::string editorCommandShortcutLabel(const EditorCommandDef& def) {
    if (def.shortcut != nullptr && def.shortcut[0] != '\0') {
        if (def.altShortcut != nullptr && def.altShortcut[0] != '\0') {
            return std::string(def.shortcut) + " / " + def.altShortcut;
        }
        return def.shortcut;
    }
    return "";
}

bool editorCommandSelfCheck(std::string& report) {
    size_t count = 0;
    const EditorCommandDef* list = editorCommandList(count);
    std::set<int> seenIds;
    std::set<std::string> seenNames;
    std::set<std::string> seenShortcuts;
    int issues = 0;
    for (size_t i = 0; i < count; ++i) {
        const EditorCommandDef& def = list[i];
        if (!seenIds.insert(static_cast<int>(def.id)).second) ++issues;
        if (def.idName == nullptr || def.idName[0] == '\0') ++issues;
        else if (!seenNames.insert(lowerCopy(def.idName)).second) ++issues;
        if (def.name == nullptr || def.name[0] == '\0') ++issues;
        if (def.icon == nullptr || def.icon[0] == '\0') ++issues;
        if (def.tooltip == nullptr || def.tooltip[0] == '\0') ++issues;
        const char* specs[2] = {def.shortcut, def.altShortcut};
        for (const char* spec : specs) {
            if (spec == nullptr || spec[0] == '\0') continue;
            const std::string key = std::string(inputContextName(def.context)) + "|" + lowerCopy(spec);
            if (!seenShortcuts.insert(key).second) ++issues;
        }
    }
    if (count != static_cast<size_t>(EditorCommandId::Count)) ++issues;
    char buf[192];
    std::snprintf(buf, sizeof(buf),
        "%s: %zu commands, each with name, icon, tooltip and a context-aware shortcut slot (%d issues)",
        issues == 0 ? "PASS" : "ISSUE", count, issues);
    report = buf;
    return issues == 0;
}
