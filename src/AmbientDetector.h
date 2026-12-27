#pragma once

#include <RE/Skyrim.h>
#include <string>
#include <thread>
#include <atomic>
#include <mutex>
#include <vector>
#include <chrono>

#include "MusicState.h"

namespace DynamicBossMusic::Ambient {

    class AmbientDetector {
    public:
        static AmbientDetector* GetSingleton() {
            static AmbientDetector instance;
            return &instance;
        }

        void Register();
        void Shutdown();
        void StopCurrent();
        void ResetState();
        void ResetForLoad();
        void NotifySettingChanged();
        void CheckNow();
        void OnBossStart();
        void OnCombatEndTryResume();
        void RevalidateActivePlayback();
        void HandleExternalMusicCompatibility();
        ExternalMusicSnapshot GetExternalMusicSnapshot() const;
        bool IsPausedByExternalMusic() const { return _pausedByExternalMusic.load(std::memory_order_acquire); }
        bool ShouldYieldToExternalMusic() const;
        bool ShouldDeferCombatMusicForExternal() const;

        void SetOStimInstalled(bool installed) { _ostimInstalled = installed; }
        bool IsOStimInstalled() const { return _ostimInstalled; }
        void ResetOStimSceneState();

    private:
        AmbientDetector() = default;
        ~AmbientDetector() { Shutdown(); }

        void PollLoop();
        std::string ResolveCategory() const;
        bool IsPlayerInOStimScene() const;
        void HandleOStimSceneState();
        bool IsGameMenuPauseOpen() const;
        bool IsSpecialSceneMenuOpen() const;

        mutable std::mutex _externalSnapshotMutex;
        ExternalMusicSnapshot _externalSnapshot;
        std::atomic<bool> _pausedByExternalMusic{ false };

        std::atomic<bool> _running{ false };
        std::thread _thread;
        RE::FormID _lastCellFormID = 0;
        RE::FormID _lastLocationFormID = 0;
        std::string _currentCategory = "None";
        std::string _pendingCategory;
        std::chrono::steady_clock::time_point _pendingCategorySince{};
        std::chrono::steady_clock::time_point _externalSeenSince{};
        std::chrono::steady_clock::time_point _externalClearSince{};
        std::string _lastExternalOwnerEdid;
        bool _ambientPlaying = false;
        bool _wasEnabled = false;

        // OStim soft integration (zero dependency)
        bool _ostimInstalled = false;
        bool _ostimSceneActive = false;
        bool _isPausedByExternalScene = false;
        bool _ostimSceneFactionScanned = false;
        std::vector<RE::TESFaction*> _ostimSceneFactions;
    };
}