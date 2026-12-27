#include "MusicDetector.h"
#include "AudioEngine.h"
#include "AmbientDetector.h"
#include "MenuUI.h"
#include "ConfigManager.h"
#include "MusicCompatibility.h"
#include "LoadGate.h"

#include <SKSE/SKSE.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <initializer_list>
#include <filesystem>
#include <string_view>

namespace DynamicBossMusic::Combat {

    static std::string ToLower(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    static bool ContainsAny(const std::string& hayLower, std::initializer_list<const char*> needles) {
        for (auto n : needles) {
            if (hayLower.find(n) != std::string::npos) return true;
        }
        return false;
    }

    static bool EqualsIgnoreCase(const std::string& a, const std::string& b) {
        return ToLower(a) == ToLower(b);
    }

    static std::string ActorDisplayName(RE::Actor* a_actor) {
        if (!a_actor) return "<null>";
        const char* n = a_actor->GetName();
        if (n && n[0]) return n;
        if (auto* base = a_actor->GetActorBase()) {
            const char* ed = base->GetFormEditorID();
            if (ed && ed[0]) return ed;
        }
        return "<unnamed>";
    }

    static std::string TrackFolderFromRefs(const std::vector<std::string>& refs) {
        if (refs.empty()) return "(none)";
        const std::string& ref = refs.front();
        auto slash = ref.find_last_of('/');
        std::string folder = (slash == std::string::npos) ? std::string{} : ref.substr(0, slash);
        return folder.empty() ? std::string("Data/Music/DynamicMusic") : "Data/Music/DynamicMusic/" + folder;
    }

    static void LogCombatEval(RE::Actor* a_actor, bool a_isBoss, const std::string& a_category,
                              const std::vector<std::string>& a_refs, const char* a_result) {
        RE::FormID id = a_actor ? a_actor->GetFormID() : 0;
        SKSE::log::info(
            "[DMF Combat] enemy='{}' formID=0x{:08X} IsBoss={} category='{}' folder='{}' tracks={} -> {}",
            ActorDisplayName(a_actor), id, a_isBoss ? "true" : "false",
            a_category.empty() ? "<none>" : a_category,
            TrackFolderFromRefs(a_refs), a_refs.size(), a_result ? a_result : "");
    }

    // MenuUI keeps an in-memory (possibly empty) override for the NPC the user
    // is currently editing. Only overrides with actual assignments should make
    // an actor count as a boss or influence category resolution.
    static bool OverrideHasAssignments(const UI::BossMusicOverride& ov) {
        return !ov.phase1.empty() || !ov.phase2.empty() ||
               !ov.assignedCategory.empty() || !ov.assignedTrack.empty();
    }

    static std::string GetFileName(const RE::TESFile* file) {
        if (!file) return {};
        // CommonLibSSE exposes fileName char array
        return std::string(file->fileName);
    }

    static std::uint32_t GetLocalFormID(RE::TESForm* form) {
        if (!form) return 0;
        auto* file = form->GetFile(0);
        auto raw = form->GetFormID();
        if (file) {
            auto name = GetFileName(file);
            auto lower = ToLower(name);
            bool light = false;
            // Heuristic: ESL/ESL-flagged small form id space
            // CommonLibSSE has IsLight/IsSmallFile in some variants; guard by mask.
            if ((raw & 0xFE000000u) == 0xFE000000u) {
                light = true;
            } else {
                // try CompileIndex
            }
            if (light) return raw & 0x00000FFFu;
        }
        return raw & 0x00FFFFFFu;
    }

    std::string MusicDetector::GetActorFormKey(RE::Actor* a_actor) const {
        if (!a_actor) return {};
        auto* base = a_actor->GetActorBase();
        RE::TESForm* form = base ? static_cast<RE::TESForm*>(base) : static_cast<RE::TESForm*>(a_actor);
        if (!form) return {};
        auto* file = form->GetFile(0);
        if (!file) return {};
        std::string fileName = GetFileName(file);
        if (fileName.empty()) return {};
        std::uint32_t localId = GetLocalFormID(form);
        char buf[64];
        std::snprintf(buf, sizeof(buf), "0x%08X~%s", localId, fileName.c_str());
        return std::string(buf);
    }

    std::string MusicDetector::GetActorEditorId(RE::Actor* a_actor) const {
        if (!a_actor) return {};
        auto* base = a_actor->GetActorBase();
        const char* edid = nullptr;
        if (base) edid = base->GetFormEditorID();
        if (!edid || !edid[0]) edid = a_actor->GetFormEditorID();
        return edid ? std::string(edid) : std::string{};
    }

    std::string MusicDetector::GetBestBossName(RE::Actor* a_actor) const {
        if (!a_actor) return {};
        const char* n = a_actor->GetName();
        if (n && n[0]) return std::string(n);
        auto ed = GetActorEditorId(a_actor);
        if (!ed.empty()) return ed;
        return {};
    }

    // Defining/winning plugin of the actor's base TESNPC (used for plugin-wide rules).
    static std::string GetActorPluginName(RE::Actor* a_actor) {
        if (!a_actor) return {};
        auto* base = a_actor->GetActorBase();
        RE::TESForm* form = base ? static_cast<RE::TESForm*>(base) : static_cast<RE::TESForm*>(a_actor);
        if (!form) return {};
        auto* file = form->GetFile(0);
        if (!file) return {};
        auto name = file->GetFilename();
        return std::string(name.data(), name.size());
    }

    void MusicDetector::RegisterEvents() {
        auto* sourceHolder = RE::ScriptEventSourceHolder::GetSingleton();
        if (sourceHolder) {
            sourceHolder->AddEventSink<RE::TESCombatEvent>(this);
            sourceHolder->AddEventSink<RE::TESHitEvent>(this);
            sourceHolder->AddEventSink<RE::TESDeathEvent>(this);
        }

        auto* ui = RE::UI::GetSingleton();
        if (ui) {
            ui->AddEventSink<RE::MenuOpenCloseEvent>(this);
        }
    }

    std::string MusicDetector::GetCrosshairTargetName() {
        auto* crosshair = RE::CrosshairPickData::GetSingleton();
        if (!crosshair) {
            return "";
        }

        auto targetRef = crosshair->targetActor.get();
        if (!targetRef) {
            return "";
        }

        const char* name = targetRef->GetName();
        return name ? std::string(name) : "";
    }

    bool MusicDetector::IsBossActor(RE::Actor* a_actor) const {
        if (!a_actor || a_actor->IsDead() || a_actor->IsPlayerTeammate()) {
            return false;
        }

        std::string actorName = GetBestBossName(a_actor);
        std::string formKey = GetActorFormKey(a_actor);
        std::string editorId = GetActorEditorId(a_actor);
        std::string lowerName = ToLower(actorName);
        std::string lowerEdid = ToLower(editorId);

        // 1) JSON/FormID overrides (user config > enabled presets) or legacy name overrides
        for (const auto& ov : Config::GetEffectiveNpcOverrides()) {
            if (!OverrideHasAssignments(ov)) continue;
            if (!formKey.empty() && !ov.formKey.empty() && EqualsIgnoreCase(ov.formKey, formKey)) return true;
            if (!ov.name.empty() && !actorName.empty() && ToLower(ov.name) == lowerName) return true;
        }

        // 2) UniqueBoss folder override by EditorID or Name
        if (!editorId.empty() && Audio::AudioEngine::GetSingleton().HasTracksForCategory("UniqueBoss:" + editorId)) return true;
        if (!actorName.empty() && Audio::AudioEngine::GetSingleton().HasTracksForCategory("UniqueBoss:" + actorName)) return true;

        // 3) Location boss ref
        if (auto* loc = a_actor->GetCurrentLocation()) {
            for (const auto& refData : loc->specialRefs) {
                if (refData.refData.refID == a_actor->GetFormID()) {
                    return true;
                }
            }
        }

        // 4) Dragon / Dragon Priest
        if (a_actor->HasKeywordString("ActorTypeDragon") || a_actor->HasKeywordString("ActorTypeDragonPriest")) {
            return true;
        }

        // 5) Unique high level
        if (auto* npc = a_actor->GetActorBase()) {
            if (npc->IsUnique() && a_actor->GetLevel() >= 25) {
                return true;
            }
        }

        // 6) High level / named legendary
        if (a_actor->GetLevel() >= 30) return true;
        if (ContainsAny(lowerEdid, {"legendary", "ancient", "revered", "serpentine", "alduin"})) return true;

        return false;
    }

    static std::string GetRaceEditorIdLower(RE::Actor* a_actor) {
        if (!a_actor) return {};
        auto* race = a_actor->GetRace();
        if (!race) return {};
        const char* r = race->GetFormEditorID();
        return r ? ToLower(r) : std::string{};
    }

    static bool IsWerewolfOrWerebearRace(RE::Actor* a_actor) {
        if (!a_actor) return false;
        std::string raceEdid = GetRaceEditorIdLower(a_actor);
        // WerewolfBeastRace / DLC2WerebearBeastRace (explicit IDs first).
        if (ContainsAny(raceEdid, {"werewolfbeastrace", "werebearbeastrace", "dlc2werebearbeastrace"})) {
            return true;
        }
        // Fallback for modded race variants that keep the werebeast naming.
        if (ContainsAny(raceEdid, {"werewolf", "werebear"})) return true;
        return false;
    }

    static bool IsPlayerTransformedWerebeast() {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return false;
        // Tracks the player's current race; true only while transformed into
        // WerewolfBeastRace / DLC2WerebearBeastRace.
        return IsWerewolfOrWerebearRace(player) && player->GetRace() != nullptr;
    }

    static bool IsCivilWarFinaleActor(const std::string& lowerName, const std::string& lowerEdid) {
        // Key Civil War leaders whose battles get the dedicated finale pool.
        if (ContainsAny(lowerEdid, {"ulfric", "galmar", "tullius", "rikke"})) return true;
        if (ContainsAny(lowerName, {"ulfric", "galmar", "tullius", "rikke"})) return true;
        return false;
    }

    static bool IsCivilWarActor(RE::Actor* a_actor, const std::string& lowerEdid) {
        if (!a_actor) return false;
        // Faction detection: CWImperialFaction / CWSonsFaction (and their
        // NPC/soldier variants) placed on the actor's base record.
        auto* base = a_actor->GetActorBase();
        if (base) {
            for (const auto& finfo : base->factions) {
                auto* fac = finfo.faction;
                if (!fac) continue;
                const char* fed = fac->GetFormEditorID();
                std::string f = fed ? ToLower(fed) : "";
                if (ContainsAny(f, {"cwimperialfaction", "cwsonsfaction"}) ||
                    ContainsAny(f, {"cwimperial", "cwsons", "cwfaction"})) {
                    return true;
                }
            }
        }
        // Heuristic fallback for unnamed/renamed faction records.
        if (ContainsAny(lowerEdid, {"cwimperial", "cwsons", "cwsolider", "cwsoldier", "sonssoldier", "imperialsoldier"})) return true;
        return false;
    }

    std::string MusicDetector::ResolveCategoryForBoss(RE::Actor* a_actor) const {
        if (!a_actor) return "General";
        std::string actorName = GetBestBossName(a_actor);
        std::string formKey = GetActorFormKey(a_actor);
        std::string editorId = GetActorEditorId(a_actor);
        std::string lowerName = ToLower(actorName);
        std::string lowerEdid = ToLower(editorId);

        // Player transformed into werewolf/werebear: prioritize the werewolf combat pool.
        // The fallback chain still covers missing Werewolves tracks (GiantsTrolls -> Bosses -> General).
        if (IsPlayerTransformedWerebeast()) {
            return "Werewolves";
        }

        // 1) JSON override by FormID/name (user config > enabled presets; legacy assignedCategory)
        for (const auto& ov : Config::GetEffectiveNpcOverrides()) {
            if (!OverrideHasAssignments(ov)) continue;
            bool match = (!formKey.empty() && !ov.formKey.empty() && EqualsIgnoreCase(ov.formKey, formKey))
                || (!ov.name.empty() && !actorName.empty() && ToLower(ov.name) == lowerName);
            if (match) {
                if (!ov.assignedCategory.empty()) return ov.assignedCategory;
                // new schema handled by ResolvePhaseTracks; keep category for UI compatibility
                return "Bosses";
            }
        }

        // 2) Unique boss folder
        if (!editorId.empty() && Audio::AudioEngine::GetSingleton().HasTracksForCategory("UniqueBoss:" + editorId)) return "UniqueBoss:" + editorId;
        if (!actorName.empty() && Audio::AudioEngine::GetSingleton().HasTracksForCategory("UniqueBoss:" + actorName)) return "UniqueBoss:" + actorName;

        // 3) Keyword/faction classification
        const bool isDragon = a_actor->HasKeywordString("ActorTypeDragon");
        const bool isVampire = a_actor->HasKeywordString("Vampire");
        const bool isUndead = a_actor->HasKeywordString("ActorTypeUndead");
        const bool isDaedra = a_actor->HasKeywordString("ActorTypeDaedra");
        const bool isDwarven = a_actor->HasKeywordString("ActorTypeDwarven");
        const bool isGhost = a_actor->HasKeywordString("ActorTypeGhost") || ContainsAny(lowerEdid, {"wisp","wispmother"});
        const bool isAnimal = a_actor->HasKeywordString("ActorTypeAnimal");
        const bool isCreature = a_actor->HasKeywordString("ActorTypeCreature");
        const bool isNPC = a_actor->HasKeywordString("ActorTypeNPC");

        if (isDragon) {
            bool legendary = a_actor->GetLevel() >= 45 || ContainsAny(lowerEdid, {"legendary","ancient","revered","elder","alduin","paarthurnax","odahviing","durnehviir"});
            return legendary ? "LegendaryDragons" : "Dragons";
        }
        if (isVampire) return "Vampires";
        if (isUndead) return "Undead";
        if (isDaedra) return "Daedra";
        if (isDwarven) return "Dwarven";
        if (isGhost) return "Ghosts";
        if (ContainsAny(lowerEdid, {"spriggan"})) return "Spriggans";
        if (ContainsAny(lowerEdid, {"falmer","chaurus"})) return "Falmer";

        // Werewolves / Werebears
        if (IsWerewolfOrWerebearRace(a_actor)) return "Werewolves";

        // Giants / Trolls split by race: GiantRace vs TrollRace / FrostTrollRace.
        const std::string raceEdid = GetRaceEditorIdLower(a_actor);
        if (raceEdid.find("giantrace") != std::string::npos) return "Giants";
        if (ContainsAny(raceEdid, {"trollrace", "frosttrollrace"})) return "Trolls";

        // Civil War finale leaders (Ulfric, Galmar, General Tullius, Legate Rikke)
        if (IsCivilWarFinaleActor(lowerName, lowerEdid)) return "CivilWarFinale";
        // Civil war faction/heuristic: CWImperialFaction / CWSonsFaction
        if (IsCivilWarActor(a_actor, lowerEdid) || (isNPC && ContainsAny(lowerEdid, {"imperial", "stormcloak", "sonsoldier", "cw"}))) {
            return "CivilWar";
        }

        if (isAnimal) return "Animals";
        if (isCreature) return "Creatures";
        if (isNPC) return "NPCs";

        return "General";
    }

    std::vector<std::string> MusicDetector::ResolvePhaseTracks(RE::Actor* a_boss, bool phase2) const {
        std::vector<std::string> out;
        if (!a_boss) return out;
        std::string actorName = GetBestBossName(a_boss);
        std::string formKey = GetActorFormKey(a_boss);
        std::string editorId = GetActorEditorId(a_boss);
        std::string lowerName = ToLower(actorName);

        auto addValidRefs = [&](const std::vector<std::string>& refs, const std::string& context) {
            for (const auto& r : refs) {
                auto nr = Audio::AudioEngine::NormalizeTrackRef(r);
                if (nr.empty()) continue;
                std::error_code ec;
                if (!std::filesystem::exists(Audio::AudioEngine::ResolveTrackRef(nr), ec) || ec) continue;
                if (Audio::AudioEngine::IsRefDisabledForContext(context, nr)) continue;
                out.push_back(nr);
            }
            return !out.empty();
        };

        // 1) JSON override by FormID/name (user config > enabled presets)
        for (const auto& ov : Config::GetEffectiveNpcOverrides()) {
            if (!OverrideHasAssignments(ov)) continue;
            bool match = (!formKey.empty() && !ov.formKey.empty() && EqualsIgnoreCase(ov.formKey, formKey))
                || (!ov.name.empty() && !actorName.empty() && ToLower(ov.name) == lowerName);
            if (!match) continue;
            const auto& refs = phase2 ? ov.phase2 : ov.phase1;
            if (addValidRefs(refs, phase2 ? "Phase2" : "Bosses")) return out;
            // legacy single-track/category fields
            if (!phase2) {
                if (!ov.assignedTrack.empty()) {
                    std::vector<std::string> one{ ov.assignedTrack };
                    if (addValidRefs(one, ov.assignedCategory.empty() ? "Bosses" : ov.assignedCategory)) return out;
                }
                if (!ov.assignedCategory.empty()) {
                    auto catRefs = Audio::AudioEngine::GetSingleton().GetEnabledTrackRefsForCategory(ov.assignedCategory);
                    if (addValidRefs(catRefs, ov.assignedCategory)) return out;
                }
            }
        }

        // 3) Category/fallback chain
        std::string cat = ResolveCategoryForBoss(a_boss);

        // 1b) Plugin-wide rule (user config > enabled presets). Bosses use bossTracks;
        // Phase 2 uses optional phase2Tracks (falls through when empty).
        if (const auto* rule = Config::FindEffectivePluginRule(GetActorPluginName(a_boss))) {
            if (phase2) {
                if (addValidRefs(rule->phase2Tracks, "Phase2")) return out;
            } else {
                if (addValidRefs(rule->bossTracks, "Bosses")) return out;
            }
        }

        // 2) UniqueBoss folder
        auto tryUnique = [&](const std::string& keyName) -> bool {
            if (keyName.empty()) return false;
            std::string base = "UniqueBoss:" + keyName;
            std::string uniqueCat = phase2 ? ("UniqueBossPhase2:" + keyName) : base;
            auto refs = Audio::AudioEngine::GetSingleton().GetEnabledTrackRefsForCategory(uniqueCat);
            return addValidRefs(refs, uniqueCat);
        };
        if (tryUnique(editorId)) return out;
        if (tryUnique(actorName)) return out;
        auto hasCat = [&](const std::string& c) { return Audio::AudioEngine::GetSingleton().HasTracksForCategory(c); };

        std::vector<std::string> chain;
        if (phase2) {
            // Per-category boss phase2 is not specified; keep global Phase2 pool.
            chain = {"Phase2"};
        } else {
            auto push = [&](const std::string& c) {
                if (!c.empty() && std::find(chain.begin(), chain.end(), c) == chain.end()) chain.push_back(c);
            };

            if (cat.rfind("UniqueBoss:", 0) == 0) {
                push(cat); push("Bosses"); push("General"); push("GeneralBoss");
            } else if (cat == "LegendaryDragons") {
                push("LegendaryDragons::Boss"); push("LegendaryDragons");
                push("Dragons::Boss"); push("Dragons");
                push("Bosses"); push("General"); push("GeneralBoss");
            } else if (cat == "Dragons") {
                push("Dragons::Boss"); push("Dragons");
                push("Bosses"); push("General"); push("GeneralBoss");
            } else if (cat == "Giants") {
                push("Giants::Boss"); push("Giants");
                push("GiantsTrolls::Boss"); push("GiantsTrolls");
                push("Bosses"); push("General"); push("GeneralBoss");
            } else if (cat == "Trolls") {
                push("Trolls::Boss"); push("Trolls");
                push("GiantsTrolls::Boss"); push("GiantsTrolls");
                push("Bosses"); push("General"); push("GeneralBoss");
            } else if (cat == "Werewolves") {
                push("Werewolves::Boss"); push("Werewolves");
                push("GiantsTrolls::Boss"); push("GiantsTrolls");
                push("Bosses"); push("General"); push("GeneralBoss");
            } else if (cat == "CivilWarFinale") {
                push("CivilWarFinale::Boss"); push("CivilWarFinale");
                push("CivilWar::Boss"); push("CivilWar");
                push("Bosses"); push("General"); push("GeneralBoss");
            } else {
                // Generic enemy categories (including CivilWar, Undead, etc.)
                push(cat + "::Boss"); push(cat);
                push("Bosses"); push("General"); push("GeneralBoss");
            }
        }

        for (const auto& c : chain) {
            if (!hasCat(c)) continue;
            auto refs = Audio::AudioEngine::GetSingleton().GetEnabledTrackRefsForCategory(c);
            if (addValidRefs(refs, c)) return out;
        }
        return out;
    }

    std::vector<std::string> MusicDetector::ResolveRegularCombatTracks(RE::Actor* a_actor) const {
        std::vector<std::string> out;
        if (!a_actor) return out;

        auto addValidRefs = [&](const std::vector<std::string>& refs, const std::string& context) {
            for (const auto& r : refs) {
                auto nr = Audio::AudioEngine::NormalizeTrackRef(r);
                if (nr.empty()) continue;
                std::error_code ec;
                if (!std::filesystem::exists(Audio::AudioEngine::ResolveTrackRef(nr), ec) || ec) continue;
                if (Audio::AudioEngine::IsRefDisabledForContext(context, nr)) continue;
                out.push_back(nr);
            }
            return !out.empty();
        };

        // 1) Direct FormID / NPC override (user config > enabled presets).
        // (Override actors are usually boss-flagged, but this also covers e.g.
        // falling back to regular combat when a boss encounter ends.)
        const std::string actorName = GetBestBossName(a_actor);
        const std::string formKey = GetActorFormKey(a_actor);
        const std::string lowerName = ToLower(actorName);
        for (const auto& ov : Config::GetEffectiveNpcOverrides()) {
            if (!OverrideHasAssignments(ov)) continue;
            bool match = (!formKey.empty() && !ov.formKey.empty() && EqualsIgnoreCase(ov.formKey, formKey))
                || (!ov.name.empty() && !actorName.empty() && ToLower(ov.name) == lowerName);
            if (!match) continue;
            if (addValidRefs(ov.phase1, "Bosses")) return out;
            if (!ov.assignedTrack.empty()) {
                std::vector<std::string> one{ ov.assignedTrack };
                if (addValidRefs(one, ov.assignedCategory.empty() ? "Bosses" : ov.assignedCategory)) return out;
            }
            if (!ov.assignedCategory.empty()) {
                auto catRefs = Audio::AudioEngine::GetSingleton().GetEnabledTrackRefsForCategory(ov.assignedCategory);
                if (addValidRefs(catRefs, ov.assignedCategory)) return out;
            }
        }

        std::string cat = ResolveCategoryForBoss(a_actor);

        // 2) Plugin-wide rule for regular combat. bossOnly rules only apply to
        // boss-flagged actors (handled by ResolvePhaseTracks).
        if (const auto* rule = Config::FindEffectivePluginRule(GetActorPluginName(a_actor))) {
            if (!rule->bossOnly && addValidRefs(rule->combatTracks, cat)) return out;
        }
        auto hasCat = [&](const std::string& c) { return Audio::AudioEngine::GetSingleton().HasTracksForCategory(c); };

        std::vector<std::string> chain;
        auto push = [&](const std::string& c) {
            if (!c.empty() && std::find(chain.begin(), chain.end(), c) == chain.end()) chain.push_back(c);
        };

        push(cat);
        // Legacy split pools fall back to the shared folder when the split is empty.
        if (cat == "Giants" || cat == "Trolls" || cat == "Werewolves") push("GiantsTrolls");
        if (cat == "CivilWarFinale") push("CivilWar");
        if (cat == "LegendaryDragons") push("Dragons");
        // Regular combat must never use boss-only pools; final fallback is Combat/General.
        push("General");

        for (const auto& c : chain) {
            if (!hasCat(c)) continue;
            auto refs = Audio::AudioEngine::GetSingleton().GetEnabledTrackRefsForCategory(c);
            if (addValidRefs(refs, c)) return out;
        }
        return out;
    }

    bool MusicDetector::IsCombatBlockedByExternalMusic() const {
        return Ambient::AmbientDetector::GetSingleton()->ShouldDeferCombatMusicForExternal();
    }

    bool MusicDetector::ShouldDeferEncounterEndForKillmove() const {
        auto* player = RE::PlayerCharacter::GetSingleton();
        return player && player->IsInKillMove();
    }

    void MusicDetector::SyncCombatStateFlags() {
        _bossActive.store(!_activeBossIDs.empty(), std::memory_order_release);
        _encounterActive.store(!_activeBosses.empty(), std::memory_order_release);
    }

    void MusicDetector::SuppressVanillaCombatMusic() {
        std::lock_guard<std::recursive_mutex> lock(_stateMutex);
        if (LoadGate::IsGameLoadingOrSettling()) return;
        if (!UI::Settings.enabled || !UI::Settings.enableCombatMusic || !UI::Settings.muteVanillaCombat) {
            return;
        }
        if (!IsEncounterActive()) return;
        if (Audio::AudioEngine::GetSingleton().IsScenePaused()) return;
        if (IsCombatBlockedByExternalMusic()) return;
        if (!Audio::AudioEngine::GetSingleton().HasCombatPlayback()) return;

        // Finish only genuine vanilla/DLC combat/boss/battle/dragon types that
        // currently have a kPlaying track. Never touch non-vanilla types.
        if (auto* dataHandler = RE::TESDataHandler::GetSingleton()) {
            for (auto* musicType : dataHandler->GetFormArray<RE::BGSMusicType>()) {
                if (!musicType) continue;
                if (!MusicCompatibility::IsSuppressibleVanillaCombatMusicType(musicType)) continue;
                musicType->DoFinish(true);
            }
        }
    }

    void MusicDetector::StartEncounterMusic(RE::Actor* a_actor, bool a_isBoss, const std::string& a_category, const char* a_trigger) {
        if (!a_actor) return;

        auto refs = a_isBoss
            ? ResolvePhaseTracks(a_actor, false)
            : ResolveRegularCombatTracks(a_actor);

        std::string reason = std::string(a_trigger ? a_trigger : "combat") + ": play";
        if (refs.empty()) {
            LogCombatEval(a_actor, a_isBoss, a_category, refs,
                (std::string(a_trigger ? a_trigger : "combat") + ": skip (no tracks)").c_str());
            return;
        }

        LogCombatEval(a_actor, a_isBoss, a_category, refs, reason.c_str());
        Audio::AudioEngine::GetSingleton().PlayRandomFromRefs(
            refs, UI::Settings.combatAmbientFadeDuration, a_category);
    }

    void MusicDetector::TryPlayDeferredPhase2() {
        if (!_phase2Deferred || _primaryBossFormID == 0) return;
        if (IsCombatBlockedByExternalMusic()) return;
        auto* boss = RE::TESForm::LookupByID<RE::Actor>(_primaryBossFormID);
        if (!boss || boss->IsDead() || !boss->IsInCombat()) return;

        _phase2Deferred = false;
        _phase2Triggered = true;
        auto phase2 = ResolvePhaseTracks(boss, true);
        if (phase2.empty()) return;
        Audio::AudioEngine::GetSingleton().PlayRandomFromRefs(phase2, UI::Settings.fadeDuration, "Phase2");
        SuppressVanillaCombatMusic();
        SKSE::log::info("[DMF Combat] external music ended -> starting deferred Phase 2 music");
    }

    void MusicDetector::TryStartDeferredCombatMusic() {
        if (!_combatStartDeferred) return;
        if (_activeBosses.empty()) {
            _combatStartDeferred = false;
            return;
        }
        if (Audio::AudioEngine::GetSingleton().IsScenePaused()) return;
        if (IsCombatBlockedByExternalMusic()) return;

        RE::Actor* actor = nullptr;
        bool isBoss = false;
        if (!_activeBossIDs.empty()) {
            RE::FormID bossId = (_primaryBossFormID != 0 && _activeBossIDs.count(_primaryBossFormID) != 0)
                ? _primaryBossFormID
                : *_activeBossIDs.begin();
            actor = RE::TESForm::LookupByID<RE::Actor>(bossId);
            if (actor) isBoss = true;
        }
        if (!actor) {
            for (auto id : _activeBosses) {
                auto* candidate = RE::TESForm::LookupByID<RE::Actor>(id);
                if (candidate && !candidate->IsDead() && candidate->IsInCombat()) {
                    actor = candidate;
                    isBoss = false;
                    break;
                }
            }
        }
        if (!actor) return;

        const bool firstStart = !_encounterMusicStarted;
        const std::string category = ResolveCategoryForBoss(actor);
        _phase2Triggered = false;
        _currentBossFormKey = GetActorFormKey(actor);
        _currentBossEditorId = GetActorEditorId(actor);
        _currentBossName = GetBestBossName(actor);
        _currentCategory = category;
        _combatStartDeferred = false;
        _encounterMusicStarted = true;
        if (firstStart) {
            Ambient::AmbientDetector::GetSingleton()->OnBossStart();
        }
        StartEncounterMusic(actor, isBoss, category, "external music ended");
        SuppressVanillaCombatMusic();
        SKSE::log::info("[DMF Combat] external music ended -> starting deferred combat music (boss={})",
            isBoss ? "true" : "false");
    }

    void MusicDetector::RevalidateActivePlayback() {
        std::lock_guard<std::recursive_mutex> lock(_stateMutex);
        if (LoadGate::IsGameLoadingOrSettling()) return;
        if (_activeBosses.empty()) return;

        auto& engine = Audio::AudioEngine::GetSingleton();
        if (!engine.IsPlaying() || engine.IsCurrentAmbient()) return;

        const std::string currentRef = engine.GetCurrentTrackRef();
        if (currentRef.empty()) return;

        const bool bossEncounter = !_activeBossIDs.empty();
        RE::FormID actorId = 0;
        if (bossEncounter) {
            if (_primaryBossFormID != 0 && _activeBossIDs.count(_primaryBossFormID) != 0) {
                actorId = _primaryBossFormID;
            } else {
                actorId = *_activeBossIDs.begin();
            }
        } else {
            actorId = *_activeBosses.begin();
        }

        const float fade = UI::Settings.combatAmbientFadeDuration;

        RE::Actor* actor = RE::TESForm::LookupByID<RE::Actor>(actorId);
        if (!actor) {
            const std::string cat = _currentCategory;
            if (cat.empty() || engine.IsTrackInEnabledCategoryPool(currentRef, cat)) return;
            auto refs = engine.GetEnabledTrackRefsForCategory(cat);
            if (refs.empty() || engine.IsScenePaused()) {
                engine.Stop(fade);
                return;
            }
            engine.PlayRandomFromRefs(refs, fade, cat);
            return;
        }

        const std::string category = ResolveCategoryForBoss(actor);
        const bool phase2Active = bossEncounter && _phase2Triggered && engine.GetCurrentCategory() == "Phase2";

        std::vector<std::string> validRefs;
        std::string replacementContext = category;
        if (bossEncounter) {
            if (phase2Active) {
                validRefs = ResolvePhaseTracks(actor, true);
                replacementContext = "Phase2";
                if (validRefs.empty()) {
                    validRefs = ResolvePhaseTracks(actor, false);
                    replacementContext = category;
                }
            } else {
                validRefs = ResolvePhaseTracks(actor, false);
            }
        } else {
            validRefs = ResolveRegularCombatTracks(actor);
        }

        auto isValidRef = [&](const std::string& ref) {
            const std::string norm = Audio::AudioEngine::NormalizeTrackRef(ref);
            if (norm.empty()) return false;
            for (const auto& v : validRefs) {
                if (Audio::AudioEngine::NormalizeTrackRef(v) == norm) return true;
            }
            return false;
        };

        const bool currentValid = isValidRef(currentRef);
        if (currentValid) {
            // Current track is still allowed; only drop an invalid queued crossfade.
            if (engine.HasPendingTrack() && !engine.IsCurrentAmbient()) {
                const std::string pendingRef = engine.GetPendingTrackRef();
                if (!pendingRef.empty() && !isValidRef(pendingRef)) {
                    SKSE::log::info("[DMF Assignments] pending combat track '{}' no longer assigned for '{}' -> cleared",
                        pendingRef, category);
                    engine.CancelPendingCrossfadeKeepCurrent();
                }
            }
            return;
        }

        if (validRefs.empty()) {
            SKSE::log::info("[DMF Assignments] active combat track '{}' no longer assigned for '{}' and pool is empty -> stop",
                currentRef, category);
            engine.Stop(fade);
            return;
        }

        SKSE::log::info("[DMF Assignments] active combat track '{}' no longer assigned for '{}' -> play replacement from '{}' ({} track(s))",
            currentRef, category, replacementContext, validRefs.size());
        if (engine.IsScenePaused()) {
            engine.Stop(fade);
            return;
        }
        engine.PlayRandomFromRefs(validRefs, fade, replacementContext);
    }

    void MusicDetector::StartEncounter(RE::Actor* a_actor, bool a_isBoss) {
        std::lock_guard<std::recursive_mutex> lock(_stateMutex);
        if (LoadGate::IsGameLoadingOrSettling()) return;
        if (!a_actor) return;

        const RE::FormID id = a_actor->GetFormID();
        const std::string category = ResolveCategoryForBoss(a_actor);
        const std::vector<std::string> noRefs;

        if (!UI::Settings.enabled) {
            LogCombatEval(a_actor, a_isBoss, category, noRefs, "skip: framework disabled");
            return;
        }
        if (!UI::Settings.enableCombatMusic) {
            LogCombatEval(a_actor, a_isBoss, category, noRefs, "skip: Enable Combat Music off");
            return;
        }
        if (UI::Settings.masterVolume <= 0.0f || UI::Settings.combatVolume <= 0.0f) {
            LogCombatEval(a_actor, a_isBoss, category, noRefs, "skip: effective combat volume is 0");
            return;
        }
        if (Audio::AudioEngine::GetSingleton().IsScenePaused()) {
            LogCombatEval(a_actor, a_isBoss, category, noRefs, "skip: OStim/scene paused");
            return;
        }
        if (a_actor->IsDead()) {
            LogCombatEval(a_actor, a_isBoss, category, noRefs, "skip: enemy dead");
            return;
        }
        if (a_actor->IsPlayerTeammate()) {
            LogCombatEval(a_actor, a_isBoss, category, noRefs, "skip: ally/teammate");
            return;
        }

        const bool alreadyTracked = _activeBosses.count(id) != 0;
        const bool wasActive = !_activeBosses.empty();
        const bool bossWasActive = !_activeBossIDs.empty();
        const bool becomesBoss = a_isBoss && _activeBossIDs.count(id) == 0;

        if (alreadyTracked && !becomesBoss) {
            LogCombatEval(a_actor, a_isBoss, category, noRefs,
                bossWasActive ? "skip: boss encounter already active" : "skip: combat encounter already active");
            return;
        }

        _activeBosses.insert(id);
        if (a_isBoss) {
            _activeBossIDs.insert(id);
            if (_primaryBossFormID == 0) _primaryBossFormID = id;
        }
        SyncCombatStateFlags();

        const bool shouldPlay = !wasActive || (a_isBoss && !bossWasActive);
        if (!shouldPlay) {
            LogCombatEval(a_actor, a_isBoss, category, noRefs,
                bossWasActive ? "skip: boss priority already active" : "skip: encounter already active");
            return;
        }

        _phase2Triggered = false;
        _phase2Deferred = false;
        _currentBossFormKey = GetActorFormKey(a_actor);
        _currentBossEditorId = GetActorEditorId(a_actor);
        _currentBossName = GetBestBossName(a_actor);
        _currentCategory = category;

        if (IsCombatBlockedByExternalMusic()) {
            _combatStartDeferred = true;
            LogCombatEval(a_actor, a_isBoss, category, noRefs, "defer: external/MTD music playing");
            return;
        }

        _combatStartDeferred = false;
        _encounterMusicStarted = true;
        if (!wasActive) {
            // Snapshot ambient once before the encounter (regular or boss) takes over.
            Ambient::AmbientDetector::GetSingleton()->OnBossStart();
        }

        const char* trigger = !wasActive
            ? (a_isBoss ? "boss encounter start" : "regular encounter start")
            : "boss priority override";
        StartEncounterMusic(a_actor, a_isBoss, category, trigger);
        SuppressVanillaCombatMusic();
    }

    void MusicDetector::RemoveEncounterActor(RE::FormID a_id) {
        std::lock_guard<std::recursive_mutex> lock(_stateMutex);
        if (LoadGate::IsGameLoadingOrSettling()) return;
        const bool wasTracked = _activeBosses.count(a_id) > 0;
        if (!wasTracked) return;

        // During killmoves, don't end/fade combat music just because the last
        // tracked target is already flagged dead. Keep encounter alive until
        // killmove completes; ValidateActiveBosses will finish cleanup.
        const bool wouldEndEncounter = (_activeBosses.size() == 1);
        if (wouldEndEncounter && ShouldDeferEncounterEndForKillmove()) {
            if (!_endDeferredForKillmove) {
                SKSE::log::info("[DMF Combat] killmove active -> deferring combat end until killmove completes");
            }
            _endDeferredForKillmove = true;
            return;
        }

        const bool wasBoss = _activeBossIDs.count(a_id) > 0;
        _activeBosses.erase(a_id);
        _activeBossIDs.erase(a_id);
        SyncCombatStateFlags();

        if (_primaryBossFormID == a_id) {
            _primaryBossFormID = _activeBossIDs.empty() ? 0 : *_activeBossIDs.begin();
        }
        if (_activeBosses.empty()) {
            EndEncounter();
            return;
        }
        if (wasBoss && _activeBossIDs.empty()) {
            // Boss left/died but regular enemies remain: return to regular combat music.
            _phase2Triggered = false;
            _phase2Deferred = false;
            _primaryBossFormID = 0;
            if (auto* next = RE::TESForm::LookupByID<RE::Actor>(*_activeBosses.begin())) {
                const std::string cat = ResolveCategoryForBoss(next);
                _currentBossFormKey = GetActorFormKey(next);
                _currentBossEditorId = GetActorEditorId(next);
                _currentBossName = GetBestBossName(next);
                _currentCategory = cat;
                if (IsCombatBlockedByExternalMusic()) {
                    _combatStartDeferred = true;
                } else {
                    const bool wasDeferred = _combatStartDeferred;
                    _combatStartDeferred = false;
                    if (wasDeferred && !_encounterMusicStarted) {
                        Ambient::AmbientDetector::GetSingleton()->OnBossStart();
                    }
                    _encounterMusicStarted = true;
                    StartEncounterMusic(next, false, cat, "boss ended -> regular combat");
                    SuppressVanillaCombatMusic();
                }
            }
        }
    }

    void MusicDetector::EndEncounter(bool a_suppressVanilla) {
        std::lock_guard<std::recursive_mutex> lock(_stateMutex);
        (void)a_suppressVanilla;
        const bool hadEncounter = !_activeBosses.empty();
        const bool neverStarted = _combatStartDeferred && !_encounterMusicStarted;
        _activeBosses.clear();
        _activeBossIDs.clear();
        _primaryBossFormID = 0;
        _phase2Triggered = false;
        _phase2Deferred = false;
        _combatStartDeferred = false;
        _encounterMusicStarted = false;
        _endDeferredForKillmove = false;
        _currentBossFormKey.clear();
        _currentBossEditorId.clear();
        _currentBossName.clear();
        _currentCategory.clear();
        SyncCombatStateFlags();

        if (neverStarted) {
            // Combat music never started because external/MTD music owned
            // playback. Leave any externally paused ambient/resume state alone.
            if (hadEncounter) {
                SKSE::log::info("[DMF Combat] deferred encounter ended before external music ended");
            }
            return;
        }

        Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);

        // Try to resume interrupted ambient (same category/track/position). Falls back to fresh ambient.
        Ambient::AmbientDetector::GetSingleton()->OnCombatEndTryResume();
        if (hadEncounter) {
            SKSE::log::info("[DMF Combat] encounter ended -> stop combat music, try resume ambient");
        }
    }

