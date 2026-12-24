#pragma once

#include <RE/Skyrim.h>
#include <string>
#include <thread>
#include <atomic>
#include <vector>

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
        void NotifySettingChanged();
        void CheckNow();
        void OnBossStart();
        void OnCombatEndTryResume();
        void RevalidateActivePlayback();
        void HandleExternalMusicCompatibility();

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

        std::atomic<bool> _running{ false };
        std::thread _thread;
        RE::FormID _lastCellFormID = 0;
        RE::FormID _lastLocationFormID = 0;
        std::string _currentCategory = "None";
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
