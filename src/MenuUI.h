#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include <set>

namespace DynamicBossMusic::UI {
    struct ModSettings {
        bool enabled = true;
        bool enableCombatMusic = true;
        float masterVolume = 0.80f;
        float fadeDuration = 2.0f;
        float combatAmbientFadeDuration = 1.5f;
        bool muteVanillaCombat = true;

        bool enablePhase2 = true;
        float phase2HealthThreshold = 0.50f;
        bool randomizeTracks = true;

        bool enableAmbient = false;
        bool autoPauseOStim = true;
    };

    // Boss/NPC override (zero-copy refs relative to Data/Music/DynamicMusic)
    struct BossMusicOverride {
        std::string formKey;      // "0x00ABCDEF~Plugin.esp" (ActorBase)
        std::string name;
        std::string editorId;
        std::vector<std::string> phase1; // relative track refs
        std::vector<std::string> phase2; // relative track refs
        // Legacy fields (read compat)
        std::string assignedCategory;
        std::string assignedTrack;
    };

    inline ModSettings Settings;
    inline std::vector<BossMusicOverride> Overrides;

    // ArayÃ¼z Ã¶nizleme durumu
    inline std::string CurrentlyPlayingTrack = "None";

    // Soft integrations
    inline bool OStimInstalled = false;
    inline std::string SelectedCategory = "General";
    inline std::vector<std::string> Categories = {
        "General", "Phase2", "Bosses",
        "Dragons", "LegendaryDragons", "Undead", "Vampires", "Daedra", "Dwarven", "Falmer", "Ghosts", "Spriggans",
        "Creatures", "Animals", "GiantsTrolls", "CivilWar", "NPCs",
        "Towns", "Inns", "Exploration", "Cities", "Shops", "Dungeons", "Library"
    };
    inline std::unordered_map<std::string, std::vector<std::string>> CategoryTracks;
    inline std::set<std::string> DisabledTracks; // "category|filename"

    // Boss/NPC assignment UI state
    inline std::string BossSearchText;
    inline bool BossShowAllNPCs = false;
    inline std::string SelectedBossFormKey;
    inline std::string SelectedBossName;
    inline std::string SelectedBossEditorId;

    void RegisterMenu();
    void __stdcall RenderMainMenu();
}


