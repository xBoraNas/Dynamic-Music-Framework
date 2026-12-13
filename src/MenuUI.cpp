#include "MenuUI.h"
#include "AudioEngine.h"
#include "MusicDetector.h"
#include "AmbientDetector.h"
#include "ConfigManager.h"
#include "SKSEMCP/utils.hpp"

#include <RE/Skyrim.h>

#include <cstring>
#include <cstdio>
#include <algorithm>
#include <cctype>
#include <filesystem>

namespace DynamicBossMusic::UI {
    using ImVec2 = ImGuiMCP::ImVec2;
    using ImVec4 = ImGuiMCP::ImVec4;
    

    void RegisterMenu() {
        if (!SKSEMenuFramework::IsInstalled()) {
            return;
        }

        SKSEMenuFramework::SetSection("Dynamic Music Framework");
        SKSEMenuFramework::AddSectionItem("Settings & Audio", RenderMainMenu);
    }

    void __stdcall RenderMainMenu() {
        if (ImGuiMCP::Checkbox("Enable Dynamic Music Framework", &Settings.enabled)) {
            if (!Settings.enabled) {
                Combat::MusicDetector::GetSingleton()->ForceEndEncounter();
                Ambient::AmbientDetector::GetSingleton()->StopCurrent();
                Ambient::AmbientDetector::GetSingleton()->ResetState();
                Ambient::AmbientDetector::GetSingleton()->ResetOStimSceneState();
                Audio::AudioEngine::GetSingleton().ResetScenePause();
                Audio::AudioEngine::GetSingleton().Stop(Settings.fadeDuration);
            } else {
                Ambient::AmbientDetector::GetSingleton()->NotifySettingChanged();
                Config::Save();
            }
        }
        if (ImGuiMCP::Checkbox("Enable Combat Music", &Settings.enableCombatMusic)) {
            if (!Settings.enableCombatMusic) Audio::AudioEngine::GetSingleton().Stop(UI::Settings.fadeDuration);
            Config::Save();
        }
        if (ImGuiMCP::Checkbox("Enable Ambient/Zone Music", &Settings.enableAmbient)) {
            Ambient::AmbientDetector::GetSingleton()->NotifySettingChanged();
            Config::Save();
        }
        ImGuiMCP::SameLine();
        ImGuiMCP::TextDisabled("(?)");
        if (ImGuiMCP::IsItemHovered()) {
            ImGuiMCP::SetTooltip("Automatically plays custom boss/ambient music from Data/Music/DynamicMusic/");
        }

        ImGuiMCP::Separator();

        if (!Settings.enabled) {
            ImGuiMCP::BeginDisabled();
        }

        if (ImGuiMCP::BeginTabBar("DynamicBossTabs")) {

            // =================================================================
            // SEKME 1: GENERAL & AUDIO
            // =================================================================
            if (ImGuiMCP::BeginTabItem("General & Audio")) {
                ImGuiMCP::Spacing();
                ImGuiMCP::TextColored(ImVec4(0.95f, 0.65f, 0.20f, 1.0f), "Audio Controls");

                if (ImGuiMCP::SliderFloat("Master Volume", &Settings.masterVolume, 0.0f, 1.0f, "%.2f")) {
                    Audio::AudioEngine::GetSingleton().SetMasterVolume(Settings.masterVolume);
                }

                ImGuiMCP::SliderFloat("Fade In / Out (sec)", &Settings.fadeDuration, 0.0f, 5.0f, "%.1f s");
                ImGuiMCP::SliderFloat("Combat <-> Ambient Fade (sec)", &Settings.combatAmbientFadeDuration, 0.0f, 5.0f, "%.1f s");
                ImGuiMCP::Checkbox("Mute Vanilla Skyrim Combat Music", &Settings.muteVanillaCombat);
                ImGuiMCP::Checkbox("Shuffle Tracks in Category", &Settings.randomizeTracks);
                if (OStimInstalled) {
                    if (ImGuiMCP::Checkbox("Auto-Pause During OStim Scenes", &Settings.autoPauseOStim)) {
                        Config::Save();
                        // If disabled mid-scene, AmbientDetector will resume on next tick; also request immediate check.
                        Ambient::AmbientDetector::GetSingleton()->NotifySettingChanged();
                    }
                    if (ImGuiMCP::IsItemHovered()) {
                        ImGuiMCP::SetTooltip("Automatically fades out and pauses custom music while an OStim scene is active, then resumes afterward.");
                    }
                }

                ImGuiMCP::Spacing();
                ImGuiMCP::Separator();
                ImGuiMCP::Spacing();

                ImGuiMCP::TextColored(ImVec4(0.95f, 0.30f, 0.30f, 1.0f), "Phase 2 (Climax Transition)");
                ImGuiMCP::Checkbox("Enable Phase 2 Music Switch", &Settings.enablePhase2);
                if (Settings.enablePhase2) {
                    float thresholdPct = Settings.phase2HealthThreshold * 100.0f;
                    if (ImGuiMCP::SliderFloat("Trigger at Boss HP %", &thresholdPct, 10.0f, 80.0f, "%.0f%%")) {
                        Settings.phase2HealthThreshold = thresholdPct / 100.0f;
                    }
                }

                ImGuiMCP::Spacing();
                ImGuiMCP::Separator();
                ImGuiMCP::Spacing();

                ImGuiMCP::TextColored(ImVec4(0.40f, 0.80f, 1.0f, 1.0f), "Live Preview Player");
                ImGuiMCP::Text("Now Playing: %s", CurrentlyPlayingTrack.c_str());

                if (ImGuiMCP::Button("Play Test Track")) {
                    Audio::AudioEngine::GetSingleton().PlayRandomFromCategory(SelectedCategory, 0.5f);
                }
                ImGuiMCP::SameLine();
                if (ImGuiMCP::Button("Stop Audio")) {
                    Audio::AudioEngine::GetSingleton().Stop(0.5f);
                }

                ImGuiMCP::Spacing();
                ImGuiMCP::Separator();
                if (ImGuiMCP::Button("Save Settings")) {
                    Config::Save();
                }

                ImGuiMCP::EndTabItem();
            }

            // =================================================================
            // SEKME 2: CATEGORIES & TRACKS
            // =================================================================
            if (ImGuiMCP::BeginTabItem("Categories & Tracks")) {
                ImGuiMCP::Spacing();
                if (ImGuiMCP::Button("Rescan Music Folders")) {
                    Audio::AudioEngine::GetSingleton().ScanDirectories();
                }
                ImGuiMCP::SameLine();
                ImGuiMCP::TextDisabled("Root: Data/Music/DynamicMusic (MO2 VFS-safe)");

                ImGuiMCP::Spacing();
                if (ImGuiMCP::BeginTabBar("CatTypeTabs")) {
                    auto renderCategoryList = [&](bool ambientTab) {
                        if (ImGuiMCP::BeginChild(ambientTab ? "AmbientCatList" : "CombatCatList", ImVec2(220, 340), true)) {
                            for (const auto& cat : Categories) {
                                bool isAmbient = (cat == "Inns" || cat == "Cities" || cat == "Shops" || cat == "Dungeons" || cat == "Towns" || cat == "Exploration");
                                bool isLibrary = (cat == "Library");
                                if (ambientTab) {
                                    if (!(isAmbient)) continue;
                                } else {
                                    if (isAmbient || isLibrary) continue;
                                }
                                bool isSelected = (SelectedCategory == cat);
                                if (ImGuiMCP::Selectable(cat.c_str(), isSelected)) SelectedCategory = cat;
                            }
                            ImGuiMCP::EndChild();
                        }
                        ImGuiMCP::SameLine();
                        if (ImGuiMCP::BeginChild(ambientTab ? "AmbientTrackList" : "CombatTrackList", ImVec2(0, 340), true)) {
                            ImGuiMCP::Text("Tracks in [%s]:", SelectedCategory.c_str());
                            ImGuiMCP::Separator();
                            auto& tracks = CategoryTracks[SelectedCategory];
                            if (tracks.empty()) ImGuiMCP::TextDisabled("No audio files found (.mp3, .wav, .ogg, .flac)");
                            else for (const auto& track : tracks) {
                                std::string key = SelectedCategory + "|" + track;
                                bool enabled = (UI::DisabledTracks.count(key) == 0);
                                std::string label = "##chk_" + key;
                                if (ImGuiMCP::Checkbox(label.c_str(), &enabled)) {
                                    if (enabled) UI::DisabledTracks.erase(key);
                                    else UI::DisabledTracks.insert(key);
                                    Config::Save();
                                    if (!enabled && Audio::AudioEngine::GetSingleton().GetCurrentTrackName() == std::filesystem::path(track).filename().string()) {
                                        Audio::AudioEngine::GetSingleton().Stop(UI::Settings.fadeDuration);
                                    }
                                }
                                ImGuiMCP::SameLine();
                                ImGuiMCP::Text("%s", track.c_str());
                                ImGuiMCP::SameLine(ImGuiMCP::GetWindowWidth() - 90);
                                std::string btnLabel = "Play##" + key;
                                if (ImGuiMCP::SmallButton(btnLabel.c_str())) {
                                    std::string fullPath = Audio::AudioEngine::GetSingleton().GetTrackFullPath(SelectedCategory, track);
                                    if (fullPath.empty()) fullPath = track;
                                    Audio::AudioEngine::GetSingleton().PlayFile(fullPath, std::filesystem::path(track).filename().string(), 0.3f);
                                }
                            }
                            int sharedAssigned = 0;
                            for (const auto& entry : UI::LibraryAssignments) {
                                if (std::find(entry.second.begin(), entry.second.end(), SelectedCategory) != entry.second.end()) ++sharedAssigned;
                            }
                            if (sharedAssigned > 0) {
                                ImGuiMCP::Separator();
                                ImGuiMCP::TextDisabled("%d shared Library track(s) also rotate here (manage in Shared Library).", sharedAssigned);
                            }
                            ImGuiMCP::EndChild();
                        }
                    };

                    if (ImGuiMCP::BeginTabItem("Combat")) {
                        renderCategoryList(false);
                        ImGuiMCP::EndTabItem();
                    }
                    if (ImGuiMCP::BeginTabItem("Ambient / World")) {
                        renderCategoryList(true);
                        ImGuiMCP::EndTabItem();
                    }
                    ImGuiMCP::EndTabBar();
                }
                ImGuiMCP::EndTabItem();
            }

            // =================================================================
            // SHARED LIBRARY (one file, many zones/categories)
            // =================================================================
            if (ImGuiMCP::BeginTabItem("Shared Library")) {
                ImGuiMCP::Spacing();
                ImGuiMCP::TextWrapped("Tracks in Data/Music/DynamicMusic/Library are shared. Use 'Send to...' to add a track to one or more zones/categories. The file is not copied; it simply joins that category's rotation.");
                ImGuiMCP::Spacing();
                if (ImGuiMCP::Button("Rescan Music Folders")) {
                    Audio::AudioEngine::GetSingleton().ScanDirectories();
                }
                ImGuiMCP::SameLine();
                ImGuiMCP::TextDisabled("Library root: Data/Music/DynamicMusic/Library");
                ImGuiMCP::Spacing();

                auto isWorldCategory = [](const std::string& c) {
                    return c == "Inns" || c == "Cities" || c == "Shops" ||
                           c == "Dungeons" || c == "Towns" || c == "Exploration";
                };
                auto toggleAssignment = [](const std::string& trackRef, const std::string& category) {
                    UI::ToggleLibraryAssignment(trackRef, category);
                    Config::Save();
                };

                auto& libTracks = UI::CategoryTracks["Library"];
                if (libTracks.empty()) {
                    ImGuiMCP::TextDisabled("No audio files found in Library/ (.mp3, .wav, .ogg, .flac).");
                    ImGuiMCP::TextDisabled("Put files in Data/Music/DynamicMusic/Library and click Rescan Music Folders.");
                } else {
                    static char libFilter[128] = "";
                    ImGuiMCP::InputTextWithHint("##LibFilter", "Filter shared tracks...", libFilter, sizeof(libFilter));
                    ImGuiMCP::Text("%d shared track(s)", (int)libTracks.size());
                    if (ImGuiMCP::BeginChild("LibraryTrackList", ImVec2(0, 430), true)) {
                        std::string lf = libFilter;
                        std::transform(lf.begin(), lf.end(), lf.begin(), [](unsigned char c){ return (char)std::tolower(c); });
                        for (const auto& track : libTracks) {
                            std::string trackLower = track;
                            std::transform(trackLower.begin(), trackLower.end(), trackLower.begin(), [](unsigned char c){ return (char)std::tolower(c); });
                            if (!lf.empty() && trackLower.find(lf) == std::string::npos) continue;

                            std::string key = "Library|" + track;
                            bool enabled = (UI::DisabledTracks.count(key) == 0);
                            if (ImGuiMCP::Checkbox(("##libchk_" + key).c_str(), &enabled)) {
                                if (enabled) UI::DisabledTracks.erase(key);
                                else UI::DisabledTracks.insert(key);
                                Config::Save();
                                if (!enabled && Audio::AudioEngine::GetSingleton().GetCurrentTrackName() == std::filesystem::path(track).filename().string()) {
                                    Audio::AudioEngine::GetSingleton().Stop(UI::Settings.fadeDuration);
                                }
                            }
                            ImGuiMCP::SameLine();
                            ImGuiMCP::Text("%s", track.c_str());

                            ImGuiMCP::SameLine(ImGuiMCP::GetWindowWidth() - 360);

                            std::string playLabel = "Play##libplay_" + key;
                            if (ImGuiMCP::SmallButton(playLabel.c_str())) {
                                std::string fullPath = Audio::AudioEngine::GetSingleton().GetTrackFullPath("Library", track);
                                if (fullPath.empty()) fullPath = track;
                                Audio::AudioEngine::GetSingleton().PlayFile(fullPath, std::filesystem::path(track).filename().string(), 0.3f);
                            }
                            ImGuiMCP::SameLine();

                            auto assigned = UI::LibraryAssignments.find(track);
                            std::string preview = "Send to...";
                            if (assigned != UI::LibraryAssignments.end() && !assigned->second.empty()) {
                                preview.clear();
                                size_t shown = 0;
                                for (const auto& cat : assigned->second) {
                                    if (shown >= 2) {
                                        preview += " +" + std::to_string(assigned->second.size() - 2);
                                        break;
                                    }
                                    if (shown > 0) preview += ", ";
                                    preview += cat;
                                    ++shown;
                                }
                            }

                            ImGuiMCP::PushID(track.c_str());
                            if (ImGuiMCP::BeginCombo("Send to...", preview.c_str())) {
                                ImGuiMCP::TextDisabled("World / Ambient");
                                for (const auto& cat : UI::Categories) {
                                    if (!isWorldCategory(cat)) continue;
                                    bool selected = UI::IsLibraryAssignedTo(track, cat);
                                    std::string label = cat + (selected ? "  (assigned)" : "");
                                    if (ImGuiMCP::Selectable(label.c_str(), selected)) toggleAssignment(track, cat);
                                }
                                ImGuiMCP::Separator();
                                ImGuiMCP::TextDisabled("Combat");
                                for (const auto& cat : UI::Categories) {
                                    if (cat == "Library" || cat == "GeneralBoss" || isWorldCategory(cat)) continue;
                                    bool selected = UI::IsLibraryAssignedTo(track, cat);
                                    std::string label = cat + (selected ? "  (assigned)" : "");
                                    if (ImGuiMCP::Selectable(label.c_str(), selected)) toggleAssignment(track, cat);
                                }
                                ImGuiMCP::EndCombo();
                            }
                            ImGuiMCP::PopID();
                        }
                        ImGuiMCP::EndChild();
                    }
                    ImGuiMCP::Spacing();
                    ImGuiMCP::TextDisabled("Tip: open 'Send to...' again and click an assigned category to remove it.");
                    if (ImGuiMCP::Button("Stop Preview")) {
                        Audio::AudioEngine::GetSingleton().Stop(0.2f);
                    }
                }

                ImGuiMCP::EndTabItem();
            }

            // =================================================================
            // BOSS & NPC ASSIGNMENTS (zero-copy JSON overrides)
            // =================================================================
            if (ImGuiMCP::BeginTabItem("Boss & NPC Assignments")) {
                ImGuiMCP::Spacing();
                ImGuiMCP::TextWrapped("Assign Phase 1 / Phase 2 tracks to specific NPCs/bosses by FormID. Tracks are referenced by relative path (no file duplication).");
                ImGuiMCP::Spacing();

                static char searchBuf[256] = "";
                if (BossSearchText.size() >= sizeof(searchBuf)) BossSearchText.resize(sizeof(searchBuf)-1);
                std::strncpy(searchBuf, BossSearchText.c_str(), sizeof(searchBuf)-1);
                searchBuf[sizeof(searchBuf)-1] = '\0';
                if (ImGuiMCP::InputTextWithHint("##BossSearch", "Search by Name, EditorID, or FormID...", searchBuf, sizeof(searchBuf))) {
                    BossSearchText = searchBuf;
                }
                ImGuiMCP::SameLine();
                ImGuiMCP::Checkbox("Show All NPCs", &BossShowAllNPCs);
                if (ImGuiMCP::IsItemHovered()) {
                    ImGuiMCP::SetTooltip("Named NPCs are always listed. Enable this to also include records that have no name and no EditorID (internal/template records).");
                }

                if (ImGuiMCP::Button("Select Current Target / Nearby Boss")) {
                    RE::Actor* target = nullptr;
                    if (auto* crosshair = RE::CrosshairPickData::GetSingleton()) {
                        if (auto ref = crosshair->targetActor.get()) {
                            target = ref->As<RE::Actor>();
                        }
                    }
                    if (!target) {
                        // fallback: player's current combat target
                        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                            auto handle = player->GetActorRuntimeData().currentCombatTarget;
                            if (auto t = handle.get()) {
                                target = t->As<RE::Actor>();
                            }
                        }
                    }
                    if (target) {
                        auto* base = target->GetActorBase();
                        RE::TESForm* form = base ? static_cast<RE::TESForm*>(base) : static_cast<RE::TESForm*>(target);
                        const char* nm = target->GetName();
                        const char* ed = base ? base->GetFormEditorID() : target->GetFormEditorID();
                        SelectedBossName = (nm && nm[0]) ? nm : ((ed && ed[0]) ? ed : "");
                        SelectedBossEditorId = (ed && ed[0]) ? ed : "";
                        if (form && form->GetFile(0)) {
                            auto* file = form->GetFile(0);
                            std::uint32_t raw = form->GetFormID();
                            std::uint32_t local = raw & 0x00FFFFFFu;
                            if ((raw & 0xFE000000u) == 0xFE000000u) local = raw & 0x00000FFFu;
                            char fk[128];
                            std::snprintf(fk, sizeof(fk), "0x%08X~%s", local, file->fileName);
                            SelectedBossFormKey = fk;
                        }
                    }
                }
                ImGuiMCP::SameLine();
                if (ImGuiMCP::Button("Rescan Tracks")) {
                    Audio::AudioEngine::GetSingleton().ScanDirectories();
                }

                // NPC list (filtered)
                static std::vector<std::pair<std::string, std::string>> npcCache; // label, formKey
                static bool npcCacheBuilt = false;
                static bool npcCacheShowAll = BossShowAllNPCs;
                if (!npcCacheBuilt || npcCacheShowAll != BossShowAllNPCs) {
                    npcCacheBuilt = true;
                    npcCacheShowAll = BossShowAllNPCs;
                    npcCache.clear();
                    if (auto* dh = RE::TESDataHandler::GetSingleton()) {
                        auto& npcs = dh->GetFormArray<RE::TESNPC>();
                        npcCache.reserve(std::min<size_t>(npcs.size(), 5000));
                        for (auto* npc : npcs) {
                            if (!npc) continue;
                            const char* ed = npc->GetFormEditorID();
                            const char* nm = npc->GetName();
                            std::string editorId = ed ? ed : "";
                            std::string name = nm ? nm : "";
                            if (!BossShowAllNPCs && name.empty() && editorId.empty()) continue;
                            auto* file = npc->GetFile(0);
                            if (!file) continue;
                            std::uint32_t raw = npc->GetFormID();
                            std::uint32_t local = raw & 0x00FFFFFFu;
                            if ((raw & 0xFE000000u) == 0xFE000000u) local = raw & 0x00000FFFu;
                            char fk[128];
                            std::snprintf(fk, sizeof(fk), "0x%08X~%s", local, file->fileName);
                            std::string label = (name.empty() ? std::string("<Unnamed>") : name) + " | " + (editorId.empty() ? std::string("-") : editorId) + " | " + fk;
                            npcCache.emplace_back(label, std::string(fk));
                        }
                        std::sort(npcCache.begin(), npcCache.end(), [](auto& a, auto& b){ return a.first < b.first; });
                        if (npcCache.size() > 6000) npcCache.resize(6000);
                    }
                }
                ImGuiMCP::SameLine();
                if (ImGuiMCP::SmallButton("Rebuild NPC List")) { npcCacheBuilt = false; }

                std::string filter = BossSearchText;
                std::transform(filter.begin(), filter.end(), filter.begin(), [](unsigned char c){ return (char)std::tolower(c); });
                if (ImGuiMCP::BeginChild("NPCList", ImVec2(420, 260), true)) {
                    int shown = 0;
                    for (const auto& it : npcCache) {
                        std::string hay = it.first;
                        std::string hayLower = hay;
                        std::transform(hayLower.begin(), hayLower.end(), hayLower.begin(), [](unsigned char c){ return (char)std::tolower(c); });
                        if (!filter.empty() && hayLower.find(filter) == std::string::npos) continue;
                        bool sel = (SelectedBossFormKey == it.second);
                        if (ImGuiMCP::Selectable(hay.c_str(), sel)) {
                            SelectedBossFormKey = it.second;
                            // parse name/editorId from label best-effort
                            auto p1 = hay.find(" | ");
                            auto p2 = (p1 == std::string::npos) ? std::string::npos : hay.find(" | ", p1 + 3);
                            SelectedBossName = (p1 == std::string::npos) ? hay : hay.substr(0, p1);
                            SelectedBossEditorId = (p1 == std::string::npos || p2 == std::string::npos) ? "" : hay.substr(p1 + 3, p2 - (p1 + 3));
                        }
                        if (++shown >= 300) { ImGuiMCP::TextDisabled("... refine search ..."); break; }
                    }
                    if (shown == 0) ImGuiMCP::TextDisabled("No NPC matches.");
                    ImGuiMCP::EndChild();
                }

                ImGuiMCP::SameLine();
                if (ImGuiMCP::BeginChild("BossAssignPanel", ImVec2(0, 260), true)) {
                    ImGuiMCP::Text("Selected: %s", SelectedBossName.empty() ? "<none>" : SelectedBossName.c_str());
                    ImGuiMCP::TextDisabled("EditorID: %s", SelectedBossEditorId.empty() ? "-" : SelectedBossEditorId.c_str());
                    ImGuiMCP::TextDisabled("FormKey:  %s", SelectedBossFormKey.empty() ? "-" : SelectedBossFormKey.c_str());

                    if (!SelectedBossFormKey.empty()) {
                        // find or create override
                        UI::BossMusicOverride* ov = nullptr;
                        for (auto& o : UI::Overrides) { if (o.formKey == SelectedBossFormKey) { ov = &o; break; } }
                        if (!ov) {
                            UI::BossMusicOverride novo;
                            novo.formKey = SelectedBossFormKey;
                            novo.name = SelectedBossName;
                            novo.editorId = SelectedBossEditorId;
                            UI::Overrides.push_back(std::move(novo));
                            ov = &UI::Overrides.back();
                        } else {
                            if (!SelectedBossName.empty()) ov->name = SelectedBossName;
                            if (!SelectedBossEditorId.empty()) ov->editorId = SelectedBossEditorId;
                        }

                        auto allRefs = Audio::AudioEngine::GetSingleton().GetAllTrackRefs();
                        static char trackFilter[128] = "";
                        ImGuiMCP::InputTextWithHint("##TrackFilter", "Filter tracks...", trackFilter, sizeof(trackFilter));
                        std::string tf = trackFilter; std::transform(tf.begin(), tf.end(), tf.begin(), [](unsigned char c){ return (char)std::tolower(c); });

                        auto drawTrackList = [&](const char* label, std::vector<std::string>& refs) {
                            ImGuiMCP::Separator();
                            ImGuiMCP::Text("%s (%d)", label, (int)refs.size());
                            if (ImGuiMCP::BeginChild(label, ImVec2(0, 95), true)) {
                                for (const auto& r : allRefs) {
                                    std::string rLower = r; std::transform(rLower.begin(), rLower.end(), rLower.begin(), [](unsigned char c){ return (char)std::tolower(c); });
                                    if (!tf.empty() && rLower.find(tf) == std::string::npos) continue;
                                    bool checked = std::find(refs.begin(), refs.end(), r) != refs.end();
                                    std::string chk = std::string("##") + label + "_" + r;
                                    if (ImGuiMCP::Checkbox(chk.c_str(), &checked)) {
                                        if (checked) { if (std::find(refs.begin(), refs.end(), r) == refs.end()) refs.push_back(r); }
                                        else { refs.erase(std::remove(refs.begin(), refs.end(), r), refs.end()); }
                                        Config::Save();
                                    }
                                    ImGuiMCP::SameLine();
                                    ImGuiMCP::Text("%s", r.c_str());
                                    ImGuiMCP::SameLine(ImGuiMCP::GetWindowWidth() - 90);
                                    std::string playBtn = std::string("Play##") + label + "_" + r;
                                    if (ImGuiMCP::SmallButton(playBtn.c_str())) {
                                        Audio::AudioEngine::GetSingleton().PlayFile(r, std::filesystem::path(r).filename().string(), 0.2f);
                                    }
                                }
                                ImGuiMCP::EndChild();
                            }
                        };

                        drawTrackList("Phase 1 Tracks", ov->phase1);
                        drawTrackList("Phase 2 Tracks", ov->phase2);

                        if (ImGuiMCP::Button("Save Overrides")) { Config::Save(); }
                        ImGuiMCP::SameLine();
                        if (ImGuiMCP::Button("Clear Override for Selected NPC")) {
                            UI::Overrides.erase(std::remove_if(UI::Overrides.begin(), UI::Overrides.end(), [&](const UI::BossMusicOverride& o){ return o.formKey == SelectedBossFormKey; }), UI::Overrides.end());
                            Config::Save();
                        }
                        ImGuiMCP::SameLine();
                        if (ImGuiMCP::Button("Stop Preview")) {
                            Audio::AudioEngine::GetSingleton().Stop(0.2f);
                        }
                    } else {
                        ImGuiMCP::TextDisabled("Select an NPC/boss to assign tracks.");
                    }
                    ImGuiMCP::EndChild();
                }

                ImGuiMCP::EndTabItem();
            }

            ImGuiMCP::EndTabBar();
        }

        if (!Settings.enabled) {
            ImGuiMCP::EndDisabled();
        }
    }
}
