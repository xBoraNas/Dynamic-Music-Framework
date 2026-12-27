#include "MusicCompatibility.h"

#include <algorithm>
#include <cctype>

namespace DynamicBossMusic::MusicCompatibility {

    std::string ToLowerAscii(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return s;
    }

    bool IsOfficialPluginName(std::string_view pluginName) {
        const std::string lower = ToLowerAscii(std::string(pluginName));
        return lower == "skyrim.esm" ||
               lower == "update.esm" ||
               lower == "dawnguard.esm" ||
               lower == "hearthfires.esm" ||
               lower == "dragonborn.esm";
    }

    std::string GetEffectivePluginName(const RE::TESForm* form) {
        if (!form) return {};
        if (auto* file = form->GetFile(-1)) {
            const auto name = file->GetFilename();
            return std::string(name.data(), name.size());
        }
        return {};
    }

    bool IsOfficialVanillaMusicType(const RE::BGSMusicType* musicType) {
        if (!musicType) return false;

        const auto* files = musicType->sourceFiles.array;
        if (!files || files->empty()) return false;

        bool sawFile = false;
        for (auto* file : *files) {
            if (!file) continue;
            sawFile = true;
            const auto name = file->GetFilename();
            if (!IsOfficialPluginName(std::string_view(name.data(), name.size()))) {
                return false;
            }
        }
        return sawFile;
    }

    bool HasPlayingTrack(const RE::BGSMusicType* musicType) {
        if (!musicType) return false;
        for (auto* track : musicType->tracks) {
            if (!track) continue;
            if (track->GetMusicStatus() == RE::BSIMusicTrack::MUSIC_STATUS::kPlaying) {
                return true;
            }
        }
        return false;
    }

    bool IsVanillaCombatMusicType(const RE::BGSMusicType* musicType) {
        if (!musicType) return false;
        if (!IsOfficialVanillaMusicType(musicType)) return false;

        const char* edid = musicType->GetFormEditorID();
        const std::string id = ToLowerAscii(edid ? edid : "");
        return id.find("combat") != std::string::npos ||
               id.find("boss") != std::string::npos ||
               id.find("battle") != std::string::npos ||
               id.find("dragon") != std::string::npos;
    }

    bool IsSuppressibleVanillaCombatMusicType(const RE::BGSMusicType* musicType) {
        return IsVanillaCombatMusicType(musicType) && HasPlayingTrack(musicType);
    }
}
