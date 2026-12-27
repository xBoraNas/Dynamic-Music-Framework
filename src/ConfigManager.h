#pragma once

#include <string>
#include <vector>
#include <unordered_map>

#include "MenuUI.h"

namespace DynamicBossMusic::Config {
    struct OperationResult {
        bool ok = false;
        std::string message;
    };

    struct PresetRuleStatus {
        enum class State { Disabled, GlobalDisabled, Active, Partial, Overridden };
        State state = State::Disabled;
        bool enabled = false;
        int pluginRuleCount = 0;
        int npcOverrideCount = 0;
        int categoryCount = 0;
        int categoryTrackCount = 0;
        int activeRuleCount = 0;
        int shadowedRuleCount = 0;
        std::vector<std::string> shadowedRules;
    };

    void Load();
    void Save();

    // Modular preset management
    OperationResult RefreshPresets(); // clears cache, rescans Presets/*.json, reloads persisted states, rebuilds/revalidates
    void RebuildEffectiveRules();   // merges user config + enabled presets (user config wins)

    const std::vector<UI::PluginRule>& GetEffectivePluginRules();
    const UI::PluginRule* FindEffectivePluginRule(const std::string& pluginName);
    const std::vector<UI::BossMusicOverride>& GetEffectiveNpcOverrides();
    const std::unordered_map<std::string, std::vector<std::string>>& GetPresetCategoryAdditions();
    PresetRuleStatus GetPresetRuleStatus(const UI::PresetDefinition& preset);
    std::vector<std::string> GetEnabledPresetsForPluginRule(const std::string& pluginName);
    bool IsPluginCurrentlyLoaded(const std::string& pluginName);

    // Export & Import
    std::string PresetsDirectory();
    std::string ExportsDirectory();
    std::string DefaultExportFileName();
    std::vector<std::string> ListExportFiles();
    OperationResult ExportConfig(const std::string& fileName, bool includeSettings);
    OperationResult ImportConfig(const std::string& fileName, bool merge, bool overwriteConflicts);
    OperationResult ImportPresetIntoMainConfig(const std::string& fileName);
}
