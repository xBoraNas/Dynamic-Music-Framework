#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

#include <windows.h>
#include <RE/U/UI.h>

#include "AudioEngine.h"
#include "MenuUI.h"
#include "ConfigManager.h"

#include <filesystem>
#include <random>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <string_view>
#include <set>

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

    // Category folders are scanned from disk with mixed casing; resolve lookups
    // case-insensitively against the scanned category keys.
    static std::string FindCategoryKey(const std::unordered_map<std::string, std::vector<std::string>>& map, const std::string& category) {
        if (category.empty()) return {};
        auto it = map.find(category);
        if (it != map.end()) return it->first;
        const std::string lower = ToLowerAscii(category);
        for (const auto& kv : map) {
            if (ToLowerAscii(kv.first) == lower) return kv.first;
        }
        return {};
    }

    // Track refs contributed to a category by enabled modular presets.
    static const std::vector<std::string>* FindPresetAdditionsForCategory(const std::string& category) {
        if (category.empty()) return nullptr;
        const auto& additions = DynamicBossMusic::Config::GetPresetCategoryAdditions();
        auto it = additions.find(category);
        if (it != additions.end()) return &it->second;
        const std::string lower = ToLowerAscii(category);
        for (const auto& kv : additions) {
            if (ToLowerAscii(kv.first) == lower) return &kv.second;
        }
        return nullptr;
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
            // Preset authors commonly reference "Music/DynamicMusic/SharedLibrary/..."
            // while the runtime folder is Data/Music/DynamicMusic/Library.
            if (lower.rfind("sharedlibrary/", 0) == 0) {
                out = "Library/" + out.substr(14);
            } else if (lower == "sharedlibrary") {
                out = "Library";
            }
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

    static ma_result InitSoundFromFilePath(ma_engine* engine, const std::string& fullPathOrRef, ma_uint32 flags, ma_sound* sound, TrackFailureCooldown* cooldown) {
        fs::path p = AudioEngine::ResolveTrackRef(fullPathOrRef);
        p.make_preferred();
        const std::string ref = AudioEngine::NormalizeTrackRef(fullPathOrRef);
#ifdef _WIN32
        std::wstring wpath = p.wstring();
        ma_result result = ma_sound_init_from_file_w(engine, wpath.c_str(), flags, nullptr, nullptr, sound);
#else
        std::string u8 = PathToUtf8(p);
        ma_result result = ma_sound_init_from_file(engine, u8.c_str(), flags, nullptr, nullptr, sound);
#endif
        if (result != MA_SUCCESS) {
            const bool shouldLog = (cooldown == nullptr || ref.empty()) ? true : cooldown->RecordFailure(ref);
            if (shouldLog) {
                SKSE::log::error("[DMF Audio] Failed to load '{}' (resolved path '{}'): ma_result={} ({})",
                    fullPathOrRef, PathToUtf8(p), static_cast<int>(result), ma_result_description(result));
            }
        }
        return result;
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
        _trackCooldown.ClearAll();

        // Build locals outside lock
        std::unordered_map<std::string, std::vector<std::string>> newPaths; // category -> relative refs
        std::unordered_map<std::string, std::vector<std::string>> newTracks; // category -> display names (refs)
        std::vector<std::string> newCategories = UI::Categories;

        auto ensureCategory = [&](const std::string& name) {
            if (std::find(newCategories.begin(), newCategories.end(), name) == newCategories.end()) {
                newCategories.push_back(name);
            }
        };

        auto canonicalCategory = [&](const std::string& raw) {
            std::string lower = ToLowerAscii(raw);
            for (const auto& c : newCategories) {
                if (ToLowerAscii(c) == lower) return c;
            }
            return raw;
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

        // MO2 VFS-safe: relative paths, no canonicalization. Create any missing
        // default folders on every scan without touching existing files/folders.
        {
            static constexpr const wchar_t* kDefaultFolders[] = {
                L"Library",
                L"Combat\\General",
                L"Combat\\Phase2",
                L"Combat\\Bosses",
                L"Combat\\Dragons",
                L"Combat\\LegendaryDragons",
                L"Combat\\Undead",
                L"Combat\\Vampires",
                L"Combat\\Daedra",
                L"Combat\\Dwarven",
                L"Combat\\Falmer",
                L"Combat\\Ghosts",
                L"Combat\\Spriggans",
                L"Combat\\Creatures",
                L"Combat\\Animals",
                L"Combat\\Giants",
                L"Combat\\Trolls",
                L"Combat\\Werewolves",
                L"Combat\\GiantsTrolls",
                L"Combat\\CivilWar",
                L"Combat\\CivilWarFinale",
                L"Combat\\NPCs",
                L"UniqueBosses",
                L"World\\Towns",
                L"World\\Inns",
                L"World\\Exploration",
            };
            std::error_code ec;
            for (const auto* rel : kDefaultFolders) {
                fs::create_directories(kMusicBasePath / rel, ec);
                ec.clear();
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
            "General","Phase2","Bosses","Dragons","LegendaryDragons","Undead","Vampires","Daedra","Dwarven","Falmer","Ghosts","Spriggans","Creatures","Animals",
            "Giants","Trolls","Werewolves","CivilWar","CivilWarFinale","NPCs",
            // Legacy compat
            "GiantsTrolls",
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
                    std::string cat = canonicalCategory(PathToUtf8(sub.path().filename()));
                    scanFilesFlat(sub.path(), cat);

                    // Per-category Boss subfolder: Combat/<Cat>/Boss/
                    std::error_code bossEc;
                    fs::path bossDir = sub.path() / L"Boss";
                    if (fs::exists(bossDir, bossEc) && fs::is_directory(bossDir, bossEc)) {
                        scanFilesFlat(bossDir, cat + "::Boss");
                    } else {
                        // case-insensitive search for "Boss"
                        std::error_code it3ec;
                        fs::directory_iterator it3(sub.path(), fs::directory_options::skip_permission_denied, it3ec);
                        for (; !it3ec && it3 != fs::directory_iterator(); it3.increment(it3ec)) {
                            const auto& sub2 = *it3;
                            std::error_code ec4;
                            if (!sub2.is_directory(ec4) || ec4) continue;
                            std::string subn = ToLowerAscii(PathToUtf8(sub2.path().filename()));
                            if (subn == "boss") {
                                scanFilesFlat(sub2.path(), cat + "::Boss");
                                break;
                            }
                        }
                    }

                    // Backward compat: also expose "GeneralBoss" name mapping
                    if (ToLowerAscii(cat) == "general") {
                        if (newPaths.find("GeneralBoss") == newPaths.end()) {
                            auto& v = newPaths["General"];
                            newPaths["GeneralBoss"] = v;
                            newTracks["GeneralBoss"] = v;
                        }
                        ensureCategory("GeneralBoss");
                    }
                    // Backward compat: GiantsTrolls folder also feeds Giants/Trolls when split folders missing.
                    if (ToLowerAscii(cat) == "giantstrolls") {
                        // keep as-is; resolution will fallback.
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
                    std::string cat = canonicalCategory(PathToUtf8(sub.path().filename()));
                    scanFilesFlat(sub.path(), cat);
                }
                continue;
            }

            // Legacy top-level category folder (e.g. Inns, Dragons, etc.)
            scanFilesFlat(entry.path(), canonicalCategory(name));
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
    static bool IsTrackDisabledImpl(const std::string& category, const std::string& ref) {
        // Support both ref-based keys and legacy filename keys
        if (category.empty() || ref.empty()) return false;
        std::string keyRef = category + "|" + ref;
        if (UI::DisabledTracks.count(keyRef) > 0) return true;
        std::string fileName = PathToUtf8(Utf8ToPath(ref).filename());
        if (fileName.empty() || fileName == ref) return false;
        std::string keyName = category + "|" + fileName;
        return UI::DisabledTracks.count(keyName) > 0;
    }

    static bool IsTrackDisabled(const std::string& category, const std::string& ref) {
        return IsTrackDisabledImpl(category, ref);
    }

    bool AudioEngine::IsTrackDisabled(const std::string& category, const std::string& ref) {
        return IsTrackDisabledImpl(category, ref);
    }

    static bool IsPresetAddedTrackDisabled(const std::string& category, const std::string& ref) {
        return IsTrackDisabledImpl(category, ref) || IsTrackDisabledImpl("Library", ref);
    }

    bool AudioEngine::IsRefDisabledForContext(const std::string& context, const std::string& ref) {
        if (ref.empty()) return false;
        if (!context.empty() && IsTrackDisabledImpl(context, ref)) return true;
        if (!context.empty() && ToLowerAscii(context) == "library") return false;
        if (IsTrackDisabledImpl("Library", ref)) return true;
        return false;
    }

    static float EffectiveVolumeFor(bool isAmbient) {
        float master = UI::Settings.masterVolume;
        float mult = isAmbient ? UI::Settings.ambientVolume : UI::Settings.combatVolume;
        return std::clamp(master * mult, 0.0f, 1.0f);
    }

    static bool IsAmbientCategoryName(const std::string& cat) {
        return cat == "Inns" || cat == "Cities" || cat == "Shops" || cat == "Dungeons" || cat == "Towns" || cat == "Exploration";
    }

    // Caller must hold _mutex. Draws from a per-pool shuffle bag so tracks play
    // in random order without repeats or immediately repeating the last track.
    std::string AudioEngine::PickTrackLocked(const std::string& bagKey, const std::vector<std::string>& candidates) {
        if (candidates.empty()) return {};
        if (candidates.size() == 1 || !UI::Settings.randomizeTracks) {
            _shuffleBags.erase(bagKey);
            return candidates.front();
        }

        auto& bag = _shuffleBags[bagKey];
        // Discard refs that are no longer enabled/available in this pool.
        bag.erase(std::remove_if(bag.begin(), bag.end(), [&](const std::string& ref) {
            return std::find(candidates.begin(), candidates.end(), ref) == candidates.end();
        }), bag.end());

        // Never allow the most recently played track to be drawn next while
        // another candidate exists (covers pool changes mid-cycle too).
        auto dropLastPlayed = [&]() {
            if (bag.size() > 1 && !_lastPlayedTrack.empty()) {
                auto it = std::remove(bag.begin(), bag.end(), _lastPlayedTrack);
                if (it != bag.end()) bag.erase(it, bag.end());
            }
        };

        dropLastPlayed();
        if (bag.empty()) {
            bag = candidates;
            dropLastPlayed();
            if (bag.empty()) bag = candidates;
            static std::mt19937 rng(std::random_device{}());
            std::shuffle(bag.begin(), bag.end(), rng);
        }

        std::string chosen = bag.back();
        bag.pop_back();
        return chosen;
    }

    void AudioEngine::PlayRandomFromCategory(std::string category, float fadeInSec, bool isAmbient) {
        PlayRandomFromCategories({category}, fadeInSec, isAmbient);
    }

    void AudioEngine::PlayRandomFromCategories(const std::vector<std::string>& categories, float fadeInSec, bool isAmbient) {
        if (_scenePaused.load()) return;

        std::string chosenPath;
        std::string chosenName;
        std::string usedCategory;

        {
            std::lock_guard<std::mutex> lock(_mutex);
            std::vector<std::string> enabled;
            bool foundEnabledCategory = false;

            auto appendCategoryRefs = [&](const std::string& cat, std::vector<std::string>& out) -> std::string {
                std::string catKey = FindCategoryKey(_categoryFilePaths, cat);
                if (!catKey.empty()) {
                    auto it = _categoryFilePaths.find(catKey);
                    for (const auto& p : it->second) {
                        if (!IsTrackDisabled(catKey, p)) out.push_back(p);
                    }
                }
                if (ToLowerAscii(cat) == "library") return catKey;

                // Shared library tracks assigned to this category join its rotation.
                auto libIt = _categoryFilePaths.find("Library");
                if (libIt != _categoryFilePaths.end()) {
                    for (const auto& p : libIt->second) {
                        if (!UI::IsLibraryAssignedTo(p, catKey)) continue;
                        if (IsTrackDisabled("Library", p)) continue;
                        if (!catKey.empty() && IsTrackDisabled(catKey, p)) continue;
                        if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
                    }
                }
                // Enabled preset categoryAdditions join the rotation too.
                if (const auto* added = FindPresetAdditionsForCategory(catKey.empty() ? cat : catKey)) {
                    std::string addKey = catKey.empty() ? cat : catKey;
                    for (const auto& p : *added) {
                        if (IsPresetAddedTrackDisabled(addKey, p)) continue;
                        if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
                    }
                }
                return catKey;
            };

            auto selectCategoryPool = [&](const std::string& cat) -> bool {
                std::vector<std::string> catEnabled;
                std::string catKey = appendCategoryRefs(cat, catEnabled);
                if (catEnabled.empty()) return false;
                enabled = std::move(catEnabled);
                usedCategory = catKey.empty() ? cat : catKey;
                return true;
            };

            for (const auto& cat : categories) {
                if (selectCategoryPool(cat)) {
                    foundEnabledCategory = true;
                    break;
                }
            }

            // Fallback to General/GeneralBoss only when caller asked for generic categories
            if (!foundEnabledCategory) {
                for (const auto& fb : {std::string("General"), std::string("GeneralBoss")}) {
                    if (selectCategoryPool(fb)) {
                        foundEnabledCategory = true;
                        break;
                    }
                }
            }

            if (foundEnabledCategory) {
                // Skip tracks that recently failed to load so another working
                // track in the same pool can play. Do not fall back to another
                // category just because every track here is cooling down.
                enabled.erase(std::remove_if(enabled.begin(), enabled.end(), [&](const std::string& ref) {
                    return _trackCooldown.IsActive(ref);
                }), enabled.end());
                if (!enabled.empty()) {
                    chosenPath = PickTrackLocked((isAmbient ? "ambient:" : "combat:") + usedCategory, enabled);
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

        // Decide looping: ambient playlists with >1 track should NOT loop so we can advance.
        bool loop = true;
        {
            std::lock_guard<std::mutex> lock(_mutex);
            size_t enabledCount = 0;
            std::string usedKey = FindCategoryKey(_categoryFilePaths, usedCategory);
            if (usedKey.empty()) usedKey = usedCategory;
            auto it = _categoryFilePaths.find(usedKey);
            if (it != _categoryFilePaths.end()) {
                for (const auto& p : it->second) {
                    if (!IsTrackDisabled(usedKey, p) && !_trackCooldown.IsActive(p)) ++enabledCount;
                }
            }
            auto libIt = _categoryFilePaths.find("Library");
            if (libIt != _categoryFilePaths.end()) {
                for (const auto& p : libIt->second) {
                    if (UI::IsLibraryAssignedTo(p, usedKey) && !IsTrackDisabled("Library", p) && !IsTrackDisabled(usedKey, p) &&
                        !_trackCooldown.IsActive(p)) {
                        // avoid double count if also in category list (rare)
                        if (it == _categoryFilePaths.end() || std::find(it->second.begin(), it->second.end(), p) == it->second.end()) ++enabledCount;
                    }
                }
            }
            if (const auto* added = FindPresetAdditionsForCategory(usedKey)) {
                for (const auto& p : *added) {
                    if (IsPresetAddedTrackDisabled(usedKey, p) || _trackCooldown.IsActive(p)) continue;
                    if (it == _categoryFilePaths.end() || std::find(it->second.begin(), it->second.end(), p) == it->second.end()) ++enabledCount;
                }
            }
            if (isAmbient && enabledCount > 1) loop = false;

            if (_isPlaying && _activeSound != nullptr) {
                const bool combatToCombat = !isAmbient && !_currentIsAmbient;
                const float crossfadeSec = std::clamp(
                    combatToCombat ? UI::Settings.combatTransitionFadeSeconds : UI::Settings.combatAmbientFadeDuration,
                    0.0f, 10.0f);
                _pendingPath = chosenPath;
                _pendingName = chosenName;
                _pendingFadeIn = combatToCombat ? crossfadeSec : fadeInSec;
                _pendingIsAmbient = isAmbient;
                _pendingCategory = usedCategory;
                _pendingLoop = loop;
                _pendingStartFrame = 0;
                _hasPending = true;
                _isFadingOut = true;
                float ticks = (crossfadeSec * 1000.0f) / 25.0f;
                _fadeStepPerTick = std::max(0.005f, _currentFadeVolume.load() / std::max(1.0f, ticks));
                return;
            }
        }

        PlayFile(chosenPath, chosenName, fadeInSec, isAmbient, usedCategory, loop, 0);
    }

    void AudioEngine::PlayRandomFromRefs(const std::vector<std::string>& refs, float fadeInSec, const std::string& contextName, bool isAmbient) {
        if (_scenePaused.load()) return;
        std::vector<std::string> valid;
        {
            std::lock_guard<std::mutex> lock(_mutex);
            for (const auto& r : refs) {
                std::string nr = NormalizeTrackRef(r);
                if (nr.empty()) continue;
                std::error_code ec;
                if (!fs::exists(ResolveTrackRef(nr), ec) || ec) continue;
                if (_trackCooldown.IsActive(nr)) continue;
                if (IsRefDisabledForContext(contextName, nr)) continue;
                valid.push_back(nr);
            }
        }
        if (valid.empty()) return;

        std::string chosenPath;
        {
            std::lock_guard<std::mutex> lock(_mutex);
            chosenPath = PickTrackLocked("refs:" + contextName, valid);
        }
        std::string chosenName = PathToUtf8(Utf8ToPath(chosenPath).filename());
        bool loop = !(isAmbient && valid.size() > 1);
        {
            std::lock_guard<std::mutex> lock(_mutex);
            if (_isPlaying && _activeSound != nullptr) {
                const bool combatToCombat = !isAmbient && !_currentIsAmbient;
                const float crossfadeSec = std::clamp(
                    combatToCombat ? UI::Settings.combatTransitionFadeSeconds : UI::Settings.combatAmbientFadeDuration,
                    0.0f, 10.0f);
                _pendingPath = chosenPath;
                _pendingName = chosenName;
                _pendingFadeIn = combatToCombat ? crossfadeSec : fadeInSec;
                _pendingIsAmbient = isAmbient;
                _pendingCategory = contextName;
                _pendingLoop = loop;
                _pendingStartFrame = 0;
                _hasPending = true;
                _isFadingOut = true;
                float ticks = (crossfadeSec * 1000.0f) / 25.0f;
                _fadeStepPerTick = std::max(0.005f, _currentFadeVolume.load() / std::max(1.0f, ticks));
                return;
            }
        }
        PlayFile(chosenPath, chosenName, fadeInSec, isAmbient, contextName, loop, 0);
    }

    void AudioEngine::PlayFile(const std::string& pathOrRef, const std::string& displayName, float fadeInSec, bool isAmbient, const std::string& categoryContext, bool loop, std::uint64_t startFrame) {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_scenePaused.load()) {
            return;
        }
        _hasPending = false;
        _paused = false;
        _resumeRequested = false;
        std::string ref = NormalizeTrackRef(pathOrRef);
        if (_engine == nullptr) {
            return;
        }
        if (ref.empty() || !PathExistsUtf8(ref)) {
            const bool shouldLog = (ref.empty() || _trackCooldown.RecordFailure(ref));
            if (shouldLog) {
                fs::path resolved = ResolveTrackRef(ref);
                resolved.make_preferred();
                SKSE::log::error("[DMF Audio] Failed to load '{}' (resolved path '{}'): file not found or inaccessible",
                    pathOrRef, PathToUtf8(resolved));
            }
            return;
        }

        StopImmediateInternal();

        _activeSound = new ma_sound();
        ma_uint32 flags = MA_SOUND_FLAG_STREAM;
        ma_result res = InitSoundFromFilePath(_engine, ref, flags, _activeSound, &_trackCooldown);
        if (res != MA_SUCCESS) {
            delete _activeSound;
            _activeSound = nullptr;
            return;
        }

        ma_sound_set_looping(_activeSound, loop ? MA_TRUE : MA_FALSE);
        if (startFrame > 0) {
            ma_sound_seek_to_pcm_frame(_activeSound, startFrame);
        }

        _currentIsAmbient = isAmbient;
        _currentCategoryContext = categoryContext;
        _targetVolume = EffectiveVolumeFor(_currentIsAmbient);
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

    void AudioEngine::StopImmediateForLoad() {
        std::lock_guard<std::mutex> lock(_mutex);
        _hasPending = false;
        _pendingPath.clear();
        _pendingName.clear();
        _pendingCategory.clear();
        _pendingStartFrame = 0;
        _pendingIsAmbient = false;
        _pendingLoop = true;
        _paused = false;
        _resumeRequested = false;
        _focusPaused = false;
        _focusRegainedEvent.store(false, std::memory_order_release);
        _scenePaused.store(false, std::memory_order_release);
        _isDialogueOpen.store(false, std::memory_order_release);
        _dialogueDucked = false;
        _hasAmbientResume = false;
        _ambientResumeRef.clear();
        _ambientResumeCategory.clear();
        _ambientResumeFrame = 0;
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
        _currentCategoryContext.clear();
        _currentIsAmbient = false;
        UI::CurrentlyPlayingTrack = "None";
    }

    void AudioEngine::SnapshotAmbientResume(const std::string& category) {
        std::lock_guard<std::mutex> lock(_mutex);
        if (!_isPlaying || _activeSound == nullptr) return;
        if (!_currentIsAmbient) return;
        // Only snapshot if this is the ambient category we care about (or any ambient).
        if (!category.empty() && _currentCategoryContext != category) return;

        ma_uint64 cursor = 0;
        if (ma_sound_get_cursor_in_pcm_frames(_activeSound, &cursor) != MA_SUCCESS) {
            cursor = 0;
        }
        _ambientResumeRef = _lastPlayedTrack;
        _ambientResumeCategory = _currentCategoryContext;
        _ambientResumeFrame = cursor;
        _hasAmbientResume = !_ambientResumeRef.empty() && !_ambientResumeCategory.empty();
    }

    bool AudioEngine::TryResumeAmbient(const std::string& category, float fadeInSec) {
        std::string ref;
        std::string cat;
        std::uint64_t frame = 0;
        {
            std::lock_guard<std::mutex> lock(_mutex);
            // Already playing/resuming an ambient track for this category: do
            // not restart it or fall back to a fresh random track.
            if (!_isFadingOut && _activeSound != nullptr && _isPlaying &&
                _currentIsAmbient && !_currentCategoryContext.empty() &&
                (category.empty() || _currentCategoryContext == category)) {
                return true;
            }
            if (_hasPending && _pendingIsAmbient &&
                (category.empty() || _pendingCategory == category)) {
                return true;
            }
            if (!_hasAmbientResume) return false;
            if (!category.empty() && _ambientResumeCategory != category) return false;
            ref = _ambientResumeRef;
            cat = _ambientResumeCategory;
            frame = _ambientResumeFrame;
            if (ref.empty() || cat.empty()) {
                _hasAmbientResume = false;
                _ambientResumeRef.clear();
                _ambientResumeCategory.clear();
                _ambientResumeFrame = 0;
                return false;
            }
        }

        const std::string refKey = NormalizeTrackRef(ref);
        if (_trackCooldown.IsActive(refKey)) {
            ClearAmbientResume();
            return false;
        }
        std::error_code ec;
        if (!fs::exists(ResolveTrackRef(ref), ec) || ec) {
            ClearAmbientResume();
            return false;
        }

        std::string name = PathToUtf8(Utf8ToPath(ref).filename());
        // Determine looping based on enabled track count for category.
        bool loop = true;
        {
            std::lock_guard<std::mutex> lock(_mutex);
            size_t enabledCount = 0;
            auto it = _categoryFilePaths.find(cat);
            if (it != _categoryFilePaths.end()) {
                for (const auto& p : it->second) if (!IsTrackDisabled(cat, p)) ++enabledCount;
            }
            auto libIt = _categoryFilePaths.find("Library");
            if (libIt != _categoryFilePaths.end()) {
                for (const auto& p : libIt->second) {
                    if (UI::IsLibraryAssignedTo(p, cat) && !IsTrackDisabled("Library", p) && !IsTrackDisabled(cat, p)) {
                        if (it == _categoryFilePaths.end() || std::find(it->second.begin(), it->second.end(), p) == it->second.end()) ++enabledCount;
                    }
                }
            }
            if (const auto* added = FindPresetAdditionsForCategory(cat)) {
                for (const auto& p : *added) {
                    if (IsPresetAddedTrackDisabled(cat, p)) continue;
                    if (it == _categoryFilePaths.end() || std::find(it->second.begin(), it->second.end(), p) == it->second.end()) ++enabledCount;
                }
            }
            if (enabledCount > 1) loop = false;
        }

        // Consume the snapshot once it is successfully handed to playback so
        // stale resume state cannot resurrect an old track later.
        auto consumeSnapshot = [&]() {
            if (_ambientResumeRef == ref && _ambientResumeCategory == cat) {
                _hasAmbientResume = false;
                _ambientResumeRef.clear();
                _ambientResumeCategory.clear();
                _ambientResumeFrame = 0;
            }
        };

        // If something is already playing (shouldn't be), crossfade via normal path.
        {
            std::lock_guard<std::mutex> lock(_mutex);
            if (_isPlaying && _activeSound != nullptr) {
                consumeSnapshot();
                _pendingPath = ref;
                _pendingName = name;
                _pendingFadeIn = fadeInSec;
                _pendingIsAmbient = true;
                _pendingCategory = cat;
                _pendingLoop = loop;
                _pendingStartFrame = frame;
                _hasPending = true;
                _isFadingOut = true;
                float ticks = (UI::Settings.combatAmbientFadeDuration * 1000.0f) / 25.0f;
                _fadeStepPerTick = std::max(0.005f, _currentFadeVolume.load() / std::max(1.0f, ticks));
                return true;
            }
            consumeSnapshot();
        }

        PlayFile(ref, name, fadeInSec, true, cat, loop, frame);
        return true;
    }

    void AudioEngine::ClearAmbientResume() {
        std::lock_guard<std::mutex> lock(_mutex);
        _hasAmbientResume = false;
        _ambientResumeRef.clear();
        _ambientResumeCategory.clear();
        _ambientResumeFrame = 0;
    }

    void AudioEngine::OnAmbientCategoryChanged(const std::string& newCategory) {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_hasAmbientResume && !_ambientResumeCategory.empty() && _ambientResumeCategory != newCategory) {
            _hasAmbientResume = false;
            _ambientResumeRef.clear();
            _ambientResumeCategory.clear();
            _ambientResumeFrame = 0;
        }
    }

    void AudioEngine::SetMasterVolume(float volume) {
        UI::Settings.masterVolume = std::clamp(volume, 0.0f, 1.0f);
        std::lock_guard<std::mutex> lock(_mutex);
        _targetVolume = EffectiveVolumeFor(_currentIsAmbient);
        if (_activeSound != nullptr && !_isFadingOut) {
            _currentFadeVolume = _targetVolume.load();
            ma_sound_set_volume(_activeSound, _currentFadeVolume.load());
        }
    }

    void AudioEngine::SetMasterVolume(float volume, float combatVolume, float ambientVolume) {
        UI::Settings.masterVolume = std::clamp(volume, 0.0f, 1.0f);
        UI::Settings.combatVolume = std::clamp(combatVolume, 0.0f, 1.0f);
        UI::Settings.ambientVolume = std::clamp(ambientVolume, 0.0f, 1.0f);
        std::lock_guard<std::mutex> lock(_mutex);
        _targetVolume = EffectiveVolumeFor(_currentIsAmbient);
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
            // Do not turn an in-progress Stop() fade-out into a pause; that
            // would retain the sound and leave _isPlaying stuck true.
            if (_isFadingOut.load() && !_hasPending) return;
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

    bool AudioEngine::ConsumeFocusRegainedEvent() {
        return _focusRegainedEvent.exchange(false, std::memory_order_acq_rel);
    }

    std::string AudioEngine::GetCurrentTrackName() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _currentTrackName;
    }

    std::string AudioEngine::GetCurrentCategory() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _currentCategoryContext;
    }

    std::string AudioEngine::GetCurrentTrackRef() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _lastPlayedTrack;
    }

    std::string AudioEngine::GetPendingTrackRef() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _hasPending ? _pendingPath : std::string{};
    }

    std::string AudioEngine::GetPendingCategory() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _hasPending ? _pendingCategory : std::string{};
    }

    bool AudioEngine::HasPendingAmbientTrack() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _hasPending && _pendingIsAmbient;
    }

    bool AudioEngine::HasPendingTrack() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _hasPending;
    }

    void AudioEngine::ClearPendingTrack() {
        std::lock_guard<std::mutex> lock(_mutex);
        _hasPending = false;
        _pendingPath.clear();
        _pendingName.clear();
        _pendingCategory.clear();
        _pendingStartFrame = 0;
        _pendingIsAmbient = false;
        _pendingLoop = true;
    }

    void AudioEngine::CancelPendingCrossfadeKeepCurrent() {
        std::lock_guard<std::mutex> lock(_mutex);
        if (!_hasPending) return;
        _hasPending = false;
        _pendingPath.clear();
        _pendingName.clear();
        _pendingCategory.clear();
        _pendingStartFrame = 0;
        _pendingIsAmbient = false;
        _pendingLoop = true;
        // If we were fading out only to start the pending track, keep current playing.
        if (_isFadingOut.load() && _activeSound != nullptr && _isPlaying && !_paused && !_scenePaused.load()) {
            _isFadingOut = false;
            _currentFadeVolume = _targetVolume.load();
            ma_sound_set_volume(_activeSound, _currentFadeVolume.load());
        }
    }

    bool AudioEngine::IsCurrentAmbient() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _currentIsAmbient;
    }

    PlaybackSnapshot AudioEngine::GetPlaybackState() const {
        std::lock_guard<std::mutex> lock(_mutex);
        PlaybackSnapshot snapshot;
        snapshot.trackName = _currentTrackName;
        snapshot.trackRef = _lastPlayedTrack;
        snapshot.category = _currentCategoryContext;
        snapshot.isAmbient = _currentIsAmbient;
        snapshot.isPlaying = _isPlaying.load();
        snapshot.isPaused = _paused;
        snapshot.isFocusPaused = _focusPaused;
        snapshot.isScenePaused = _scenePaused.load();
        snapshot.isFadingOut = _isFadingOut.load();
        snapshot.isDialogueOpen = _isDialogueOpen.load();
        snapshot.isStopping = snapshot.isPlaying && snapshot.isFadingOut &&
            !snapshot.isPaused && !_hasPending;
        const float volume = _currentFadeVolume.load();
        snapshot.isAudible = snapshot.isPlaying &&
            !snapshot.isPaused &&
            !snapshot.isFocusPaused &&
            !snapshot.isScenePaused &&
            !snapshot.isFadingOut &&
            !snapshot.isStopping &&
            volume > 0.001f;
        return snapshot;
    }

    bool AudioEngine::HasCombatPlayback() const {
        std::lock_guard<std::mutex> lock(_mutex);
        const bool activeCombat = _isPlaying.load() && _activeSound != nullptr && !_currentIsAmbient;
        const bool pendingCombat = _hasPending && !_pendingIsAmbient;
        return activeCombat || pendingCombat;
    }

    std::string AudioEngine::GetTrackFullPath(const std::string& category, const std::string& trackName) const {
        std::lock_guard<std::mutex> lock(_mutex);
        std::string key = FindCategoryKey(_categoryFilePaths, category);
        auto it = _categoryFilePaths.find(key);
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
            (void)cat;
            for (const auto& p : vec) {
                if (seen.insert(p).second) out.push_back(p);
            }
        }
        for (const auto& [cat, vec] : DynamicBossMusic::Config::GetPresetCategoryAdditions()) {
            (void)cat;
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
        std::string key = FindCategoryKey(_categoryFilePaths, category);
        if (key.empty()) key = category;
        auto it = _categoryFilePaths.find(key);
        if (it != _categoryFilePaths.end()) out = it->second;

        if (ToLowerAscii(key) != "library") {
            auto libIt = _categoryFilePaths.find("Library");
            if (libIt != _categoryFilePaths.end()) {
                for (const auto& p : libIt->second) {
                    if (!UI::IsLibraryAssignedTo(p, key)) continue;
                    if (IsTrackDisabled("Library", p)) continue;
                    if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
                }
            }
            if (const auto* added = FindPresetAdditionsForCategory(key)) {
                for (const auto& p : *added) {
                    if (IsPresetAddedTrackDisabled(key, p)) continue;
                    if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
                }
            }
        }
        return out;
    }

    std::vector<std::string> AudioEngine::GetEnabledTrackRefsForCategory(const std::string& category) const {
        std::vector<std::string> out;
        if (category.empty() || ToLowerAscii(category) == "library") return out;

        std::lock_guard<std::mutex> lock(_mutex);
        std::string key = FindCategoryKey(_categoryFilePaths, category);
        if (key.empty()) key = category;
        auto it = _categoryFilePaths.find(key);
        if (it != _categoryFilePaths.end()) {
            for (const auto& p : it->second) {
                if (!IsTrackDisabled(key, p)) out.push_back(p);
            }
        }

        // Shared library tracks assigned to this category join its rotation.
        auto libIt = _categoryFilePaths.find("Library");
        if (libIt != _categoryFilePaths.end()) {
            for (const auto& p : libIt->second) {
                if (!UI::IsLibraryAssignedTo(p, key)) continue;
                if (IsTrackDisabled("Library", p)) continue;
                if (IsTrackDisabled(key, p)) continue;
                if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
            }
        }
        // Enabled preset categoryAdditions join the rotation too.
        if (const auto* added = FindPresetAdditionsForCategory(key)) {
            for (const auto& p : *added) {
                if (IsPresetAddedTrackDisabled(key, p)) continue;
                if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
            }
        }
        return out;
    }

    bool AudioEngine::IsTrackInEnabledCategoryPool(const std::string& trackRef, const std::string& category) const {
        const std::string nr = NormalizeTrackRef(trackRef);
        if (nr.empty() || category.empty()) return false;

        std::lock_guard<std::mutex> lock(_mutex);
        std::string key = FindCategoryKey(_categoryFilePaths, category);
        if (key.empty()) key = category;

        auto it = _categoryFilePaths.find(key);
        if (it != _categoryFilePaths.end()) {
            for (const auto& p : it->second) {
                if (p == nr && !IsTrackDisabled(key, p)) return true;
            }
        }
        if (const auto* added = FindPresetAdditionsForCategory(key)) {
            for (const auto& p : *added) {
                if (p == nr && !IsPresetAddedTrackDisabled(key, p)) return true;
            }
        }
        if (ToLowerAscii(key) == "library") return false;

        // A shared Library track belongs to a category only while assigned to it
        // and enabled in both the Library and the destination category.
        auto libIt = _categoryFilePaths.find("Library");
        if (libIt == _categoryFilePaths.end()) return false;
        for (const auto& p : libIt->second) {
            if (p != nr) continue;
            if (!UI::IsLibraryAssignedTo(p, key)) continue;
            if (IsTrackDisabled("Library", p)) continue;
            if (IsTrackDisabled(key, p)) continue;
            return true;
        }
        return false;
    }

    void AudioEngine::PruneAmbientResumeForAssignments() {
        std::string ref;
        std::string cat;
        {
            std::lock_guard<std::mutex> lock(_mutex);
            if (!_hasAmbientResume) return;
            ref = _ambientResumeRef;
            cat = _ambientResumeCategory;
        }

        const std::string nr = NormalizeTrackRef(ref);
        bool valid = !nr.empty() && !cat.empty() && IsTrackInEnabledCategoryPool(nr, cat);
        if (valid) {
            std::error_code ec;
            valid = fs::exists(ResolveTrackRef(nr), ec) && !ec;
        }
        if (valid) return;

        std::lock_guard<std::mutex> lock(_mutex);
        if (_hasAmbientResume && _ambientResumeRef == ref && _ambientResumeCategory == cat) {
            _hasAmbientResume = false;
            _ambientResumeRef.clear();
            _ambientResumeCategory.clear();
            _ambientResumeFrame = 0;
        }
    }

    bool AudioEngine::HasTracksForCategory(const std::string& category) const {
        std::lock_guard<std::mutex> lock(_mutex);
        std::string key = FindCategoryKey(_categoryFilePaths, category);
        if (key.empty()) key = category;
        auto it = _categoryFilePaths.find(key);
        if (it != _categoryFilePaths.end() && !it->second.empty()) return true;
        if (const auto* added = FindPresetAdditionsForCategory(key)) {
            if (!added->empty()) return true;
        }
        if (ToLowerAscii(key) == "library") return false;

        auto libIt = _categoryFilePaths.find("Library");
        if (libIt == _categoryFilePaths.end()) return false;
        for (const auto& p : libIt->second) {
            if (UI::IsLibraryAssignedTo(p, key)) return true;
        }
        return false;
    }

    bool AudioEngine::HasEnabledTracksForCategory(const std::string& category) const {
        std::lock_guard<std::mutex> lock(_mutex);
        std::string key = FindCategoryKey(_categoryFilePaths, category);
        if (key.empty()) key = category;
        auto it = _categoryFilePaths.find(key);
        if (it != _categoryFilePaths.end()) {
            for (const auto& p : it->second) {
                if (!IsTrackDisabled(key, p)) return true;
            }
        }
        if (const auto* added = FindPresetAdditionsForCategory(key)) {
            for (const auto& p : *added) {
                if (!IsPresetAddedTrackDisabled(key, p)) return true;
            }
        }
        if (ToLowerAscii(key) == "library") return false;

        auto libIt = _categoryFilePaths.find("Library");
        if (libIt == _categoryFilePaths.end()) return false;
        for (const auto& p : libIt->second) {
            if (!UI::IsLibraryAssignedTo(p, key)) continue;
            if (IsTrackDisabled("Library", p)) continue;
            if (IsTrackDisabled(key, p)) continue;
            return true;
        }
        return false;
    }

    bool AudioEngine::HasPlayableTracksForCategory(const std::string& category) const {
        std::lock_guard<std::mutex> lock(_mutex);
        std::string key = FindCategoryKey(_categoryFilePaths, category);
        if (key.empty()) key = category;
        auto isPlayable = [&](const std::string& ref) {
            return !_trackCooldown.IsActive(ref);
        };
        auto it = _categoryFilePaths.find(key);
        if (it != _categoryFilePaths.end()) {
            for (const auto& p : it->second) {
                if (!IsTrackDisabled(key, p) && isPlayable(p)) return true;
            }
        }
        if (const auto* added = FindPresetAdditionsForCategory(key)) {
            for (const auto& p : *added) {
                if (!IsPresetAddedTrackDisabled(key, p) && isPlayable(p)) return true;
            }
        }
        if (ToLowerAscii(key) == "library") return false;

        auto libIt = _categoryFilePaths.find("Library");
        if (libIt == _categoryFilePaths.end()) return false;
        for (const auto& p : libIt->second) {
            if (!UI::IsLibraryAssignedTo(p, key)) continue;
            if (IsTrackDisabled("Library", p)) continue;
            if (IsTrackDisabled(key, p)) continue;
            if (isPlayable(p)) return true;
        }
        return false;
    }

    bool AudioEngine::IsTrackOnCooldown(const std::string& pathOrRef) const {
        return _trackCooldown.IsActive(NormalizeTrackRef(pathOrRef));
    }

    void AudioEngine::ClearTrackCooldown(const std::string& pathOrRef) {
        _trackCooldown.Clear(NormalizeTrackRef(pathOrRef));
    }

    void AudioEngine::ClearAllTrackCooldowns() {
        _trackCooldown.ClearAll();
    }

    void AudioEngine::StartSoundLocked(const std::string& pathOrRef, const std::string& displayName, float fadeInSec, bool isAmbient, const std::string& categoryContext, bool loop, std::uint64_t startFrame) {
        _activeSound = new ma_sound();
        ma_uint32 flags = MA_SOUND_FLAG_STREAM;
        std::string ref = NormalizeTrackRef(pathOrRef);
        ma_result res = InitSoundFromFilePath(_engine, ref, flags, _activeSound, &_trackCooldown);
        if (res != MA_SUCCESS) {
            delete _activeSound;
            _activeSound = nullptr;
            return;
        }

        ma_sound_set_looping(_activeSound, loop ? MA_TRUE : MA_FALSE);
        if (startFrame > 0) {
            ma_sound_seek_to_pcm_frame(_activeSound, startFrame);
        }

        _currentIsAmbient = isAmbient;
        _currentCategoryContext = categoryContext;
        _targetVolume = EffectiveVolumeFor(_currentIsAmbient);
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
        _currentCategoryContext.clear();
        _currentIsAmbient = false;
        UI::CurrentlyPlayingTrack = "None";

        if (_hasPending && !_scenePaused.load()) {
            std::string p = _pendingPath;
            std::string n = _pendingName;
            float f = _pendingFadeIn;
            bool amb = _pendingIsAmbient;
            std::string cat = _pendingCategory;
            bool loop = _pendingLoop;
            std::uint64_t sf = _pendingStartFrame;
            _hasPending = false;
            _pendingPath.clear();
            _pendingName.clear();
            _pendingCategory.clear();
            _pendingStartFrame = 0;
            if (_engine != nullptr) {
                StartSoundLocked(p, n, f, amb, cat, loop, sf);
            }
        } else {
            _hasPending = false;
            _pendingPath.clear();
            _pendingName.clear();
            _pendingCategory.clear();
            _pendingStartFrame = 0;
            _pendingIsAmbient = false;
            _pendingLoop = true;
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
                _focusRegainedEvent.store(false, std::memory_order_release);
            } else if (foreground && _focusPaused) {
                if (!_paused) ma_sound_start(_activeSound);
                _focusPaused = false;
                _focusRegainedEvent.store(true, std::memory_order_release);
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
                    _targetVolume = EffectiveVolumeFor(_currentIsAmbient);
                    float ticks = (_pauseFadeSec * 1000.0f) / 25.0f;
                    _fadeStepPerTick = (_targetVolume.load() / std::max(1.0f, ticks));
                }
            }

            // Ambient natural-end advancement (non-looping ambient playlists)
            if (_currentIsAmbient && !_isFadingOut && !_paused && _activeSound != nullptr) {
                if (ma_sound_at_end(_activeSound) == MA_TRUE) {
                    std::string cat = _currentCategoryContext;
                    const std::string finishedRef = _lastPlayedTrack;
                    // Natural finish clears only the resume snapshot belonging to
                    // the finished track/category.
                    if (_ambientResumeCategory == cat && (_ambientResumeRef.empty() || _ambientResumeRef == finishedRef)) {
                        _hasAmbientResume = false;
                        _ambientResumeRef.clear();
                        _ambientResumeCategory.clear();
                        _ambientResumeFrame = 0;
                    }
                    // Advance to the next ambient track in the same category.
                    // Release the finished sound first (no pending crossfade is
                    // active because _isFadingOut was false here).
                    StopImmediateInternal();

                    std::vector<std::string> enabled;
                    auto appendCategoryRefs = [&](const std::string& c, std::vector<std::string>& out) {
                        auto it = _categoryFilePaths.find(c);
                        if (it != _categoryFilePaths.end()) {
                            for (const auto& p : it->second) if (!IsTrackDisabled(c, p)) out.push_back(p);
                        }
                        if (c == "Library") return;
                        auto libIt = _categoryFilePaths.find("Library");
                        if (libIt == _categoryFilePaths.end()) return;
                        for (const auto& p : libIt->second) {
                            if (!UI::IsLibraryAssignedTo(p, c)) continue;
                            if (IsTrackDisabled("Library", p) || IsTrackDisabled(c, p)) continue;
                            if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
                        }
                    };
                    appendCategoryRefs(cat, enabled);
                    enabled.erase(std::remove_if(enabled.begin(), enabled.end(), [&](const std::string& ref) {
                        return _trackCooldown.IsActive(ref);
                    }), enabled.end());
                    if (!enabled.empty()) {
                        const std::string chosen = PickTrackLocked("ambient:" + cat, enabled);
                        if (!chosen.empty()) {
                            const std::string name = PathToUtf8(Utf8ToPath(chosen).filename());
                            // Multi-track ambient playlists play each track to its
                            // full length; a single track loops normally.
                            const bool loop = !(enabled.size() > 1);
                            if (_engine != nullptr && !_scenePaused.load()) {
                                StartSoundLocked(chosen, name, 0.5f, true, cat, loop, 0);
                            }
                        }
                    }
                    continue;
                }
            }

            // Dialogue ducking state
            _dialogueDucked = _isDialogueOpen.load();

            // Keep target in sync with settings in real time.
            _targetVolume = EffectiveVolumeFor(_currentIsAmbient);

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
                float desired = _dialogueDucked ? (_targetVolume.load() * 0.3f) : _targetVolume.load();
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