    void MusicDetector::ValidateActiveBosses() {
        std::lock_guard<std::recursive_mutex> lock(_stateMutex);
        if (LoadGate::IsGameLoadingOrSettling()) return;
        if (_endDeferredForKillmove && !ShouldDeferEncounterEndForKillmove()) {
            SKSE::log::info("[DMF Combat] killmove ended -> resuming deferred encounter cleanup");
            _endDeferredForKillmove = false;
        }

        if (!_activeBosses.empty() && (!UI::Settings.enabled || !UI::Settings.enableCombatMusic)) {
            SKSE::log::info("[DMF Combat] encounter ended: combat music gated off (enabled={} enableCombatMusic={})",
                UI::Settings.enabled, UI::Settings.enableCombatMusic);
            EndEncounter(false);
        }
        if (!UI::Settings.enabled || !UI::Settings.enableCombatMusic) return;

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (UI::Settings.muteVanillaCombat && player && player->IsInCombat()) {
            // Re-verify every tick while combat music owns combat so Skyrim's
            // music manager cannot restart a vanilla combat track after menus/loads.
            SuppressVanillaCombatMusic();
        }

        const bool hadBossBefore = !_activeBossIDs.empty();
        bool changed = false;
        std::vector<RE::FormID> toRemove;
        for (auto id : _activeBosses) {
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(id);
            if (!actor || actor->IsDead() || !actor->IsInCombat()) {
                toRemove.push_back(id);
                changed = true;
            }
        }

        const bool wouldEndFromRemoval = changed && (toRemove.size() == _activeBosses.size());
        if (wouldEndFromRemoval && ShouldDeferEncounterEndForKillmove()) {
            if (!_endDeferredForKillmove) {
                SKSE::log::info("[DMF Combat] killmove active -> deferring combat end until killmove completes");
            }
            _endDeferredForKillmove = true;
        } else {
            for (auto id : toRemove) {
                _activeBosses.erase(id);
                _activeBossIDs.erase(id);
            }
            if (changed) {
                SyncCombatStateFlags();
                bool primaryStillBoss = _primaryBossFormID != 0 && _activeBossIDs.count(_primaryBossFormID) != 0;
                if (!primaryStillBoss) {
                    _primaryBossFormID = _activeBossIDs.empty() ? 0 : *_activeBossIDs.begin();
                }
            }
            if (_activeBosses.empty()) {
                if (changed) {
                    EndEncounter();
                }
                // Poll fallback: start combat music if the player is in combat but no
                // encounter is tracked (missed combat event, or re-enabled mid-fight).
                if (UI::Settings.masterVolume > 0.0f && UI::Settings.combatVolume > 0.0f) {
                    bool loadingOrMainMenu = false;
                    if (auto* ui = RE::UI::GetSingleton()) {
                        loadingOrMainMenu = ui->IsMenuOpen("Loading Menu") || ui->IsMenuOpen("Main Menu");
                    }
                    if (!loadingOrMainMenu && player && player->IsInCombat()) {
                        auto* target = player->GetActorRuntimeData().currentCombatTarget.get().get();
                        if (target && target != player && !target->IsDead() && !target->IsPlayerTeammate()) {
                            bool isBoss = IsBossActor(target) || IsPlayerTransformedWerebeast();
                            StartEncounter(target, isBoss);
                        }
                    }
                }
            } else if (changed && hadBossBefore && _activeBossIDs.empty()) {
                // Boss left/died but regular enemies remain: return to regular combat music.
                _phase2Triggered = false;
                _phase2Deferred = false;
                _primaryBossFormID = 0;
                if (auto* next = RE::TESForm::LookupByID<RE::Actor>(*_activeBosses.begin())) {
                    const std::string cat = ResolveCategoryForBoss(next);
                    _currentBossFormKey = GetActorFormKey(next);
                    _currentBossEditorId = GetActorEditorId(next);
                    _currentBossName = GetBestBossName(next);
                    _currentCategory = cat;
                    if (IsCombatBlockedByExternalMusic()) {
                        _combatStartDeferred = true;
                    } else {
                        const bool wasDeferred = _combatStartDeferred;
                        _combatStartDeferred = false;
                        if (wasDeferred && !_encounterMusicStarted) {
                            Ambient::AmbientDetector::GetSingleton()->OnBossStart();
                        }
                        _encounterMusicStarted = true;
                        StartEncounterMusic(next, false, cat, "boss ended -> regular combat");
                        SuppressVanillaCombatMusic();
                    }
                }
            }
        }
        TryStartDeferredCombatMusic();
        TryPlayDeferredPhase2();
        // Safety: if no active encounter and ambient disabled, ensure music stops
        if (_activeBosses.empty() && !UI::Settings.enableAmbient && Audio::AudioEngine::GetSingleton().IsPlaying()) {
            Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
        }
    }

