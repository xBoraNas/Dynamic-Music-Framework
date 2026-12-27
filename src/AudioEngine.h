#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <atomic>
#include <thread>
#include <filesystem>
#include <cstdint>

#include "MusicState.h"
#include "TrackCooldown.h"

struct ma_engine;
struct ma_sound;

namespace DynamicBossMusic::Audio {

    // Single normalized music root. All track refs are stored relative to this
    // folder and must never be prefixed with Data/ a second time.
    inline constexpr wchar_t kMusicBasePathW[] = L"Data\\Music\\DynamicMusic";
    inline const std::filesystem::path kMusicBasePath{ kMusicBasePathW };

    class AudioEngine {
    public:
        static AudioEngine& GetSingleton() {
            static AudioEngine instance;
            return instance;
        }

        bool Initialize();
        void Shutdown();

        // Data/Music/DynamicMusic altindaki klasorleri tarar (MO2 VFS-safe)
        void ScanDirectories();

        // Oynatma kontrolleri
        void PlayRandomFromCategory(std::string category, float fadeInSec = 2.0f, bool isAmbient = false);
        void PlayRandomFromCategories(const std::vector<std::string>& categories, float fadeInSec = 2.0f, bool isAmbient = false);
        void PlayRandomFromRefs(const std::vector<std::string>& refs, float fadeInSec = 2.0f, const std::string& contextName = "", bool isAmbient = false);
        void PlayFile(const std::string& pathOrRef, const std::string& displayName, float fadeInSec = 2.0f, bool isAmbient = false, const std::string& categoryContext = "", bool loop = true, std::uint64_t startFrame = 0);
        void Stop(float fadeOutSec = 2.0f);
        void StopImmediateForLoad();

        // Ambient resume (combat interruption)
        void SnapshotAmbientResume(const std::string& category);
        bool TryResumeAmbient(const std::string& category, float fadeInSec = 2.0f);
        void ClearAmbientResume();
        void OnAmbientCategoryChanged(const std::string& newCategory);

        // Assignment-save revalidation
        std::string GetCurrentTrackRef() const;
        std::string GetPendingTrackRef() const;
        std::string GetPendingCategory() const;
        bool HasPendingAmbientTrack() const;
        bool HasPendingTrack() const;
        void ClearPendingTrack();
        void CancelPendingCrossfadeKeepCurrent();
        bool IsTrackInEnabledCategoryPool(const std::string& trackRef, const std::string& category) const;
        void PruneAmbientResumeForAssignments();

        // Oyun ici durum guncellemeleri
        void SetMasterVolume(float volume);
        void SetMasterVolume(float volume, float combatVolume, float ambientVolume);
        void SetPaused(bool paused, float customFadeSec = -1.0f);
        void SetDialogueOpen(bool open);
        void SetScenePaused(bool paused, float customFadeSec = -1.0f);
        bool IsScenePaused() const { return _scenePaused.load(); }
        void ResetScenePause();
        bool IsPlaying() const;
        bool ConsumeFocusRegainedEvent();
        std::string GetCurrentTrackName() const;
        std::string GetCurrentCategory() const;
        bool IsCurrentAmbient() const;
        PlaybackSnapshot GetPlaybackState() const;
        bool HasCombatPlayback() const;
        std::string GetTrackFullPath(const std::string& category, const std::string& trackName) const;

        // Relative-path helpers (refs are relative to Data/Music/DynamicMusic, forward slashes)
        static std::string NormalizeTrackRef(std::string ref);
        static std::filesystem::path ResolveTrackRef(const std::string& ref);
        static bool IsTrackDisabled(const std::string& category, const std::string& ref);
        static bool IsRefDisabledForContext(const std::string& context, const std::string& ref);
        std::vector<std::string> GetAllTrackRefs() const;
        std::vector<std::string> GetTrackRefsForCategory(const std::string& category) const;
        std::vector<std::string> GetEnabledTrackRefsForCategory(const std::string& category) const;
        bool HasTracksForCategory(const std::string& category) const;
        bool HasEnabledTracksForCategory(const std::string& category) const;
        bool HasPlayableTracksForCategory(const std::string& category) const;

        // Failed-track cooldown controls
        bool IsTrackOnCooldown(const std::string& pathOrRef) const;
        void ClearTrackCooldown(const std::string& pathOrRef);
        void ClearAllTrackCooldowns();

    private:
        AudioEngine() = default;
        ~AudioEngine() { Shutdown(); }

        AudioEngine(const AudioEngine&) = delete;
        AudioEngine& operator=(const AudioEngine&) = delete;

        void FadeWorkerLoop();
        void StopImmediateInternal();
        void StartSoundLocked(const std::string& fullPath, const std::string& displayName, float fadeInSec, bool isAmbient = false, const std::string& categoryContext = "", bool loop = true, std::uint64_t startFrame = 0);
        std::string PickTrackLocked(const std::string& bagKey, const std::vector<std::string>& candidates);

        ma_engine* _engine = nullptr;
        ma_sound* _activeSound = nullptr;

        mutable std::mutex _mutex;
        std::string _currentTrackName = "None";
        std::string _lastPlayedTrack;
        std::string _currentCategoryContext;
        bool _currentIsAmbient = false;

        // Ambient resume snapshot (saved before combat interruption)
        bool _hasAmbientResume = false;
        std::string _ambientResumeRef;
        std::string _ambientResumeCategory;
        std::uint64_t _ambientResumeFrame = 0;

        // Crossfade / pending play
        bool _hasPending = false;
        std::string _pendingPath;
        std::string _pendingName;
        float _pendingFadeIn = 2.0f;
        bool _pendingIsAmbient = false;
        std::string _pendingCategory;
        bool _pendingLoop = true;
        std::uint64_t _pendingStartFrame = 0;

        // Focus handling
        void* _gameWindow = nullptr;
        bool _focusPaused = false;
        std::atomic<bool> _focusRegainedEvent{ false };

        // Pause fade handling
        bool _paused = false;
        bool _resumeRequested = false;
        float _pauseFadeSec = 2.0f;

        // External scene pause (e.g. OStim). Preserves playback cursor.
        std::atomic<bool> _scenePaused{ false };

        // Dialogue ducking
        std::atomic<bool> _isDialogueOpen{ false };
        bool _dialogueDucked = false;

        // Kategorilere göre tam dosya yolları
        std::unordered_map<std::string, std::vector<std::string>> _categoryFilePaths;

        // Shuffle bags keyed by pool/category.
        std::unordered_map<std::string, std::vector<std::string>> _shuffleBags;

        // Recently failed tracks (30s cooldown) to avoid retry/log spam.
        TrackFailureCooldown _trackCooldown;

        // Fade ve arka plan kontrolü
        std::atomic<bool> _running{ false };
        std::atomic<bool> _isPlaying{ false };
        std::atomic<bool> _isFadingOut{ false };
        std::atomic<float> _targetVolume{ 0.80f };
        std::atomic<float> _currentFadeVolume{ 0.0f };
        std::atomic<float> _fadeStepPerTick{ 0.02f };

        std::thread _workerThread;
    };
}