#include "MusicDetector.h"
#include "AudioEngine.h"
#include "AmbientDetector.h"
#include "MenuUI.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <initializer_list>
#include <filesystem>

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

        // 1) JSON/FormID overrides (new) or legacy name overrides
        for (const auto& ov : UI::Overrides) {
            if (!OverrideHasAssignments(ov)) continue;
            if (!formKey.empty() && !ov.formKey.empty() && ov.formKey == formKey) return true;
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

    std::string MusicDetector::ResolveCategoryForBoss(RE::Actor* a_actor) const {
        if (!a_actor) return "General";
        std::string actorName = GetBestBossName(a_actor);
        std::string formKey = GetActorFormKey(a_actor);
        std::string editorId = GetActorEditorId(a_actor);
        std::string lowerName = ToLower(actorName);
        std::string lowerEdid = ToLower(editorId);

        // 1) JSON override by FormID/name (legacy compat: assignedCategory)
        for (const auto& ov : UI::Overrides) {
            if (!OverrideHasAssignments(ov)) continue;
            bool match = (!formKey.empty() && !ov.formKey.empty() && ov.formKey == formKey)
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
        if (ContainsAny(lowerEdid, {"giant","troll","werewolf","werebear"})) return "GiantsTrolls";

        // Civil war (rough heuristic by editorID/faction name keywords)
        if (ContainsAny(lowerEdid, {"imperial","stormcloak","sonsoldier","cw"})) {
            // avoid false positives where possible; only NPCs
            if (isNPC) return "CivilWar";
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
                out.push_back(nr);
            }
            if (!out.empty()) return true;
            return false;
        };

        // 1) JSON override by FormID/name
        for (const auto& ov : UI::Overrides) {
            if (!OverrideHasAssignments(ov)) continue;
            bool match = (!formKey.empty() && !ov.formKey.empty() && ov.formKey == formKey)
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
                    auto catRefs = Audio::AudioEngine::GetSingleton().GetTrackRefsForCategory(ov.assignedCategory);
                    if (addValidRefs(catRefs, ov.assignedCategory)) return out;
                }
            }
        }

        // 2) UniqueBoss folder
        auto tryUnique = [&](const std::string& keyName) -> bool {
            if (keyName.empty()) return false;
            std::string base = "UniqueBoss:" + keyName;
            std::string cat = phase2 ? ("UniqueBossPhase2:" + keyName) : base;
            auto refs = Audio::AudioEngine::GetSingleton().GetTrackRefsForCategory(cat);
            return addValidRefs(refs, cat);
        };
        if (tryUnique(editorId)) return out;
        if (tryUnique(actorName)) return out;

        // 3) Category/fallback chain
        std::string cat = ResolveCategoryForBoss(a_boss);
        auto hasCat = [&](const std::string& c) { return Audio::AudioEngine::GetSingleton().HasTracksForCategory(c); };

        std::vector<std::string> chain;
        if (phase2) {
            // per-boss phase2 folders handled above; global phase2 pool
            chain = {"Phase2"};
        } else {
            if (cat.rfind("UniqueBoss:", 0) == 0) {
                chain = {cat, "Bosses", "General", "GeneralBoss"};
            } else if (cat == "LegendaryDragons") {
                chain = {"LegendaryDragons", "Dragons", "Bosses", "General", "GeneralBoss"};
            } else if (cat == "Dragons") {
                chain = {"Dragons", "Bosses", "General", "GeneralBoss"};
            } else if (cat == "Bosses" || cat == "NPCs" || cat == "Creatures" || cat == "Animals" || cat == "CivilWar" ||
                       cat == "Vampires" || cat == "Undead" || cat == "Daedra" || cat == "Dwarven" || cat == "Falmer" ||
                       cat == "Ghosts" || cat == "Spriggans" || cat == "GiantsTrolls") {
                // if empty, bosses (if boss context) or general
                chain = {cat, "Bosses", "General", "GeneralBoss"};
            } else {
                chain = {cat, "General", "GeneralBoss"};
            }
        }

        for (const auto& c : chain) {
            if (!hasCat(c)) continue;
            auto refs = Audio::AudioEngine::GetSingleton().GetTrackRefsForCategory(c);
            if (addValidRefs(refs, c)) return out;
        }
        return out;
    }

    void MusicDetector::SuppressVanillaCombatMusic() {
        if (!UI::Settings.muteVanillaCombat) {
            return;
        }

        // Skyrim'in varsayılan savaş müziklerini sustur
        if (auto* dataHandler = RE::TESDataHandler::GetSingleton()) {
            for (auto* musicType : dataHandler->GetFormArray<RE::BGSMusicType>()) {
                if (!musicType) continue;
                const char* edid = musicType->GetFormEditorID();
                std::string id = edid ? edid : "";
                if (id.find("Combat") != std::string::npos || id.find("Boss") != std::string::npos) {
                    musicType->DoFinish(true);
                }
            }
        }
    }

    void MusicDetector::StartBossEncounter(RE::Actor* a_boss) {
        if (!UI::Settings.enabled || !UI::Settings.enableCombatMusic || !a_boss) {
            return;
        }
        if (Audio::AudioEngine::GetSingleton().IsScenePaused()) {
            return;
        }

        RE::FormID id = a_boss->GetFormID();
        bool wasEmpty = _activeBosses.empty();
        _activeBosses.insert(id);
        if (_primaryBossFormID == 0) _primaryBossFormID = id;

        if (!wasEmpty) {
            return; // already playing boss music
        }

        _phase2Triggered = false;
        _currentBossFormKey = GetActorFormKey(a_boss);
        _currentBossEditorId = GetActorEditorId(a_boss);
        _currentBossName = GetBestBossName(a_boss);
        _currentCategory = ResolveCategoryForBoss(a_boss);

        SuppressVanillaCombatMusic();
        Ambient::AmbientDetector::GetSingleton()->OnBossStart();

        auto refs = ResolvePhaseTracks(a_boss, false);
        if (!refs.empty()) {
            Audio::AudioEngine::GetSingleton().PlayRandomFromRefs(refs, UI::Settings.combatAmbientFadeDuration, _currentCategory);
        } else {
            // Fallback by category chain names (already resolved, but keep safe)
            Audio::AudioEngine::GetSingleton().PlayRandomFromCategories({_currentCategory, "Bosses", "General", "GeneralBoss"}, UI::Settings.combatAmbientFadeDuration);
        }
    }

    void MusicDetector::EndBossEncounter() {
        _activeBosses.clear();
        _primaryBossFormID = 0;
        _phase2Triggered = false;
        _currentBossFormKey.clear();
        _currentBossEditorId.clear();
        _currentBossName.clear();
        _currentCategory.clear();
        SuppressVanillaCombatMusic();
        Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);

        Ambient::AmbientDetector::GetSingleton()->ResetState();
    }

    void MusicDetector::ValidateActiveBosses() {
        bool changed = false;
        std::vector<RE::FormID> toRemove;
        for (auto id : _activeBosses) {
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(id);
            if (!actor || actor->IsDead() || !actor->IsInCombat()) {
                toRemove.push_back(id);
                changed = true;
            }
        }
        for (auto id : toRemove) _activeBosses.erase(id);
        if (changed && _primaryBossFormID != 0 && _activeBosses.find(_primaryBossFormID) == _activeBosses.end()) {
            _primaryBossFormID = _activeBosses.empty() ? 0 : *_activeBosses.begin();
        }
        if (_activeBosses.empty() && changed) {
            EndBossEncounter();
        }
        // Safety: if no active bosses and ambient disabled, ensure music stops
        if (_activeBosses.empty() && !UI::Settings.enableAmbient && Audio::AudioEngine::GetSingleton().IsPlaying()) {
            Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
        }
    }

    void MusicDetector::ForceEndEncounter() {
        _activeBosses.clear();
        _primaryBossFormID = 0;
        _phase2Triggered = false;
        Audio::AudioEngine::GetSingleton().Stop(UI::Settings.combatAmbientFadeDuration);
        Ambient::AmbientDetector::GetSingleton()->ResetState();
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
        if (target == player && a_event->newState == RE::ACTOR_COMBAT_STATE::kCombat) {
            if (IsBossActor(actor)) {
                StartBossEncounter(actor);
            }
        }
        // Aktif Boss savaştan çıktığında veya oyuncu kaçtığında
        else if (_activeBosses.count(actor->GetFormID()) && a_event->newState == RE::ACTOR_COMBAT_STATE::kNone) {
            _activeBosses.erase(actor->GetFormID());
            if (_primaryBossFormID == actor->GetFormID()) {
                _primaryBossFormID = _activeBosses.empty() ? 0 : *_activeBosses.begin();
            }
            if (_activeBosses.empty()) {
                EndBossEncounter();
            }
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

        if (_primaryBossFormID == 0 || _phase2Triggered || !a_event->target) {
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
            RE::FormID id = boss->GetFormID();
            if (_activeBosses.count(id)) {
                _activeBosses.erase(id);
                if (_primaryBossFormID == id) {
                    _primaryBossFormID = _activeBosses.empty() ? 0 : *_activeBosses.begin();
                }
                if (_activeBosses.empty()) {
                    EndBossEncounter();
                }
            }
            return RE::BSEventNotifyControl::kContinue;
        }

        float maxHP = boss->AsActorValueOwner()->GetPermanentActorValue(RE::ActorValue::kHealth);

        if (maxHP > 0.0f && (currentHP / maxHP) <= UI::Settings.phase2HealthThreshold) {
            if (Audio::AudioEngine::GetSingleton().IsScenePaused()) {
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

        if (!a_event || !a_event->actorDying || _activeBosses.empty()) {
            return RE::BSEventNotifyControl::kContinue;
        }

        RE::FormID dyingId = a_event->actorDying->GetFormID();
        if (_activeBosses.count(dyingId)) {
            _activeBosses.erase(dyingId);
            if (_primaryBossFormID == dyingId) {
                _primaryBossFormID = _activeBosses.empty() ? 0 : *_activeBosses.begin();
            }
            if (_activeBosses.empty()) {
                EndBossEncounter();
            }
        }

        return RE::BSEventNotifyControl::kContinue;
    }

    // =========================================================================
    // OYUN MENÜSÜ AÇILDIĞINDA MÜZİĞİ DURAKLAT (MenuOpenCloseEvent)
    // =========================================================================
    RE::BSEventNotifyControl MusicDetector::ProcessEvent(
        const RE::MenuOpenCloseEvent* a_event,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) {

        if (!a_event || !Audio::AudioEngine::GetSingleton().IsPlaying()) {
            return RE::BSEventNotifyControl::kContinue;
        }

        // Oyun duraklatan menüler açıldığında müziği duraklat
        if (a_event->menuName == RE::DialogueMenu::MENU_NAME) {
            Audio::AudioEngine::GetSingleton().SetDialogueOpen(a_event->opening);
        }

        if (a_event->menuName == RE::JournalMenu::MENU_NAME ||
            a_event->menuName == RE::InventoryMenu::MENU_NAME ||
            a_event->menuName == RE::MagicMenu::MENU_NAME ||
            a_event->menuName == RE::MapMenu::MENU_NAME ||
            a_event->menuName == RE::SleepWaitMenu::MENU_NAME) {

            float fade = (a_event->menuName == RE::MapMenu::MENU_NAME) ? 0.2f : UI::Settings.fadeDuration;
            Audio::AudioEngine::GetSingleton().SetPaused(a_event->opening, fade);
        }

        return RE::BSEventNotifyControl::kContinue;
    }
}
