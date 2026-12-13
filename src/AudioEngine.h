#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <atomic>
#include <thread>
#include <filesystem>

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
        void PlayRandomFromCategory(std::string category, float fadeInSec = 2.0f);
        void PlayRandomFromCategories(const std::vector<std::string>& categories, float fadeInSec = 2.0f);
        void PlayRandomFromRefs(const std::vector<std::string>& refs, float fadeInSec = 2.0f, const std::string& contextName = "");
        void PlayFile(const std::string& pathOrRef, const std::string& displayName, float fadeInSec = 2.0f);
        void Stop(float fadeOutSec = 2.0f);

        // Oyun ici durum guncellemeleri
        void SetMasterVolume(float volume);
        void SetPaused(bool paused, float customFadeSec = -1.0f);
        void SetDialogueOpen(bool open);
        void SetScenePaused(bool paused, float customFadeSec = -1.0f);
        bool IsScenePaused() const { return _scenePaused.load(); }
        void ResetScenePause();
        bool IsPlaying() const;
        std::string GetCurrentTrackName() const;
        std::string GetTrackFullPath(const std::string& category, const std::string& trackName) const;

        // Relative-path helpers (refs are relative to Data/Music/DynamicMusic, forward slashes)
        static std::string NormalizeTrackRef(std::string ref);
        static std::filesystem::path ResolveTrackRef(const std::string& ref);
        std::vector<std::string> GetAllTrackRefs() const;
        std::vector<std::string> GetTrackRefsForCategory(const std::string& category) const;
        bool HasTracksForCategory(const std::string& category) const;
        bool HasEnabledTracksForCategory(const std::string& category) const;

    private:
        AudioEngine() = default;
        ~AudioEngine() { Shutdown(); }

        AudioEngine(const AudioEngine&) = delete;
        AudioEngine& operator=(const AudioEngine&) = delete;

        void FadeWorkerLoop();
        void StopImmediateInternal();
        void StartSoundLocked(const std::string& fullPath, const std::string& displayName, float fadeInSec);

        ma_engine* _engine = nullptr;
        ma_sound* _activeSound = nullptr;

        mutable std::mutex _mutex;
        std::string _currentTrackName = "None";
        std::string _lastPlayedTrack;

        // Crossfade / pending play
        bool _hasPending = false;
        std::string _pendingPath;
        std::string _pendingName;
        float _pendingFadeIn = 2.0f;

        // Focus handling
        void* _gameWindow = nullptr;
        bool _focusPaused = false;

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