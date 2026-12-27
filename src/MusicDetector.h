#pragma once

#include <RE/Skyrim.h>
#include <string>
#include <unordered_set>
#include <vector>

namespace DynamicBossMusic::Combat {

    class MusicDetector :
        public RE::BSTEventSink<RE::TESCombatEvent>,
        public RE::BSTEventSink<RE::TESHitEvent>,
        public RE::BSTEventSink<RE::TESDeathEvent>,
        public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    public:
        static MusicDetector* GetSingleton() {
            static MusicDetector instance;
            return &instance;
        }

        void RegisterEvents();
        bool IsBossActive() const { return !_activeBosses.empty(); }
        void ValidateActiveBosses();
        void ForceEndEncounter();
        void RevalidateActivePlayback();
        void OnCombatMusicSettingChanged();
        void SuppressVanillaCombatMusic();

        // SMF arayüzündeki "Grab Crosshair Target" butonu için yardımcı fonksiyon
        static std::string GetCrosshairTargetName();

        // Olay dinleyicileri
        RE::BSEventNotifyControl ProcessEvent(const RE::TESCombatEvent* a_event, RE::BSTEventSource<RE::TESCombatEvent>*) override;
        RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* a_event, RE::BSTEventSource<RE::TESHitEvent>*) override;
        RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent* a_event, RE::BSTEventSource<RE::TESDeathEvent>*) override;
        RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override;

    private:
        MusicDetector() = default;

        bool IsBossActor(RE::Actor* a_actor) const;
        std::string ResolveCategoryForBoss(RE::Actor* a_actor) const;
        std::vector<std::string> ResolvePhaseTracks(RE::Actor* a_boss, bool phase2) const;
        std::vector<std::string> ResolveRegularCombatTracks(RE::Actor* a_actor) const;
        std::string GetActorFormKey(RE::Actor* a_actor) const;
        std::string GetActorEditorId(RE::Actor* a_actor) const;
        std::string GetBestBossName(RE::Actor* a_actor) const;
        void StartEncounter(RE::Actor* a_actor, bool a_isBoss);
        void StartEncounterMusic(RE::Actor* a_actor, bool a_isBoss, const std::string& a_category, const char* a_trigger);
        void RemoveEncounterActor(RE::FormID a_id);
        void EndEncounter(bool a_suppressVanilla = true);

        // All actors currently tracked as part of the active combat encounter
        // (including regular enemies and bosses).
        std::unordered_set<RE::FormID> _activeBosses;
        // Actual boss actors inside _activeBosses (used for boss priority/phase2).
        std::unordered_set<RE::FormID> _activeBossIDs;
        RE::FormID _primaryBossFormID = 0;
        bool _phase2Triggered = false;
        std::string _currentBossFormKey;
        std::string _currentBossEditorId;
        std::string _currentBossName;
        std::string _currentCategory;
    };
}
