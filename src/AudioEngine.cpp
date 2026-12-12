#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#include <windows.h>
#include <RE/U/UI.h>

#include "AudioEngine.h"
#include "MenuUI.h"

#include <filesystem>
#include <random>
#include <algorithm>
#include <chrono>
#include <cctype>

namespace fs = std::filesystem;

namespace DynamicBossMusic::Audio {

    static bool IsSupportedAudioExtension(const fs::path& p) {
        std::string e = p.extension().string();
        if (e.empty()) {
            e = p.string(); // handle cases where only an extension token is passed
        }
        std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return (e == ".mp3" || e == ".wav" || e == ".ogg" || e == ".flac");
    }

    static std::string PathToUtf8(const fs::path& p) {
        auto u8 = p.u8string();
        return std::string(u8.begin(), u8.end());
    }

    static fs::path Utf8ToPath(const std::string& s) {
        return fs::u8path(s);
    }

    static bool PathExistsUtf8(const std::string& s) {
        std::error_code ec;
        return fs::exists(Utf8ToPath(s), ec);
    }

    static ma_result InitSoundFromFilePath(ma_engine* engine, const std::string& fullPath, ma_uint32 flags, ma_sound* sound) {
#ifdef _WIN32
        std::wstring wpath = Utf8ToPath(fullPath).wstring();
        return ma_sound_init_from_file_w(engine, wpath.c_str(), flags, nullptr, nullptr, sound);
#else
        return ma_sound_init_from_file(engine, fullPath.c_str(), flags, nullptr, nullptr, sound);
#endif
    }

    bool AudioEngine::Initialize() {
        {
            std::lock_guard<std::mutex> lock(_mutex);
            if (_engine != nullptr) {
                return true;
            }
        }

        _engine = new ma_engine();
        ma_result result = ma_engine_init(nullptr, _engine);
        if (result != MA_SUCCESS) {
            delete _engine;
            _engine = nullptr;
            return false;
        }

        _gameWindow = GetForegroundWindow();

        _running = true;
        _workerThread = std::thread(&AudioEngine::FadeWorkerLoop, this);

        ScanDirectories();
        return true;
    }

    void AudioEngine::Shutdown() {
        _running = false;
        if (_workerThread.joinable()) {
            _workerThread.join();
        }

        std::lock_guard<std::mutex> lock(_mutex);
        StopImmediateInternal();

        if (_engine != nullptr) {
            ma_engine_uninit(_engine);
            delete _engine;
            _engine = nullptr;
        }
    }

