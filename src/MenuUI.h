#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include <map>
#include <set>
#include <algorithm>
#include <cstdint>

namespace DynamicBossMusic::UI {
    struct NowPlayingHudSettings {
        bool enabled = true;
        bool autoHide = true;
        float displaySeconds = 8.0f;
        std::string corner = "TopRight";
        float opacity = 0.85f;
        bool hideInMenus = true;
    };

    struct ModSettings {
        bool enabled = true;
        bool enableCombatMusic = true;
        float masterVolume = 0.80f;
        float combatVolume = 1.00f;
        float ambientVolume = 1.00f;
        float fadeDuration = 2.0f;
        float combatAmbientFadeDuration = 1.5f;
        float combatTransitionFadeSeconds = 2.0f;
        std::uint32_t rescanHotkey = 0;
        bool muteVanillaCombat = true;
        bool respectExternalMusic = true;
        bool presetsEnabled = true;
        NowPlayingHudSettings nowPlayingHud;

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

    // Plugin-wide rule (user config): applies to enemies whose base TESNPC is
    // defined by the matching plugin filename (case-insensitive).
    struct PluginRule {
        std::string plugin;
        bool bossOnly = false;
        std::vector<std::string> combatTracks;
        std::vector<std::string> bossTracks;
        std::vector<std::string> phase2Tracks;
    };
    inline std::vector<PluginRule> PluginRules;

    // Modular JSON preset loaded from Data/SKSE/Plugins/DynamicMusicFramework/Presets/*.json
    struct PresetDefinition {
        std::string fileName;       // filename only, used as persistent state key
        std::string presetName;
        std::string author;
        std::string version;
        std::string description;
        int priority = 0;
        std::vector<PluginRule> pluginRules;
        std::vector<BossMusicOverride> npcOverrides;
        std::unordered_map<std::string, std::vector<std::string>> categoryAdditions;
        int missingTrackCount = 0;
    };
    inline std::vector<PresetDefinition> Presets;
    inline std::map<std::string, bool> PresetStates; // filename -> enabled (missing = enabled)

    inline bool IsPresetEnabled(const std::string& fileName) {
        auto it = PresetStates.find(fileName);
        return it == PresetStates.end() ? true : it->second;
    }

    // Loaded plugins containing at least one TESNPC, for the Plugin-Wide Rules dropdown.
    inline std::vector<std::string> LoadedNpcPlugins;

    // ArayÃ¼z Ã¶nizleme durumu
    inline std::string CurrentlyPlayingTrack = "None";

    // Soft integrations
    inline bool OStimInstalled = false;
    inline std::string SelectedCategory = "General";
    inline std::vector<std::string> Categories = {
        "General", "Phase2", "Bosses",
        "Dragons", "LegendaryDragons", "Undead", "Vampires", "Daedra", "Dwarven", "Falmer", "Ghosts", "Spriggans",
        "Creatures", "Animals", "Giants", "Trolls", "Werewolves", "CivilWar", "CivilWarFinale", "NPCs",
        "Towns", "Inns", "Exploration", "Cities", "Shops", "Dungeons", "Library"
    };
    inline std::unordered_map<std::string, std::vector<std::string>> CategoryTracks;
    inline std::set<std::string> DisabledTracks; // "category|filename"

    // Shared Library: track ref -> categories it is sent to. Assigned library
    // tracks are added to that category's rotation without copying the file.
    inline std::unordered_map<std::string, std::vector<std::string>> LibraryAssignments;

    inline bool IsLibraryAssignedTo(const std::string& trackRef, const std::string& category) {
        auto it = LibraryAssignments.find(trackRef);
        if (it == LibraryAssignments.end()) return false;
        return std::find(it->second.begin(), it->second.end(), category) != it->second.end();
    }

    inline bool ToggleLibraryAssignment(const std::string& trackRef, const std::string& category) {
        if (trackRef.empty() || category.empty() || category == "Library") return false;
        auto& list = LibraryAssignments[trackRef];
        auto it = std::find(list.begin(), list.end(), category);
        bool assigned = false;
        if (it == list.end()) {
            list.push_back(category);
            assigned = true;
        } else {
            list.erase(it);
        }
        if (list.empty()) LibraryAssignments.erase(trackRef);
        return assigned;
    }

    // Boss/NPC assignment UI state
    struct NpcBrowserEntry {
        std::string displayName;      // "Alduin (6 variants)" or name
        std::string name;             // base (non-variant-suffixed) name, used for search relevance
        std::string primaryFormKey;
        std::string primaryEditorId;
        std::vector<std::string> formKeys;
        std::vector<std::pair<std::string, std::string>> variants; // formKey, editorId
        bool isUnique = false;        // grouped TESNPC record had IsUnique() flag set

        // Precomputed search helpers (built once at kDataLoaded).
        std::string nameLower;
        std::string displayNameLower;
        std::string searchBlobLower;  // lower-case names/editorIDs/formKeys/plugins
        std::string primaryPlugin;
        std::vector<std::string> normalizedFormIds; // lower-case hex, 0x/leading zeros stripped
        std::vector<std::string> variantPlugins;
    };

    inline std::string BossSearchText;
    inline bool NpcUniqueOnly = false;
    inline bool NpcAssignedOnly = false;
    inline std::string NpcPluginFilter = "All plugins";
    inline std::string SelectedBossFormKey;
    inline std::string SelectedBossName;
    inline std::string SelectedBossEditorId;
    inline std::vector<std::string> SelectedBossGroupFormKeys; // all form keys in selected grouped entry
    inline std::vector<NpcBrowserEntry> NpcBrowserCache;
    inline bool NpcBrowserCacheBuilt = false;

    void BuildNpcBrowserCache();
    void RegisterMenu();
    void __stdcall RenderMainMenu();
    void __stdcall RenderNowPlayingHud();
    bool IsHotkeyCaptureBlocked(bool allowDuringBinding);
}