    void MusicDetector::ResetStateForLoad() {
        std::lock_guard<std::recursive_mutex> lock(_stateMutex);
        _activeBosses.clear();
        _activeBossIDs.clear();
        _primaryBossFormID = 0;
        _phase2Triggered = false;
        _phase2Deferred = false;
        _combatStartDeferred = false;
        _encounterMusicStarted = false;
        _endDeferredForKillmove = false;
        _currentBossFormKey.clear();
        _currentBossEditorId.clear();
        _currentBossName.clear();
        _currentCategory.clear();
        SyncCombatStateFlags();
    }

    void MusicDetector::ForceEndEncounter() {
        std::lock_guard<std::recursive_mutex> lock(_stateMutex);
        _activeBosses.clear();
        _activeBossIDs.clear();
        _primaryBossFormID = 0;
        _phase2Triggered = false;
        _phase2Deferred = false;
        _combatStartDeferred = false;
        _encounterMusicStarted = false;
        _endDeferredForKillmove = false;
        SyncCombatStateFlags();
        Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
        Ambient::AmbientDetector::GetSingleton()->ResetState();
    }

    void MusicDetector::OnCombatMusicSettingChanged() {
        std::lock_guard<std::recursive_mutex> lock(_stateMutex);
        if (LoadGate::IsGameLoadingOrSettling()) return;
        auto& engine = Audio::AudioEngine::GetSingleton();

        if (!UI::Settings.enableCombatMusic) {
            _activeBosses.clear();
            _activeBossIDs.clear();
            _primaryBossFormID = 0;
            _phase2Triggered = false;
            _phase2Deferred = false;
            _combatStartDeferred = false;
            _encounterMusicStarted = false;
            _endDeferredForKillmove = false;
            SyncCombatStateFlags();
            _currentBossFormKey.clear();
            _currentBossEditorId.clear();
            _currentBossName.clear();
            _currentCategory.clear();
            engine.Stop(UI::Settings.fadeDuration);
            SKSE::log::info("[DMF Combat] combat music disabled -> cleared encounter (vanilla suppression released)");
            return;
        }

        if (!UI::Settings.enabled) return;

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->IsInCombat()) return;