    void AudioEngine::ScanDirectories() {
        // Build locals outside lock
        std::unordered_map<std::string, std::vector<std::string>> newPaths;
        std::unordered_map<std::string, std::vector<std::string>> newTracks;
        std::vector<std::string> newCategories = UI::Categories;

        auto isAmbientCat = [](const std::string& c) {
            return c == "Inns" || c == "Cities" || c == "Shops" || c == "Dungeons";
        };

        // New structure: Data/Music/DynamicMusic/{Combat,Ambient}/<Category>/
        for (const auto& group : { std::string("Combat"), std::string("Ambient") }) {
            fs::path groupDir = kMusicBasePath / group;
            std::error_code ec;
            fs::create_directories(groupDir, ec);

            for (const auto& cat : UI::Categories) {
                bool ambient = isAmbientCat(cat);
                if (ambient != (group == "Ambient")) continue;
                fs::create_directories(groupDir / cat, ec);
            }
        }

        auto scanDir = [&](const fs::path& baseDir) {
            if (!fs::exists(baseDir) || !fs::is_directory(baseDir)) return;
            std::error_code itEc;
            for (const auto& entry : fs::directory_iterator(baseDir, itEc)) {
                if (itEc) break;
                if (!entry.is_directory()) continue;
                std::string name = PathToUtf8(entry.path().filename());

                if (name == "Combat" || name == "Ambient") {
                    std::error_code itEc2;
                    for (const auto& sub : fs::directory_iterator(entry.path(), itEc2)) {
                        if (itEc2) break;
                        if (!sub.is_directory()) continue;
                        std::string subName = PathToUtf8(sub.path().filename());
                        if (std::find(newCategories.begin(), newCategories.end(), subName) == newCategories.end()) {
                            newCategories.push_back(subName);
                        }
                        std::vector<std::string> fps, fns;
                        std::error_code itEc3;
                        for (const auto& fe : fs::directory_iterator(sub.path(), itEc3)) {
                            if (itEc3) break;
                            if (fe.is_regular_file() && IsSupportedAudioExtension(fe.path())) {
                                fps.push_back(PathToUtf8(fe.path()));
                                fns.push_back(PathToUtf8(fe.path().filename()));
                            }
                        }
                        std::sort(fps.begin(), fps.end());
                        std::sort(fns.begin(), fns.end());
                        newPaths[subName] = std::move(fps);
                        newTracks[subName] = std::move(fns);
                    }
                    continue;
                }

                if (std::find(newCategories.begin(), newCategories.end(), name) == newCategories.end()) {
                    newCategories.push_back(name);
                }
                std::vector<std::string> fps, fns;
                std::error_code itEc4;
                for (const auto& fe : fs::directory_iterator(entry.path(), itEc4)) {
                    if (itEc4) break;
                    if (fe.is_regular_file() && IsSupportedAudioExtension(fe.path())) {
                        fps.push_back(PathToUtf8(fe.path()));
                        fns.push_back(PathToUtf8(fe.path().filename()));
                    }
                }
                std::sort(fps.begin(), fps.end());
                std::sort(fns.begin(), fns.end());
                newPaths[name] = std::move(fps);
                newTracks[name] = std::move(fns);
            }
        };

        scanDir(kMusicBasePath);

        // Swap under lock
        std::lock_guard<std::mutex> lock(_mutex);
        _categoryFilePaths.swap(newPaths);
        UI::CategoryTracks.swap(newTracks);
        UI::Categories.swap(newCategories);
    }
    void AudioEngine::PlayRandomFromCategory(std::string category, float fadeInSec) {
        if (_scenePaused.load()) {
            return;
        }
        std::string chosenPath;
        std::string chosenName;
        bool noTracks = false;

        {
            std::lock_guard<std::mutex> lock(_mutex);
            auto it = _categoryFilePaths.find(category);
            if (it == _categoryFilePaths.end() || it->second.empty()) {
                // Seçilen kategori boşsa GeneralBoss'a düş
                it = _categoryFilePaths.find("GeneralBoss");
                if (it == _categoryFilePaths.end() || it->second.empty()) {
                    return;
                }
            }

            // Filter disabled tracks
            std::vector<std::string> enabled;
            for (const auto& p : it->second) {
                std::string key = category + "|" + PathToUtf8(Utf8ToPath(p).filename());
                if (UI::DisabledTracks.count(key) == 0) enabled.push_back(p);
            }
            if (enabled.empty() && category != "GeneralBoss") {
                auto git = _categoryFilePaths.find("GeneralBoss");
                if (git != _categoryFilePaths.end() && !git->second.empty()) {
                    std::vector<std::string> genEnabled;
                    for (const auto& p : git->second) {
                        std::string key = std::string("GeneralBoss") + "|" + PathToUtf8(Utf8ToPath(p).filename());
                        if (UI::DisabledTracks.count(key) == 0) genEnabled.push_back(p);
                    }
                    if (!genEnabled.empty()) {
                        enabled = genEnabled;
                        category = "GeneralBoss";
                    }
                }
            }
            noTracks = enabled.empty();

            if (!noTracks) {
                const auto& list = enabled;
                if (list.size() == 1 || !UI::Settings.randomizeTracks) {
                    chosenPath = list[0];
                } else {
                    // Aynı şarkının üst üste iki kez çalmasını engelle
                    static std::mt19937 rng(std::random_device{}());
                    std::uniform_int_distribution<size_t> dist(0, list.size() - 1);
                    for (int attempt = 0; attempt < 5; ++attempt) {
                        chosenPath = list[dist(rng)];
                        if (chosenPath != _lastPlayedTrack) {
                            break;
                        }
                    }
                }
                chosenName = PathToUtf8(Utf8ToPath(chosenPath).filename());
            }
        }

        if (noTracks) {
            Stop(UI::Settings.fadeDuration);
            return;
        }

        // Crossfade: if currently playing, queue pending and fade out
        {
            std::lock_guard<std::mutex> lock(_mutex);
            if (_isPlaying && _activeSound != nullptr) {
                _pendingPath = chosenPath;
                _pendingName = chosenName;
                _pendingFadeIn = fadeInSec;
                _hasPending = true;

                _isFadingOut = true;
                float ticks = (UI::Settings.combatAmbientFadeDuration * 1000.0f) / 25.0f;
                _fadeStepPerTick = std::max(0.005f, _currentFadeVolume.load() / std::max(1.0f, ticks));
                return;
            }
        }

        PlayFile(chosenPath, chosenName, fadeInSec);
    }

    void AudioEngine::PlayFile(const std::string& fullPath, const std::string& displayName, float fadeInSec) {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_scenePaused.load()) {
            return;
        }
        _hasPending = false;
        _paused = false;
        _resumeRequested = false;
        if (_engine == nullptr || !PathExistsUtf8(fullPath)) {
            return;
        }

        StopImmediateInternal();

