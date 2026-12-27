#pragma once

#include <cstdint>
#include <string>

namespace DynamicBossMusic {

    // Thread-safe copy of DMF's playback state for UI/HUD and cross-thread checks.
    struct PlaybackSnapshot {
        std::string trackName = "None";
        std::string trackRef;
        std::string category;
        bool isAmbient = false;
        bool isPlaying = false;
        bool isPaused = false;
        bool isFocusPaused = false;
        bool isScenePaused = false;
        bool isFadingOut = false;
        bool isDialogueOpen = false;
        bool isAudible = false;
        bool isStopping = false;
    };

    // Result of the periodic scan of non-DMF BGSMusicType playback.
    struct ExternalMusicSnapshot {
        bool anyPlaying = false;
        bool vanillaPlaying = false;
        bool customOrMtdPlaying = false;
        std::uint8_t priority = 0;
        std::string ownerEdid;
        std::string pluginName;
    };
}