        // Restart playback for a still-tracked encounter instead of hitting
        // StartEncounter's alreadyTracked early return.
        RE::Actor* tracked = nullptr;
        if (_primaryBossFormID != 0) {
            tracked = RE::TESForm::LookupByID<RE::Actor>(_primaryBossFormID);
        }
        if (!tracked) {
            for (auto id : _activeBosses) {
                auto* candidate = RE::TESForm::LookupByID<RE::Actor>(id);
                if (candidate && !candidate->IsDead() && candidate->IsInCombat()) {
                    tracked = candidate;
                    break;
                }
            }
        }
        if (tracked && !tracked->IsDead() && tracked->IsInCombat()) {
            const bool isBoss = _activeBossIDs.count(tracked->GetFormID()) != 0;
            const std::string cat = ResolveCategoryForBoss(tracked);
            _currentBossFormKey = GetActorFormKey(tracked);
            _currentBossEditorId = GetActorEditorId(tracked);
            _currentBossName = GetBestBossName(tracked);
            _currentCategory = cat;
            if (IsCombatBlockedByExternalMusic()) {
                _combatStartDeferred = true;
                SKSE::log::info("[DMF Combat] combat music re-enabled; deferred while external/MTD music is playing");
                return;
            }
            const bool wasDeferred = _combatStartDeferred;
            _combatStartDeferred = false;
            if (wasDeferred && !_encounterMusicStarted) {
                Ambient::AmbientDetector::GetSingleton()->OnBossStart();
            }
            _encounterMusicStarted = true;
            StartEncounterMusic(tracked, isBoss, cat, "combat music re-enabled");
            SuppressVanillaCombatMusic();
            return;
        }