        _activeSound = new ma_sound();
        ma_uint32 flags = MA_SOUND_FLAG_STREAM; // Büyük müzik dosyalarını RAM'i şişirmeden stream eder
        ma_result res = InitSoundFromFilePath(_engine, fullPath, flags, _activeSound);
        if (res != MA_SUCCESS) {
            delete _activeSound;
            _activeSound = nullptr;
            return;
        }

        ma_sound_set_looping(_activeSound, MA_TRUE);

        _targetVolume = UI::Settings.masterVolume;
        _isFadingOut = false;

        if (fadeInSec <= 0.05f) {
            _currentFadeVolume = _targetVolume.load();
            _fadeStepPerTick = 1.0f;
        } else {
            _currentFadeVolume = 0.0f;
            float ticks = (fadeInSec * 1000.0f) / 25.0f; // Her 25ms'de bir adım
            _fadeStepPerTick = (_targetVolume.load() / std::max(1.0f, ticks));
        }

        ma_sound_set_volume(_activeSound, _currentFadeVolume.load());
        ma_sound_start(_activeSound);

        _isPlaying = true;
        _currentTrackName = displayName;
        _lastPlayedTrack = fullPath;
        _paused = false;
        _resumeRequested = false;
        UI::CurrentlyPlayingTrack = displayName;
    }

    void AudioEngine::Stop(float fadeOutSec) {
        std::lock_guard<std::mutex> lock(_mutex);
        _hasPending = false;
        _paused = false;
        _resumeRequested = false;
        _scenePaused = false;
        if (!_isPlaying || _activeSound == nullptr) {
            return;
        }

        if (fadeOutSec <= 0.05f) {
            StopImmediateInternal();
            return;
        }

        _isFadingOut = true;
        float ticks = (fadeOutSec * 1000.0f) / 25.0f;
        _fadeStepPerTick = std::max(0.005f, _currentFadeVolume.load() / std::max(1.0f, ticks));
    }

    void AudioEngine::SetMasterVolume(float volume) {
        _targetVolume = std::clamp(volume, 0.0f, 1.0f);
        std::lock_guard<std::mutex> lock(_mutex);
        if (_activeSound != nullptr && !_isFadingOut) {
            _currentFadeVolume = _targetVolume.load();
            ma_sound_set_volume(_activeSound, _currentFadeVolume.load());
        }
    }

    void AudioEngine::SetPaused(bool paused, float customFadeSec) {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_scenePaused.load()) {
            // Scene pause owns the sound state; ignore external pause toggles.
            return;
        }
        if (_activeSound == nullptr || !_isPlaying) {
            return;
        }
        float fadeSec = (customFadeSec >= 0.0f) ? customFadeSec : UI::Settings.fadeDuration;
        _pauseFadeSec = fadeSec;
        if (paused) {
            if (_paused) return;
            _paused = true;
            _isFadingOut = true;
            float ticks = (fadeSec * 1000.0f) / 25.0f;
            _fadeStepPerTick = std::max(0.005f, _currentFadeVolume.load() / std::max(1.0f, ticks));
        } else {
            if (!_paused) return;
            _paused = false;
            _resumeRequested = true;
        }
    }

    void AudioEngine::SetDialogueOpen(bool open) {
        _isDialogueOpen = open;
    }

    void AudioEngine::ResetScenePause() {
        std::lock_guard<std::mutex> lock(_mutex);
        _scenePaused = false;
        if (_paused && _activeSound == nullptr) {
            _paused = false;
            _resumeRequested = false;
        }
    }

    void AudioEngine::SetScenePaused(bool paused, float customFadeSec) {
        std::lock_guard<std::mutex> lock(_mutex);
        if (paused) {
            if (_scenePaused.load()) return;
            _scenePaused = true;
            _hasPending = false; // don't start queued crossfades during scene
            _resumeRequested = false;
            if (_activeSound == nullptr || !_isPlaying) {
                // Nothing playing now; keep flag so new tracks won't start.
                _paused = true;
                return;
            }
            float fadeSec = (customFadeSec >= 0.0f) ? customFadeSec : UI::Settings.fadeDuration;
            _pauseFadeSec = fadeSec;
            _paused = true;
            _isFadingOut = true;
            float ticks = (fadeSec * 1000.0f) / 25.0f;
            _fadeStepPerTick = std::max(0.005f, _currentFadeVolume.load() / std::max(1.0f, ticks));
        } else {
            if (!_scenePaused.load()) return;
            _scenePaused = false;
            if (_activeSound == nullptr || !_isPlaying) {
                _paused = false;
                _resumeRequested = false;
                return;
            }
            // Resume from preserved cursor.
            _paused = false;
            _resumeRequested = true;
        }
    }

    bool AudioEngine::IsPlaying() const {
        return _isPlaying.load();
    }

    std::string AudioEngine::GetCurrentTrackName() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _currentTrackName;
    }

    std::string AudioEngine::GetTrackFullPath(const std::string& category, const std::string& trackName) const {
        std::lock_guard<std::mutex> lock(_mutex);
        auto it = _categoryFilePaths.find(category);
        if (it == _categoryFilePaths.end()) return "";
        for (const auto& p : it->second) {
            if (PathToUtf8(Utf8ToPath(p).filename()) == trackName) return p;
        }
        return "";
    }

    void AudioEngine::StartSoundLocked(const std::string& fullPath, const std::string& displayName, float fadeInSec) {
        _activeSound = new ma_sound();
        ma_uint32 flags = MA_SOUND_FLAG_STREAM;
        ma_result res = InitSoundFromFilePath(_engine, fullPath, flags, _activeSound);
        if (res != MA_SUCCESS) {
            delete _activeSound;
            _activeSound = nullptr;
            return;
        }

        ma_sound_set_looping(_activeSound, MA_TRUE);

        _targetVolume = UI::Settings.masterVolume;
        _isFadingOut = false;

        if (fadeInSec <= 0.05f) {
            _currentFadeVolume = _targetVolume.load();
            _fadeStepPerTick = 1.0f;
        } else {
            _currentFadeVolume = 0.0f;
            float ticks = (fadeInSec * 1000.0f) / 25.0f;
            _fadeStepPerTick = (_targetVolume.load() / std::max(1.0f, ticks));
        }

        ma_sound_set_volume(_activeSound, _currentFadeVolume.load());
        ma_sound_start(_activeSound);

        _isPlaying = true;
        _currentTrackName = displayName;
        _lastPlayedTrack = fullPath;
        _paused = false;
        _resumeRequested = false;
        UI::CurrentlyPlayingTrack = displayName;
    }

    void AudioEngine::StopImmediateInternal() {
        if (_activeSound != nullptr) {
            ma_sound_stop(_activeSound);
            ma_sound_uninit(_activeSound);
            delete _activeSound;
            _activeSound = nullptr;
        }
        _isPlaying = false;
        _isFadingOut = false;
        _currentFadeVolume = 0.0f;
        _currentTrackName = "None";
        UI::CurrentlyPlayingTrack = "None";

        if (_hasPending) {
            std::string p = _pendingPath;
            std::string n = _pendingName;
            float f = _pendingFadeIn;
            _hasPending = false;
            if (_engine != nullptr) {
                StartSoundLocked(p, n, f);
            }
        }
    }

    void AudioEngine::FadeWorkerLoop() {
        while (_running) {
            std::this_thread::sleep_for(std::chrono::milliseconds(25));

            std::lock_guard<std::mutex> lock(_mutex);
            if (!_isPlaying || _activeSound == nullptr) {
                continue;
            }

            // Alt-tab / focus handling: pause when game is not foreground
            DWORD fgPid = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &fgPid);
            bool foreground = (fgPid == GetCurrentProcessId());
            if (!foreground && !_focusPaused) {
                ma_sound_stop(_activeSound);
                _focusPaused = true;
            } else if (foreground && _focusPaused) {
                if (!_paused) ma_sound_start(_activeSound);
                _focusPaused = false;
            }
            if (_focusPaused) {
                continue;
            }

            // Scene pause: keep cursor/track, do nothing until resumed.
            if (_scenePaused.load()) {
                continue;
            }

            // Resume from pause fade
            if (_resumeRequested) {
                _resumeRequested = false;
                _isFadingOut = false;
                ma_sound_start(_activeSound);
                _currentFadeVolume = 0.0f;
                float ticks = (_pauseFadeSec * 1000.0f) / 25.0f;
                _fadeStepPerTick = (UI::Settings.masterVolume / std::max(1.0f, ticks));
            }

            // Dialogue ducking state
            _dialogueDucked = _isDialogueOpen.load();

            float cur = _currentFadeVolume.load();
            float step = _fadeStepPerTick.load();

            if (_isFadingOut) {
                cur -= step;
                if (cur <= 0.001f) {
                    if (_paused) {
                        ma_sound_stop(_activeSound);
                        _currentFadeVolume = 0.0f;
                        _isFadingOut = false;
                    } else {
                        StopImmediateInternal();
                    }
                } else {
                    _currentFadeVolume = cur;
                    ma_sound_set_volume(_activeSound, cur);
                }
            } else {
                float master = UI::Settings.masterVolume;
                float desired = _dialogueDucked ? (master * 0.3f) : master;
                float delta = 0.02f;
                if (cur < desired - 0.001f) {
                    cur = std::min(desired, cur + delta);
                    _currentFadeVolume = cur;
                    ma_sound_set_volume(_activeSound, cur);
                } else if (cur > desired + 0.001f) {
                    cur = std::max(desired, cur - delta);
                    _currentFadeVolume = cur;
                    ma_sound_set_volume(_activeSound, cur);
                }
            }
        }
    }
}