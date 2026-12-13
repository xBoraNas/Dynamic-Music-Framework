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
#include <string_view>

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
        fs::path p = AudioEngine::ResolveTrackRef(s);
        return fs::exists(p, ec);
    }

    static std::string ToLowerAscii(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return s;
    }

    static std::string NormalizeSlashes(std::string s) {
        std::replace(s.begin(), s.end(), '\\', '/');
        return s;
    }

    std::string AudioEngine::NormalizeTrackRef(std::string ref) {
        // Trim surrounding whitespace.
        auto isSpace = [](unsigned char c) { return std::isspace(c) != 0; };
        ref.erase(ref.begin(), std::find_if(ref.begin(), ref.end(), [&](char c) { return !isSpace(static_cast<unsigned char>(c)); }));
        while (!ref.empty() && isSpace(static_cast<unsigned char>(ref.back()))) ref.pop_back();

        // Strip accidental wrapping quotes.
        if (ref.size() >= 2 &&
            ((ref.front() == '"' && ref.back() == '"') || (ref.front() == '\'' && ref.back() == '\''))) {
            ref = ref.substr(1, ref.size() - 2);
        }

        ref = NormalizeSlashes(ref);

        const bool absolute = Utf8ToPath(ref).is_absolute();
        if (!absolute) {
            while (ref.rfind("./", 0) == 0) ref.erase(0, 2);
            while (!ref.empty() && ref.front() == '/') ref.erase(ref.begin());
        }

        // Collapse duplicate slashes.
        std::string out;
        out.reserve(ref.size());
        bool prevSlash = false;
        for (char c : ref) {
            bool isSlash = (c == '/');
            if (isSlash && prevSlash) continue;
            out.push_back(c);
            prevSlash = isSlash;
        }

        // Strip a leading music-root prefix. Older configs/UI could store refs as
        // "Data/Music/DynamicMusic/..." (or the legacy DynamicBoss root). Without
        // this, ResolveTrackRef would produce "Data/Music/DynamicMusic/Data/...".
        if (!absolute) {
            std::string lower = ToLowerAscii(out);
            auto stripPrefix = [&](std::string_view prefix) {
                if (lower.size() >= prefix.size() && lower.compare(0, prefix.size(), prefix) == 0) {
                    out.erase(0, prefix.size());
                    lower.erase(0, prefix.size());
                    while (!out.empty() && out.front() == '/') out.erase(out.begin());
                }
            };
            stripPrefix("data/music/dynamicmusic/");
            stripPrefix("music/dynamicmusic/");
            stripPrefix("data/music/dynamicboss/");
            stripPrefix("music/dynamicboss/");
            // Last-resort guard against a stray leading "Data/" that would double
            // the data folder when resolved against the music root.
            stripPrefix("data/");
            if (lower == "data/music/dynamicmusic" || lower == "music/dynamicmusic") out.clear();
        }
        return out;
    }

    // Build a ref relative to the music root without canonical()/weakly_canonical()
    // (both are unsafe with MO2's virtual file system).
    static std::string MakeTrackRef(const fs::path& filePath) {
        std::string full = NormalizeSlashes(PathToUtf8(filePath));
        std::string base = NormalizeSlashes(PathToUtf8(kMusicBasePath));
        std::string lowerFull = ToLowerAscii(full);
        std::string lowerBase = ToLowerAscii(base);

        std::string ref;
        if (lowerFull.rfind(lowerBase + "/", 0) == 0) {
            ref = full.substr(base.size() + 1);
        } else {
            // Purely lexical fallback; never touches the real filesystem.
            fs::path lex = filePath.lexically_relative(kMusicBasePath);
            ref = AudioEngine::NormalizeTrackRef(PathToUtf8(lex));
        }

        ref = AudioEngine::NormalizeTrackRef(ref);
        if (ref.empty() || ref == ".." || ref.rfind("../", 0) == 0) {
            ref = AudioEngine::NormalizeTrackRef(PathToUtf8(filePath.filename()));
        }
        return ref;
    }

    std::filesystem::path AudioEngine::ResolveTrackRef(const std::string& ref) {
        std::string norm = NormalizeTrackRef(ref);
        if (norm.empty()) return {};
        fs::path p = Utf8ToPath(norm);
        if (p.is_absolute()) return p;
        // Relative refs are relative to Data/Music/DynamicMusic
        return kMusicBasePath / p;
    }

    static ma_result InitSoundFromFilePath(ma_engine* engine, const std::string& fullPathOrRef, ma_uint32 flags, ma_sound* sound) {
        fs::path p = AudioEngine::ResolveTrackRef(fullPathOrRef);
#ifdef _WIN32
        std::wstring wpath = p.wstring();
        return ma_sound_init_from_file_w(engine, wpath.c_str(), flags, nullptr, nullptr, sound);
#else
        std::string u8 = PathToUtf8(p);
        return ma_sound_init_from_file(engine, u8.c_str(), flags, nullptr, nullptr, sound);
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
        std::unordered_map<std::string, std::vector<std::string>> newPaths; // category -> relative refs
        std::unordered_map<std::string, std::vector<std::string>> newTracks; // category -> display names (refs)
        std::vector<std::string> newCategories = UI::Categories;

        auto ensureCategory = [&](const std::string& name) {
            if (std::find(newCategories.begin(), newCategories.end(), name) == newCategories.end()) {
                newCategories.push_back(name);
            }
        };

        auto addRef = [&](const std::string& category, const fs::path& filePath) {
            std::string ref = MakeTrackRef(filePath);
            if (ref.empty()) return;
            auto& vec = newPaths[category];
            if (std::find(vec.begin(), vec.end(), ref) == vec.end()) {
                vec.push_back(ref);
            }
        };

        auto scanFilesFlat = [&](const fs::path& dir, const std::string& category) {
            std::error_code ec;
            if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return;
            ensureCategory(category);
            std::error_code itEc;
            fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, itEc);
            for (; !itEc && it != fs::directory_iterator(); it.increment(itEc)) {
                const auto& entry = *it;
                std::error_code ec2;
                if (entry.is_regular_file(ec2) && !ec2 && IsSupportedAudioExtension(entry.path())) {
                    addRef(category, entry.path());
                }
            }
            auto& v = newPaths[category];
            std::sort(v.begin(), v.end());
            newTracks[category] = v; // display as refs (zero-copy identifiers)
        };

        auto scanFilesRecursive = [&](const fs::path& dir, const std::string& category) {
            std::error_code ec;
            if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return;
            ensureCategory(category);
            std::error_code itEc;
            fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, itEc);
            for (; !itEc && it != fs::recursive_directory_iterator(); it.increment(itEc)) {
                const auto& entry = *it;
                std::error_code ec2;
                if (entry.is_regular_file(ec2) && !ec2 && IsSupportedAudioExtension(entry.path())) {
                    addRef(category, entry.path());
                }
            }
            auto& v = newPaths[category];
            std::sort(v.begin(), v.end());
            newTracks[category] = v;
        };

        // MO2 VFS-safe: do not canonicalize; only create defaults if root is missing.
        {
            std::error_code ec;
            bool rootExists = fs::exists(kMusicBasePath, ec) && fs::is_directory(kMusicBasePath, ec);
            if (!rootExists) {
                fs::create_directories(kMusicBasePath / L"Library", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"General", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"Phase2", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"Bosses", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"Dragons", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"LegendaryDragons", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"Undead", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"Vampires", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"Daedra", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"Dwarven", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"Falmer", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"Ghosts", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"Spriggans", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"Creatures", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"Animals", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"GiantsTrolls", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"CivilWar", ec);
                fs::create_directories(kMusicBasePath / L"Combat" / L"NPCs", ec);
                fs::create_directories(kMusicBasePath / L"UniqueBosses", ec);
                fs::create_directories(kMusicBasePath / L"World" / L"Towns", ec);
                fs::create_directories(kMusicBasePath / L"World" / L"Inns", ec);
                fs::create_directories(kMusicBasePath / L"World" / L"Exploration", ec);
            }
        }

        std::error_code ec;
        if (!fs::exists(kMusicBasePath, ec) || !fs::is_directory(kMusicBasePath, ec)) {
            std::lock_guard<std::mutex> lock(_mutex);
            _categoryFilePaths.swap(newPaths);
            UI::CategoryTracks.swap(newTracks);
            UI::Categories.swap(newCategories);
            return;
        }

        // Known default categories (UI)
        for (const auto& c : std::vector<std::string>{
            "General","Phase2","Bosses","Dragons","LegendaryDragons","Undead","Vampires","Daedra","Dwarven","Falmer","Ghosts","Spriggans","Creatures","Animals","GiantsTrolls","CivilWar","NPCs",
            "Inns","Cities","Shops","Dungeons","Towns","Exploration","Library"
        }) ensureCategory(c);

        // Scan root
        std::error_code itEc;
        fs::directory_iterator rootIt(kMusicBasePath, fs::directory_options::skip_permission_denied, itEc);
        for (; !itEc && rootIt != fs::directory_iterator(); rootIt.increment(itEc)) {
            const auto& entry = *rootIt;
            std::error_code ec2;
            if (!entry.is_directory(ec2) || ec2) continue;
            std::string name = PathToUtf8(entry.path().filename());

            if (ToLowerAscii(name) == "library") {
                scanFilesRecursive(entry.path(), "Library");
                continue;
            }

            if (ToLowerAscii(name) == "combat") {
                std::error_code it2ec;
                fs::directory_iterator it2(entry.path(), fs::directory_options::skip_permission_denied, it2ec);
                for (; !it2ec && it2 != fs::directory_iterator(); it2.increment(it2ec)) {
                    const auto& sub = *it2;
                    std::error_code ec3;
                    if (!sub.is_directory(ec3) || ec3) continue;
                    std::string cat = PathToUtf8(sub.path().filename());
                    scanFilesFlat(sub.path(), cat);
                    // Backward compat: also expose "GeneralBoss" name mapping
                    if (ToLowerAscii(cat) == "general") {
                        auto& v = newPaths["General"];
                        newPaths["GeneralBoss"] = v;
                        newTracks["GeneralBoss"] = v;
                        ensureCategory("GeneralBoss");
                    }
                }
                continue;
            }

            if (ToLowerAscii(name) == "uniquebosses") {
                std::error_code it2ec;
                fs::directory_iterator it2(entry.path(), fs::directory_options::skip_permission_denied, it2ec);
                for (; !it2ec && it2 != fs::directory_iterator(); it2.increment(it2ec)) {
                    const auto& bossDir = *it2;
                    std::error_code ec3;
                    if (!bossDir.is_directory(ec3) || ec3) continue;
                    std::string bossName = PathToUtf8(bossDir.path().filename());
                    std::string catKey = "UniqueBoss:" + bossName;
                    std::string phaseKey = "UniqueBossPhase2:" + bossName;
                    ensureCategory(catKey);
                    ensureCategory(phaseKey);

                    // root files = phase1
                    std::error_code it3ec;
                    fs::directory_iterator it3(bossDir.path(), fs::directory_options::skip_permission_denied, it3ec);
                    for (; !it3ec && it3 != fs::directory_iterator(); it3.increment(it3ec)) {
                        const auto& fe = *it3;
                        std::error_code ec4;
                        if (fe.is_regular_file(ec4) && !ec4 && IsSupportedAudioExtension(fe.path())) {
                            addRef(catKey, fe.path());
                        } else if (fe.is_directory(ec4) && !ec4) {
                            std::string subn = ToLowerAscii(PathToUtf8(fe.path().filename()));
                            if (subn == "phase2") {
                                scanFilesFlat(fe.path(), phaseKey);
                            }
                        }
                    }
                    auto& v = newPaths[catKey]; std::sort(v.begin(), v.end()); newTracks[catKey] = v;
                }
                continue;
            }

            if (ToLowerAscii(name) == "world" || ToLowerAscii(name) == "ambient") {
                std::error_code it2ec;
                fs::directory_iterator it2(entry.path(), fs::directory_options::skip_permission_denied, it2ec);
                for (; !it2ec && it2 != fs::directory_iterator(); it2.increment(it2ec)) {
                    const auto& sub = *it2;
                    std::error_code ec3;
                    if (!sub.is_directory(ec3) || ec3) continue;
                    std::string cat = PathToUtf8(sub.path().filename());
                    scanFilesFlat(sub.path(), cat);
                }
                continue;
            }

            // Legacy top-level category folder (e.g. Inns, Dragons, etc.)
            scanFilesFlat(entry.path(), name);
        }

        // Ensure maps exist for known categories
        for (auto& c : newCategories) {
            if (!newPaths.count(c)) { newPaths[c] = {}; newTracks[c] = {}; }
        }

        // Swap under lock
        std::lock_guard<std::mutex> lock(_mutex);
        _categoryFilePaths.swap(newPaths);
        UI::CategoryTracks.swap(newTracks);
        UI::Categories.swap(newCategories);
    }
    static bool IsTrackDisabled(const std::string& category, const std::string& ref) {
        // Support both ref-based keys and legacy filename keys
        std::string keyRef = category + "|" + ref;
        if (UI::DisabledTracks.count(keyRef) > 0) return true;
        std::string fileName = PathToUtf8(Utf8ToPath(ref).filename());
        std::string keyName = category + "|" + fileName;
        return UI::DisabledTracks.count(keyName) > 0;
    }

    void AudioEngine::PlayRandomFromCategory(std::string category, float fadeInSec) {
        PlayRandomFromCategories({category}, fadeInSec);
    }

    void AudioEngine::PlayRandomFromCategories(const std::vector<std::string>& categories, float fadeInSec) {
        if (_scenePaused.load()) return;

        std::string chosenPath;
        std::string chosenName;
        std::string usedCategory;

        {
            std::lock_guard<std::mutex> lock(_mutex);
            std::vector<std::string> enabled;

            auto appendCategoryRefs = [&](const std::string& cat, std::vector<std::string>& out) {
                auto it = _categoryFilePaths.find(cat);
                if (it != _categoryFilePaths.end()) {
                    for (const auto& p : it->second) {
                        if (!IsTrackDisabled(cat, p)) out.push_back(p);
                    }
                }
                if (cat == "Library") return;

                // Shared library tracks assigned to this category join its rotation.
                auto libIt = _categoryFilePaths.find("Library");
                if (libIt == _categoryFilePaths.end()) return;
                for (const auto& p : libIt->second) {
                    if (!UI::IsLibraryAssignedTo(p, cat)) continue;
                    if (IsTrackDisabled("Library", p)) continue;
                    if (IsTrackDisabled(cat, p)) continue;
                    if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
                }
            };

            for (const auto& cat : categories) {
                std::vector<std::string> catEnabled;
                appendCategoryRefs(cat, catEnabled);
                if (!catEnabled.empty()) {
                    enabled = std::move(catEnabled);
                    usedCategory = cat;
                    break;
                }
            }

            // Fallback to General/GeneralBoss only when caller asked for generic categories
            if (enabled.empty()) {
                for (const auto& fb : {std::string("General"), std::string("GeneralBoss")}) {
                    std::vector<std::string> fallbackEnabled;
                    appendCategoryRefs(fb, fallbackEnabled);
                    if (!fallbackEnabled.empty()) {
                        enabled = std::move(fallbackEnabled);
                        usedCategory = fb;
                        break;
                    }
                }
            }

            if (enabled.empty()) {
                // Nothing to play
            } else if (enabled.size() == 1 || !UI::Settings.randomizeTracks) {
                chosenPath = enabled.front();
            } else {
                static std::mt19937 rng(std::random_device{}());
                std::uniform_int_distribution<size_t> dist(0, enabled.size() - 1);
                for (int attempt = 0; attempt < 6; ++attempt) {
                    chosenPath = enabled[dist(rng)];
                    if (chosenPath != _lastPlayedTrack) break;
                }
            }
            if (!chosenPath.empty()) {
                chosenName = PathToUtf8(Utf8ToPath(chosenPath).filename());
            }
        }

        if (chosenPath.empty()) {
            Stop(UI::Settings.fadeDuration);
            return;
        }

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

    void AudioEngine::PlayRandomFromRefs(const std::vector<std::string>& refs, float fadeInSec, const std::string& contextName) {
        if (_scenePaused.load()) return;
        std::vector<std::string> valid;
        {
            std::lock_guard<std::mutex> lock(_mutex);
            for (const auto& r : refs) {
                std::string nr = NormalizeTrackRef(r);
                if (nr.empty()) continue;
                std::error_code ec;
                if (!fs::exists(ResolveTrackRef(nr), ec) || ec) continue;
                if (!contextName.empty()) {
                    if (UI::DisabledTracks.count(contextName + "|" + nr) > 0) continue;
                    if (UI::DisabledTracks.count(contextName + "|" + PathToUtf8(Utf8ToPath(nr).filename())) > 0) continue;
                }
                valid.push_back(nr);
            }
        }
        if (valid.empty()) return;

        std::string chosenPath;
        if (valid.size() == 1 || !UI::Settings.randomizeTracks) chosenPath = valid.front();
        else {
            static std::mt19937 rng(std::random_device{}());
            std::uniform_int_distribution<size_t> dist(0, valid.size() - 1);
            for (int i = 0; i < 6; ++i) { chosenPath = valid[dist(rng)]; if (chosenPath != _lastPlayedTrack) break; }
        }
        std::string chosenName = PathToUtf8(Utf8ToPath(chosenPath).filename());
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

    void AudioEngine::PlayFile(const std::string& pathOrRef, const std::string& displayName, float fadeInSec) {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_scenePaused.load()) {
            return;
        }
        _hasPending = false;
        _paused = false;
        _resumeRequested = false;
        std::string ref = NormalizeTrackRef(pathOrRef);
        if (_engine == nullptr || !PathExistsUtf8(ref)) {
            return;
        }

        StopImmediateInternal();

        _activeSound = new ma_sound();
        ma_uint32 flags = MA_SOUND_FLAG_STREAM; // Büyük müzik dosyalarını RAM'i şişirmeden stream eder
        ma_result res = InitSoundFromFilePath(_engine, ref, flags, _activeSound);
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
        _lastPlayedTrack = ref;
        _paused = false;
        _resumeRequested = false;
        UI::CurrentlyPlayingTrack = displayName;
    }

    void AudioEngine::Stop(float fadeOutSec) {
        std::lock_guard<std::mutex> lock(_mutex);
        _hasPending = false;
        _paused = false;
        _resumeRequested = false;
        // NOTE: do not clear _scenePaused here. A scene pause owns the playback
        // state; combat/ambient cleanup may call Stop() during a scene and must
        // not allow world music to restart behind the scene.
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
            if (p == trackName) return p;
            if (PathToUtf8(Utf8ToPath(p).filename()) == trackName) return p; // legacy display-name lookup
        }
        return "";
    }

    std::vector<std::string> AudioEngine::GetAllTrackRefs() const {
        std::lock_guard<std::mutex> lock(_mutex);
        std::vector<std::string> out;
        std::set<std::string> seen;
        for (const auto& [cat, vec] : _categoryFilePaths) {
            for (const auto& p : vec) {
                if (seen.insert(p).second) out.push_back(p);
            }
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    std::vector<std::string> AudioEngine::GetTrackRefsForCategory(const std::string& category) const {
        std::lock_guard<std::mutex> lock(_mutex);
        std::vector<std::string> out;
        auto it = _categoryFilePaths.find(category);
        if (it != _categoryFilePaths.end()) out = it->second;

        if (category != "Library") {
            auto libIt = _categoryFilePaths.find("Library");
            if (libIt != _categoryFilePaths.end()) {
                for (const auto& p : libIt->second) {
                    if (!UI::IsLibraryAssignedTo(p, category)) continue;
                    if (IsTrackDisabled("Library", p)) continue;
                    if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
                }
            }
        }
        return out;
    }

    bool AudioEngine::HasTracksForCategory(const std::string& category) const {
        std::lock_guard<std::mutex> lock(_mutex);
        auto it = _categoryFilePaths.find(category);
        if (it != _categoryFilePaths.end() && !it->second.empty()) return true;
        if (category == "Library") return false;

        auto libIt = _categoryFilePaths.find("Library");
        if (libIt == _categoryFilePaths.end()) return false;
        for (const auto& p : libIt->second) {
            if (UI::IsLibraryAssignedTo(p, category)) return true;
        }
        return false;
    }

    bool AudioEngine::HasEnabledTracksForCategory(const std::string& category) const {
        std::lock_guard<std::mutex> lock(_mutex);
        auto it = _categoryFilePaths.find(category);
        if (it != _categoryFilePaths.end()) {
            for (const auto& p : it->second) {
                if (!IsTrackDisabled(category, p)) return true;
            }
        }
        if (category == "Library") return false;

        auto libIt = _categoryFilePaths.find("Library");
        if (libIt == _categoryFilePaths.end()) return false;
        for (const auto& p : libIt->second) {
            if (!UI::IsLibraryAssignedTo(p, category)) continue;
            if (IsTrackDisabled("Library", p)) continue;
            if (IsTrackDisabled(category, p)) continue;
            return true;
        }
        return false;
    }

    void AudioEngine::StartSoundLocked(const std::string& pathOrRef, const std::string& displayName, float fadeInSec) {
        _activeSound = new ma_sound();
        ma_uint32 flags = MA_SOUND_FLAG_STREAM;
        std::string ref = NormalizeTrackRef(pathOrRef);
        ma_result res = InitSoundFromFilePath(_engine, ref, flags, _activeSound);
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
        _lastPlayedTrack = ref;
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

        if (_hasPending && !_scenePaused.load()) {
            std::string p = _pendingPath;
            std::string n = _pendingName;
            float f = _pendingFadeIn;
            _hasPending = false;
            if (_engine != nullptr) {
                StartSoundLocked(p, n, f);
            }
        } else {
            _hasPending = false;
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

            // Scene pause (e.g. OStim): the fade-out requested by SetScenePaused()
            // must still complete while the scene is active, otherwise town/world
            // music keeps playing at its current volume for the whole scene.
            if (_scenePaused.load()) {
                if (_isFadingOut && _activeSound != nullptr) {
                    float cur = _currentFadeVolume.load();
                    float step = _fadeStepPerTick.load();
                    cur -= step;
                    if (cur <= 0.001f) {
                        if (_paused) {
                            // Normal scene pause: stop but keep the sound/cursor so
                            // SetScenePaused(false) can resume it.
                            ma_sound_stop(_activeSound);
                            _currentFadeVolume = 0.0f;
                            _isFadingOut = false;
                        } else {
                            // Stop() was called during the scene: fully release it.
                            StopImmediateInternal();
                        }
                    } else {
                        _currentFadeVolume = cur;
                        ma_sound_set_volume(_activeSound, cur);
                    }
                }
                continue;
            }

            // Resume from pause fade. If a crossfade was requested while paused,
            // start the pending track instead of resuming the old one.
            if (_resumeRequested) {
                _resumeRequested = false;
                if (_hasPending) {
                    StopImmediateInternal();
                    if (!_isPlaying || _activeSound == nullptr) {
                        continue;
                    }
                } else {
                    _isFadingOut = false;
                    ma_sound_start(_activeSound);
                    _currentFadeVolume = 0.0f;
                    float ticks = (_pauseFadeSec * 1000.0f) / 25.0f;
                    _fadeStepPerTick = (UI::Settings.masterVolume / std::max(1.0f, ticks));
                }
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