        // Drop stale tracked state so StartEncounter can start a fresh encounter.
        _activeBosses.clear();
        _activeBossIDs.clear();
        _primaryBossFormID = 0;
        _phase2Triggered = false;
        _phase2Deferred = false;
        _combatStartDeferred = false;
        _encounterMusicStarted = false;
        SyncCombatStateFlags();
        _currentBossFormKey.clear();
        _currentBossEditorId.clear();
        _currentBossName.clear();
        _currentCategory.clear();

        auto* target = player->GetActorRuntimeData().currentCombatTarget.get().get();
        if (target && target != player && !target->IsDead() && !target->IsPlayerTeammate()) {
            const bool isBoss = IsBossActor(target) || IsPlayerTransformedWerebeast();
            StartEncounter(target, isBoss);
        }
    }

    // =========================================================================
    // SAVAŞ BAŞLANGICI & BİTİŞİ (TESCombatEvent)
    // =========================================================================
    RE::BSEventNotifyControl MusicDetector::ProcessEvent(
        const RE::TESCombatEvent* a_event,
        RE::BSTEventSource<RE::TESCombatEvent>*) {

        if (!a_event || !UI::Settings.enabled) {
            return RE::BSEventNotifyControl::kContinue;
        }
        if (LoadGate::IsGameLoadingOrSettling()) {
            return RE::BSEventNotifyControl::kContinue;
        }
        std::lock_guard<std::recursive_mutex> lock(_stateMutex);

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return RE::BSEventNotifyControl::kContinue;
        }

        auto* actor = a_event->actor ? a_event->actor->As<RE::Actor>() : nullptr;
        auto* target = a_event->targetActor ? a_event->targetActor->As<RE::Actor>() : nullptr;

        if (!actor || !target) {
            return RE::BSEventNotifyControl::kContinue;
        }

        // Oyuncu bir Boss ile savaşa girdiğinde
        const bool isCombat = (a_event->newState == RE::ACTOR_COMBAT_STATE::kCombat);
        if (isCombat) {
            // Regular enemies usually fire actor=enemy/target=player; handle the
            // player-centric event as well so either direction reaches the same path.
            RE::Actor* enemy = nullptr;
            if (target == player && actor != player) {
                enemy = actor;
            } else if (actor == player && target != player) {
                enemy = target;
            }
            if (enemy) {
                const bool isBoss = IsBossActor(enemy) || IsPlayerTransformedWerebeast();
                StartEncounter(enemy, isBoss);
            }
        }
        // Aktif Boss savaştan çıktığında veya oyuncu kaçtığında
        else if (a_event->newState == RE::ACTOR_COMBAT_STATE::kNone) {
            RemoveEncounterActor(actor->GetFormID());
        }

        return RE::BSEventNotifyControl::kContinue;
    }

    // =========================================================================
    // PHASE 2 CAN YÜZDESİ TAKİBİ (TESHitEvent)
    // =========================================================================
    RE::BSEventNotifyControl MusicDetector::ProcessEvent(
        const RE::TESHitEvent* a_event,
        RE::BSTEventSource<RE::TESHitEvent>*) {

        if (!a_event || !UI::Settings.enabled || !UI::Settings.enablePhase2) {
            return RE::BSEventNotifyControl::kContinue;
        }
        if (LoadGate::IsGameLoadingOrSettling()) {
            return RE::BSEventNotifyControl::kContinue;
        }
        std::lock_guard<std::recursive_mutex> lock(_stateMutex);

        if (_primaryBossFormID == 0 || _phase2Triggered || _phase2Deferred || !a_event->target) {
            return RE::BSEventNotifyControl::kContinue;
        }

        if (a_event->target->GetFormID() != _primaryBossFormID) {
            return RE::BSEventNotifyControl::kContinue;
        }

        auto* boss = a_event->target->As<RE::Actor>();
        if (!boss) {
            return RE::BSEventNotifyControl::kContinue;
        }

        float currentHP = boss->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
        if (boss->IsDead() || currentHP <= 0.0f) {
            RemoveEncounterActor(boss->GetFormID());
            return RE::BSEventNotifyControl::kContinue;
        }

        float maxHP = boss->AsActorValueOwner()->GetPermanentActorValue(RE::ActorValue::kHealth);

        if (maxHP > 0.0f && (currentHP / maxHP) <= UI::Settings.phase2HealthThreshold) {
            if (Audio::AudioEngine::GetSingleton().IsScenePaused()) {
                return RE::BSEventNotifyControl::kContinue;
            }
            if (IsCombatBlockedByExternalMusic()) {
                _phase2Deferred = true;
                return RE::BSEventNotifyControl::kContinue;
            }
            _phase2Triggered = true;
            SuppressVanillaCombatMusic();
            auto phase2 = ResolvePhaseTracks(boss, true);
            if (!phase2.empty()) {
                Audio::AudioEngine::GetSingleton().PlayRandomFromRefs(phase2, UI::Settings.fadeDuration, "Phase2");
            } else {
                // If all phase2 sources empty, keep current phase1 track (no interruption)
            }
        }

        return RE::BSEventNotifyControl::kContinue;
    }

    // =========================================================================
    // BOSS ÖLDÜĞÜNDE MÜZİĞİ BİTİR (TESDeathEvent)
    // =========================================================================
    RE::BSEventNotifyControl MusicDetector::ProcessEvent(
        const RE::TESDeathEvent* a_event,
        RE::BSTEventSource<RE::TESDeathEvent>*) {

        if (!a_event || !a_event->actorDying) {
            return RE::BSEventNotifyControl::kContinue;
        }
        if (LoadGate::IsGameLoadingOrSettling()) {
            return RE::BSEventNotifyControl::kContinue;
        }
        std::lock_guard<std::recursive_mutex> lock(_stateMutex);
        if (_activeBosses.empty()) {
            return RE::BSEventNotifyControl::kContinue;
        }

        RE::FormID dyingId = a_event->actorDying->GetFormID();
        RemoveEncounterActor(dyingId);

        return RE::BSEventNotifyControl::kContinue;
    }

    // =========================================================================
    // OYUN MENÜSÜ AÇILDIĞINDA MÜZİĞİ DURAKLAT (MenuOpenCloseEvent)
    // =========================================================================
    RE::BSEventNotifyControl MusicDetector::ProcessEvent(
        const RE::MenuOpenCloseEvent* a_event,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) {

        if (!a_event) {
            return RE::BSEventNotifyControl::kContinue;
        }
        if (LoadGate::IsGameLoadingOrSettling()) {
            return RE::BSEventNotifyControl::kContinue;
        }
        std::lock_guard<std::recursive_mutex> lock(_stateMutex);

        const std::string_view menuName = a_event->menuName.c_str();

        // Oyun duraklatan menüler açıldığında müziği duraklat
        if (menuName == RE::DialogueMenu::MENU_NAME) {
            Audio::AudioEngine::GetSingleton().SetDialogueOpen(a_event->opening);
        }

        if (menuName == RE::JournalMenu::MENU_NAME ||
            menuName == RE::InventoryMenu::MENU_NAME ||
            menuName == RE::MagicMenu::MENU_NAME ||
            menuName == RE::MapMenu::MENU_NAME ||
            menuName == RE::SleepWaitMenu::MENU_NAME) {

            float fade = (menuName == RE::MapMenu::MENU_NAME) ? 0.2f : UI::Settings.fadeDuration;
            if (a_event->opening) {
                Audio::AudioEngine::GetSingleton().SetPaused(true, fade);
            } else if (!Ambient::AmbientDetector::GetSingleton()->ShouldYieldToExternalMusic()) {
                Audio::AudioEngine::GetSingleton().SetPaused(false, fade);
            }
        }

        // Re-verify vanilla combat suppression whenever a menu closes while DMF
        // combat music is active. Skyrim's music manager can restart vanilla
        // combat tracks when closing the journal, main menu or loading screens.
        if (!a_event->opening) {
            if (UI::Settings.enabled && UI::Settings.enableCombatMusic && UI::Settings.muteVanillaCombat) {
                auto* player = RE::PlayerCharacter::GetSingleton();
                bool dmfCombatActive = IsEncounterActive() ||
                    (Audio::AudioEngine::GetSingleton().IsPlaying() &&
                     !Audio::AudioEngine::GetSingleton().IsCurrentAmbient()) ||
                    (player && player->IsInCombat());
                if (dmfCombatActive) {
                    SuppressVanillaCombatMusic();
                }
            }
        }

        return RE::BSEventNotifyControl::kContinue;
    }

    void MusicDetector::RescanAndSyncCombatNow() {
        std::lock_guard<std::recursive_mutex> lock(_stateMutex);
        if (LoadGate::IsGameLoadingOrSettling()) return;
        ValidateActiveBosses();

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;

        const bool combatMusicEnabled = UI::Settings.enabled && UI::Settings.enableCombatMusic;
        const bool inCombat = player->IsInCombat();
        const bool externalBlocked = IsCombatBlockedByExternalMusic();
        auto& engine = Audio::AudioEngine::GetSingleton();

        if (!inCombat) {
            if (IsEncounterActive() || engine.HasCombatPlayback()) {
                ForceEndEncounter();
            }
            return;
        }

        if (!combatMusicEnabled) return;
        if (externalBlocked) return;

        // Scan nearby loaded actors in active combat with player; pick highest-priority valid target.
        RE::Actor* best = nullptr;
        bool bestBoss = false;
        auto consider = [&](RE::Actor* a) {
            if (!a || a == player || a->IsDead() || a->IsPlayerTeammate()) return;
            if (!a->IsInCombat()) return;
            if (a->IsHostileToActor(player) == false) return;
            const bool isBoss = IsBossActor(a) || IsPlayerTransformedWerebeast();
            if (!best || (isBoss && !bestBoss)) {
                best = a;
                bestBoss = isBoss;
            }
        };
        if (auto* target = player->GetActorRuntimeData().currentCombatTarget.get().get()) {
            consider(target);
        }
        if (!best) {
            if (auto* pl = RE::ProcessLists::GetSingleton()) {
                for (auto& handle : pl->highActorHandles) {
                    auto p = handle.get();
                    consider(p.get());
                    if (bestBoss) break;
                }
            }
        }

        if (!best) {
            // Player flagged in combat but no valid hostile targets found.
            if (IsEncounterActive() || engine.HasCombatPlayback()) {
                ForceEndEncounter();
            }
            return;
        }

        if (_activeBosses.empty() || !engine.IsPlaying() || engine.IsCurrentAmbient()) {
            StartEncounter(best, bestBoss);
            return;
        }

        RevalidateActivePlayback();
    }
}
