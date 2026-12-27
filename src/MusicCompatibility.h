#pragma once

#include <RE/Skyrim.h>

#include <string>
#include <string_view>

namespace DynamicBossMusic::MusicCompatibility {

    std::string ToLowerAscii(std::string s);

    // Only base-game/DLC ESM music types may ever be suppressed by DMF.
    // Anything defined or overridden by another plugin must stay untouched.
    bool IsOfficialPluginName(std::string_view pluginName);
    std::string GetEffectivePluginName(const RE::TESForm* form);
    bool IsOfficialVanillaMusicType(const RE::BGSMusicType* musicType);

    // Per-track status is the source of truth. Type-level status and track
    // history are not used to decide ownership.
    bool HasPlayingTrack(const RE::BGSMusicType* musicType);

    // Official vanilla/DLC combat/boss/battle/dragon type (by EDID).
    bool IsVanillaCombatMusicType(const RE::BGSMusicType* musicType);

    // Official vanilla combat/boss/battle/dragon type with at least one
    // genuinely playing track. Only these may receive DoFinish().
    bool IsSuppressibleVanillaCombatMusicType(const RE::BGSMusicType* musicType);
}
