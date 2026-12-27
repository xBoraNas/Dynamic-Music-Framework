#include "MenuUI.h"
#include "AudioEngine.h"
#include "MusicDetector.h"
#include "AmbientDetector.h"
#include "ConfigManager.h"
#include "SKSEMCP/utils.hpp"

#include <RE/Skyrim.h>

#include <cstdarg>
#include <cstring>
#include <cstdio>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>
#include <unordered_map>
#include <utility>

namespace DynamicBossMusic::UI {
    using ImVec2 = ImGuiMCP::ImVec2;
    using ImVec4 = ImGuiMCP::ImVec4;

    static constexpr ImVec4 kMutedTextColor(0.72f, 0.72f, 0.75f, 1.0f);
    static constexpr ImVec4 kSectionHeaderGold(0.92f, 0.78f, 0.45f, 1.0f);
    static constexpr ImVec4 kSeparatorGold(0.55f, 0.45f, 0.25f, 0.45f);
    static constexpr ImVec4 kSeparatorGoldHovered(0.70f, 0.58f, 0.34f, 0.68f);
    static constexpr ImVec4 kSeparatorGoldActive(0.82f, 0.68f, 0.40f, 0.85f);
    static constexpr ImVec4 kBorderSlate(0.32f, 0.48f, 0.62f, 0.45f);
    static constexpr ImVec4 kBorderSlateHover(0.42f, 0.60f, 0.76f, 0.68f);
    static constexpr ImVec4 kTableBorderStrong(0.32f, 0.48f, 0.62f, 0.52f);
    static constexpr ImVec4 kTableBorderLight(0.32f, 0.48f, 0.62f, 0.28f);
    static constexpr ImVec4 kPoolActiveMint(0.58f, 0.88f, 0.74f, 1.0f);
    static constexpr ImVec4 kTrackFilenameWhite(1.0f, 0.98f, 0.94f, 1.0f);

    struct ButtonAccent {
        ImVec4 base;
        ImVec4 hovered;
        ImVec4 active;
    };

    static const ButtonAccent kPlayAccent{
        ImVec4(0.16f, 0.42f, 0.36f, 0.90f),
        ImVec4(0.22f, 0.56f, 0.47f, 0.96f),
        ImVec4(0.13f, 0.49f, 0.41f, 1.00f)};
    static const ButtonAccent kCombatAccent{
        ImVec4(0.48f, 0.22f, 0.20f, 0.90f),
        ImVec4(0.62f, 0.29f, 0.25f, 0.96f),
        ImVec4(0.56f, 0.25f, 0.22f, 1.00f)};
    static const ButtonAccent kBossAccent{
        ImVec4(0.50f, 0.34f, 0.16f, 0.90f),
        ImVec4(0.64f, 0.44f, 0.21f, 0.96f),
        ImVec4(0.58f, 0.40f, 0.19f, 1.00f)};
    static const ButtonAccent kAmbientAccent{
        ImVec4(0.18f, 0.38f, 0.52f, 0.90f),
        ImVec4(0.24f, 0.50f, 0.67f, 0.96f),
        ImVec4(0.15f, 0.44f, 0.60f, 1.00f)};
    static const ButtonAccent kGoldAccent{
        ImVec4(0.43f, 0.36f, 0.20f, 0.90f),
        ImVec4(0.56f, 0.47f, 0.27f, 0.96f),
        ImVec4(0.48f, 0.40f, 0.22f, 1.00f)};
    static constexpr ImVec4 kSendToFrameBg(0.22f, 0.30f, 0.40f, 0.90f);
    static constexpr ImVec4 kSendToFrameBgHovered(0.29f, 0.40f, 0.53f, 0.96f);
    static constexpr ImVec4 kSendToFrameBgActive(0.25f, 0.36f, 0.48f, 1.00f);
    static constexpr ImVec4 kSendToBorderGold(0.58f, 0.48f, 0.28f, 0.62f);
    static constexpr ImVec4 kModeInactiveBg(0.22f, 0.24f, 0.28f, 0.85f);
    static constexpr ImVec4 kModeInactiveHovered(0.30f, 0.34f, 0.40f, 0.92f);
    static constexpr ImVec4 kModeInactiveActive(0.26f, 0.29f, 0.34f, 1.00f);
    static constexpr ImVec4 kSourceLocalTag(0.84f, 0.74f, 0.52f, 1.0f);
    static constexpr ImVec4 kSourceLibraryTag(0.60f, 0.80f, 0.92f, 1.0f);
    static constexpr ImVec4 kCategoryRowBg(0.20f, 0.24f, 0.30f, 0.18f);
    static constexpr ImVec4 kCategoryRowBgAlt(0.26f, 0.32f, 0.40f, 0.26f);
    static constexpr ImVec4 kPopupBgSolid(0.08f, 0.09f, 0.12f, 0.98f);
    static constexpr ImVec4 kPopupBorderGold(0.55f, 0.45f, 0.25f, 0.85f);

    static void MutedText(const char* fmt, ...) {
        va_list args;
        va_start(args, fmt);
        ImGuiMCP::TextColoredV(kMutedTextColor, fmt, args);
        va_end(args);
    }

    static bool MutedHintInput(const char* label, const char* hint, char* buf, size_t bufSize) {
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_TextDisabled, kMutedTextColor);
        const bool changed = ImGuiMCP::InputTextWithHint(label, hint, buf, bufSize);
        ImGuiMCP::PopStyleColor();
        return changed;
    }

    static void RenderTooltipText(const char* desc) {
        if (!desc || !desc[0]) return;
        ImGuiMCP::PushTextWrapPos(ImGuiMCP::GetFontSize() * 24.0f);
        ImGuiMCP::TextUnformatted(desc);
        ImGuiMCP::PopTextWrapPos();
    }

    static void HelpMarker(const char* desc) {
        ImGuiMCP::SameLine();
        ImGuiMCP::TextColored(kMutedTextColor, "(?)");
        if (ImGuiMCP::IsItemHovered(ImGuiMCP::ImGuiHoveredFlags_DelayShort)) {
            ImGuiMCP::BeginTooltip();
            RenderTooltipText(desc);
            ImGuiMCP::EndTooltip();
        }
    }

    static void WrappedText(const char* text) {
        ImGuiMCP::PushTextWrapPos(0.0f);
        ImGuiMCP::TextUnformatted(text ? text : "");
        ImGuiMCP::PopTextWrapPos();
    }

    static void HelpMarkerBelow(const char* desc) {
        ImGuiMCP::TextColored(kMutedTextColor, "(?)");
        if (ImGuiMCP::IsItemHovered(ImGuiMCP::ImGuiHoveredFlags_DelayShort)) {
            ImGuiMCP::BeginTooltip();
            RenderTooltipText(desc);
            ImGuiMCP::EndTooltip();
        }
    }

    static void WrappedHelpText(const char* text, const char* desc) {
        WrappedText(text);
        HelpMarkerBelow(desc);
    }

    static void ItemTooltip(const char* desc) {
        if (ImGuiMCP::BeginItemTooltip()) {
            RenderTooltipText(desc);
            ImGuiMCP::EndTooltip();
        }
    }

    static void SectionHeader(const char* text) {
        ImGuiMCP::TextColored(kSectionHeaderGold, "%s", text ? text : "");
    }

    static void StyledSeparatorText(const char* label) {
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_Text, kSectionHeaderGold);
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_Separator, kSeparatorGold);
        ImGuiMCP::SeparatorText(label);
        ImGuiMCP::PopStyleColor(2);
    }

    static bool AccentSmallButton(const char* label, const ButtonAccent& accent, const char* tooltip) {
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_Button, accent.base);
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_ButtonHovered, accent.hovered);
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_ButtonActive, accent.active);
        const bool pressed = ImGuiMCP::SmallButton(label);
        ImGuiMCP::PopStyleColor(3);
        if (tooltip && !tooltip[0]) tooltip = nullptr;
        if (tooltip) ItemTooltip(tooltip);
        return pressed;
    }

    static bool ModeToggleButton(const char* label, bool active, const ButtonAccent& activeAccent) {
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_Button, active ? activeAccent.base : kModeInactiveBg);
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_ButtonHovered, active ? activeAccent.hovered : kModeInactiveHovered);
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_ButtonActive, active ? activeAccent.active : kModeInactiveActive);
        const bool pressed = ImGuiMCP::Button(label);
        ImGuiMCP::PopStyleColor(3);
        return pressed;
    }

    static const char* PresetStatusLabel(Config::PresetRuleStatus::State state) {
        switch (state) {
            case Config::PresetRuleStatus::State::Disabled: return "Disabled";
            case Config::PresetRuleStatus::State::Active: return "Active";
            case Config::PresetRuleStatus::State::Partial: return "Partial";
            case Config::PresetRuleStatus::State::Overridden: return "Overridden";
        }
        return "Disabled";
    }

    static ImVec4 PresetStatusColor(Config::PresetRuleStatus::State state) {
        switch (state) {
            case Config::PresetRuleStatus::State::Disabled: return kMutedTextColor;
            case Config::PresetRuleStatus::State::Active: return ImVec4(0.5f, 0.9f, 0.6f, 1.0f);
            case Config::PresetRuleStatus::State::Partial: return ImVec4(1.0f, 0.8f, 0.35f, 1.0f);
            case Config::PresetRuleStatus::State::Overridden: return ImVec4(1.0f, 0.48f, 0.25f, 1.0f);
        }
        return ImVec4(0.72f, 0.72f, 0.75f, 1.0f);
    }

    static constexpr const char* kPresetStatusHeaderTooltip =
        "Preset status:\n"
        "Active: all rules active\n"
        "Partial: some rules overridden\n"
        "Overridden: all rules overridden\n"
        "Disabled: turned off\n\n"
        "Priority: User NPC/Group > User Plugin Rules > Higher-Priority Presets > Lower-Priority Presets";

    static void PresetStatusLegend() {
        struct LegendEntry {
            const char* label;
            const char* meaning;
            Config::PresetRuleStatus::State state;
        };
        static const LegendEntry entries[] = {
            {"Active", "all rules active", Config::PresetRuleStatus::State::Active},
            {"Partial", "some rules overridden", Config::PresetRuleStatus::State::Partial},
            {"Overridden", "all rules overridden", Config::PresetRuleStatus::State::Overridden},
            {"Disabled", "turned off", Config::PresetRuleStatus::State::Disabled},
        };

        const float availableWidth = std::max(120.0f, ImGuiMCP::GetContentRegionAvail().x);
        const float separatorWidth = ImGuiMCP::CalcTextSize("  |  ").x;
        float usedWidth = 0.0f;
        bool hasItemOnLine = false;
        for (const auto& entry : entries) {
            const std::string text = std::string(entry.label) + ": " + entry.meaning;
            const float itemWidth = ImGuiMCP::CalcTextSize(text.c_str()).x;
            if (hasItemOnLine && usedWidth + separatorWidth + itemWidth > availableWidth) {
                hasItemOnLine = false;
                usedWidth = 0.0f;
            }
            if (hasItemOnLine) {
                ImGuiMCP::SameLine(0.0f, 0.0f);
                ImGuiMCP::TextColored(kMutedTextColor, "  |  ");
                ImGuiMCP::SameLine(0.0f, 0.0f);
                usedWidth += separatorWidth;
            }
            ImGuiMCP::TextColored(PresetStatusColor(entry.state), "%s", text.c_str());
            usedWidth += itemWidth;
            hasItemOnLine = true;
        }

        ImGuiMCP::PushTextWrapPos(0.0f);
        ImGuiMCP::TextColored(kMutedTextColor,
            "Priority: User NPC/Group > User Plugin Rules > Higher-Priority Presets > Lower-Priority Presets");
        ImGuiMCP::PopTextWrapPos();
    }

    static std::string JoinCommaList(const std::vector<std::string>& items) {
        std::string out;
        for (const auto& item : items) {
            if (!out.empty()) out += ", ";
            out += item;
        }
        return out;
    }

    static std::string ToLowerAscii(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    static std::string TrimCopy(const std::string& s) {
        size_t begin = 0;
        while (begin < s.size() && std::isspace(static_cast<unsigned char>(s[begin]))) ++begin;
        size_t end = s.size();
        while (end > begin && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
        return s.substr(begin, end - begin);
    }

    static std::string MakeFormKey(RE::TESForm* form) {
        if (!form || !form->GetFile(0)) return {};
        auto* file = form->GetFile(0);
        std::uint32_t raw = form->GetFormID();
        std::uint32_t local = raw & 0x00FFFFFFu;
        if ((raw & 0xFE000000u) == 0xFE000000u) local = raw & 0x00000FFFu;
        char fk[128];
        std::snprintf(fk, sizeof(fk), "0x%08X~%s", local, file->fileName);
        return std::string(fk);
    }

    static bool IsInternalTemplate(const std::string& s) {
        std::string l = ToLowerAscii(s);
        return l.rfind("test", 0) == 0 || l.rfind("dummy", 0) == 0 ||
               l.rfind("fx", 0) == 0 || l.rfind("template", 0) == 0;
    }

    static std::string FormKeyPlugin(const std::string& fk) {
        auto pos = fk.find('~');
        if (pos == std::string::npos) return "";
        return fk.substr(pos + 1);
    }

    // Normalize a FormID/FormKey to lower-case hex with optional 0x prefix,
    // whitespace/underscores and leading zeros removed (e.g. "0x000ABC" -> "abc").
    static std::string NormalizeFormIdHex(const std::string& raw) {
        std::string s = raw;
        auto tilde = s.find('~');
        if (tilde != std::string::npos) s = s.substr(0, tilde);

        std::string cleaned;
        cleaned.reserve(s.size());
        for (char c : s) {
            if (std::isspace(static_cast<unsigned char>(c)) || c == '_') continue;
            cleaned.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        if (cleaned.rfind("0x", 0) == 0) cleaned.erase(0, 2);
        if (cleaned.empty()) return {};
        for (char c : cleaned) {
            if (!std::isxdigit(static_cast<unsigned char>(c))) return {};
        }
        auto firstNonZero = cleaned.find_first_not_of('0');
        if (firstNonZero == std::string::npos) return "0";
        return cleaned.substr(firstNonZero);
    }

    static bool LooksLikeFormIdQuery(const std::string& raw) {
        std::string s = TrimCopy(raw);
        if (s.empty()) return false;
        std::string cleaned;
        for (char c : s) {
            if (std::isspace(static_cast<unsigned char>(c)) || c == '_') continue;
            cleaned.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        if (cleaned.rfind("0x", 0) == 0) {
            return cleaned.size() > 2 && !NormalizeFormIdHex(cleaned).empty();
        }
        bool allHex = true;
        bool hasDigit = false;
        for (char c : cleaned) {
            if (std::isdigit(static_cast<unsigned char>(c))) hasDigit = true;
            if (!std::isxdigit(static_cast<unsigned char>(c))) { allHex = false; break; }
        }
        return allHex && (hasDigit || cleaned.size() >= 6);
    }

    // Relevance rank: 1 = exact name, 2 = prefix, 3 = substring, 4 = other match.
    static int MatchPriority(const NpcBrowserEntry& entry, const std::string& queryLower) {
        if (queryLower.empty()) return 4;
        if (entry.nameLower == queryLower) return 1;
        if (entry.nameLower.rfind(queryLower, 0) == 0) return 2;
        if (entry.nameLower.find(queryLower) != std::string::npos) return 3;
        return 4;
    }

    static bool EntryMatchesSearch(const NpcBrowserEntry& entry, const std::string& queryLower,
                                   bool queryIsFormId, const std::string& queryFormHex) {
        if (queryLower.empty()) return true;
        if (entry.searchBlobLower.find(queryLower) != std::string::npos) return true;
        if (queryIsFormId && !queryFormHex.empty()) {
            for (const auto& hex : entry.normalizedFormIds) {
                if (hex == queryFormHex || hex.find(queryFormHex) != std::string::npos) return true;
            }
        }
        return false;
    }

    static bool OverrideHasAnyAssignment(const BossMusicOverride& ov) {
        return !ov.phase1.empty() || !ov.phase2.empty() ||
               !ov.assignedCategory.empty() || !ov.assignedTrack.empty();
    }

    static BossMusicOverride* FindOverride(const std::string& formKey) {
        for (auto& ov : UI::Overrides) {
            if (ov.formKey == formKey) return &ov;
        }
        return nullptr;
    }

    static BossMusicOverride* EnsureOverride(const std::string& formKey, const std::string& name, const std::string& editorId) {
        if (auto* existing = FindOverride(formKey)) {
            if (existing->name.empty() && !name.empty()) existing->name = name;
            if (existing->editorId.empty() && !editorId.empty()) existing->editorId = editorId;
            return existing;
        }
        BossMusicOverride ov;
        ov.formKey = formKey;
        ov.name = name;
        ov.editorId = editorId;
        UI::Overrides.push_back(std::move(ov));
        return &UI::Overrides.back();
    }

    static void ApplyGroupAssignment(const std::vector<std::string>& groupFormKeys,
                                     const std::string& primaryFormKey,
                                     const std::string& name,
                                     const std::string& editorId,
                                     const std::vector<std::string>& phase1,
                                     const std::vector<std::string>& phase2) {
        for (const auto& fk : groupFormKeys) {
            if (fk.empty()) continue;
            auto* ov = EnsureOverride(fk, name, editorId);
            if (!ov) continue;
            ov->phase1 = phase1;
            ov->phase2 = phase2;
            ov->assignedTrack.clear();
            if (fk == primaryFormKey) {
                if (!name.empty()) ov->name = name;
                if (!editorId.empty()) ov->editorId = editorId;
            } else if (ov->name.empty() && !name.empty()) {
                ov->name = name;
            }
        }
    }

    void BuildNpcBrowserCache() {
        NpcBrowserCache.clear();
        LoadedNpcPlugins.clear();
        NpcBrowserCacheBuilt = true;

        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh) return;

        struct Group {
            std::string name;
            std::string raceEdid;
            std::vector<std::string> formKeys;
            std::vector<std::pair<std::string, std::string>> variants; // formKey, editorId
            bool isUnique = false;
        };
        std::unordered_map<std::string, size_t> groupIndex;
        std::vector<Group> groups;

        auto& npcs = dh->GetFormArray<RE::TESNPC>();
        groups.reserve(npcs.size());
        for (auto* npc : npcs) {
            if (!npc) continue;
            // Collect every plugin defining at least one TESNPC for the
            // Plugin-Wide Rules dropdown (independent of browser filters).
            if (auto* file = npc->GetFile(0)) {
                std::string plugin(file->GetFilename());
                if (!plugin.empty() &&
                    std::find(LoadedNpcPlugins.begin(), LoadedNpcPlugins.end(), plugin) == LoadedNpcPlugins.end()) {
                    LoadedNpcPlugins.push_back(std::move(plugin));
                }
            }
            const char* ed = npc->GetFormEditorID();
            const char* nm = npc->GetFullName();
            std::string editorId = ed ? ed : "";
            std::string name = nm ? nm : "";

            // Exclude records with an empty name and internal/debug entries
            // whose EditorID or name starts with Test/Dummy/FX/Template.
            if (name.empty()) continue;
            if (IsInternalTemplate(editorId) || IsInternalTemplate(name)) continue;
            std::string formKey = MakeFormKey(npc);
            if (formKey.empty()) continue;

            std::string raceKey;
            if (auto* race = npc->GetRace()) {
                raceKey = MakeFormKey(race);
                if (raceKey.empty()) {
                    char rk[32];
                    std::snprintf(rk, sizeof(rk), "0x%08X", race->GetFormID());
                    raceKey = rk;
                }
            }

            // Group variants that share the same full name + TESRace form.
            std::string groupKey = ToLowerAscii(name) + "##" + raceKey;
            auto it = groupIndex.find(groupKey);
            if (it == groupIndex.end()) {
                Group g;
                g.name = name;
                g.raceEdid = raceKey;
                g.formKeys.push_back(formKey);
                g.variants.push_back({formKey, editorId});
                g.isUnique = npc->IsUnique();
                groupIndex[groupKey] = groups.size();
                groups.push_back(std::move(g));
            } else {
                auto& g = groups[it->second];
                if (std::find(g.formKeys.begin(), g.formKeys.end(), formKey) == g.formKeys.end()) {
                    g.formKeys.push_back(formKey);
                    g.variants.push_back({formKey, editorId});
                }
                if (npc->IsUnique()) g.isUnique = true;
            }
        }

        NpcBrowserCache.reserve(groups.size());
        for (auto& g : groups) {
            NpcBrowserEntry e;
            e.name = g.name;
            e.isUnique = g.isUnique;
            if (g.formKeys.size() > 1) {
                e.displayName = g.name + " (" + std::to_string(g.formKeys.size()) + " variants)";
            } else {
                e.displayName = g.name;
            }
            e.primaryFormKey = g.formKeys.empty() ? std::string{} : g.formKeys.front();
            e.primaryEditorId = g.variants.empty() ? std::string{} : g.variants.front().second;
            e.primaryPlugin = FormKeyPlugin(e.primaryFormKey);
            e.formKeys = std::move(g.formKeys);
            e.variants = std::move(g.variants);

            e.nameLower = ToLowerAscii(e.name);
            e.displayNameLower = ToLowerAscii(e.displayName);

            std::string blob = e.displayName + "|" + e.name + "|" + e.primaryEditorId;
            e.normalizedFormIds.reserve(e.variants.size());
            e.variantPlugins.reserve(e.variants.size());
            for (const auto& v : e.variants) {
                std::string plugin = FormKeyPlugin(v.first);
                e.variantPlugins.push_back(plugin);
                e.normalizedFormIds.push_back(NormalizeFormIdHex(v.first));
                blob += "|" + v.first + "|" + v.second + "|" + plugin;
            }
            e.searchBlobLower = ToLowerAscii(blob);

            NpcBrowserCache.push_back(std::move(e));
        }

        std::sort(NpcBrowserCache.begin(), NpcBrowserCache.end(), [](const auto& a, const auto& b) {
            if (a.displayNameLower != b.displayNameLower) return a.displayNameLower < b.displayNameLower;
            return a.primaryFormKey < b.primaryFormKey;
        });
        std::sort(LoadedNpcPlugins.begin(), LoadedNpcPlugins.end(), [](const std::string& a, const std::string& b) {
            return ToLowerAscii(a) < ToLowerAscii(b);
        });
    }

    void RegisterMenu() {
        if (!SKSEMenuFramework::IsInstalled()) {
            return;
        }

        SKSEMenuFramework::SetSection("Dynamic Music Framework");
        SKSEMenuFramework::AddSectionItem("Settings & Audio", RenderMainMenu);
    }

    void __stdcall RenderMainMenu() {
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_Separator, kSeparatorGold);
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_SeparatorHovered, kSeparatorGoldHovered);
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_SeparatorActive, kSeparatorGoldActive);
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_Border, kBorderSlate);
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_TableBorderStrong, kTableBorderStrong);
        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_TableBorderLight, kTableBorderLight);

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
            Combat::MusicDetector::GetSingleton()->OnCombatMusicSettingChanged();
            Config::Save();
        }
        if (ImGuiMCP::Checkbox("Enable Ambient/Zone Music", &Settings.enableAmbient)) {
            Ambient::AmbientDetector::GetSingleton()->NotifySettingChanged();
            Config::Save();
        }
        HelpMarker("Automatically plays custom boss/ambient music from Data/Music/DynamicMusic/");

        ImGuiMCP::Separator();

        if (!Settings.enabled) {
            ImGuiMCP::BeginDisabled();
        }

        if (ImGuiMCP::BeginTabBar("DynamicBossTabs")) {

            // =================================================================
            // SEKME 1: GENERAL & AUDIO
            // =================================================================
            if (ImGuiMCP::BeginTabItem("General & Audio")) {
                ImGuiMCP::PushStyleVar(ImGuiMCP::ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 4.0f));
                ImGuiMCP::PushStyleVar(ImGuiMCP::ImGuiStyleVar_CellPadding, ImVec2(12.0f, 6.0f));
                ImGuiMCP::Spacing();

                if (ImGuiMCP::BeginTable("DMF_GeneralAudioLayout", 2, ImGuiMCP::ImGuiTableFlags_SizingStretchSame)) {
                    ImGuiMCP::TableSetupColumn("Audio Controls");
                    ImGuiMCP::TableSetupColumn("Phase 2 & Preview");
                    ImGuiMCP::TableNextRow();
                    ImGuiMCP::TableNextColumn();

                    // Left column: Audio Controls.
                    SectionHeader("Audio Controls");
                    bool volChanged = false;
                    ImGuiMCP::SetNextItemWidth(230.0f);
                    volChanged |= ImGuiMCP::SliderFloat("Master Volume", &Settings.masterVolume, 0.0f, 1.0f, "%.2f");
                    HelpMarker("Overall volume multiplier applied to all Dynamic Music Framework playback.");
                    ImGuiMCP::SetNextItemWidth(230.0f);
                    volChanged |= ImGuiMCP::SliderFloat("Combat Music Volume", &Settings.combatVolume, 0.0f, 1.0f, "%.2f");
                    HelpMarker("Volume multiplier for combat/boss/dragon/unique boss music. Effective volume = Master Volume x Combat Music Volume.");
                    ImGuiMCP::SetNextItemWidth(230.0f);
                    volChanged |= ImGuiMCP::SliderFloat("Ambient Music Volume", &Settings.ambientVolume, 0.0f, 1.0f, "%.2f");
                    HelpMarker("Volume multiplier for ambient/world music (towns, inns, exploration, dungeons, etc.). Effective volume = Master Volume x Ambient Music Volume.");
                    if (volChanged) {
                        Audio::AudioEngine::GetSingleton().SetMasterVolume(Settings.masterVolume, Settings.combatVolume, Settings.ambientVolume);
                    }

                    ImGuiMCP::SetNextItemWidth(230.0f);
                    ImGuiMCP::SliderFloat("Fade In / Out (sec)", &Settings.fadeDuration, 0.0f, 5.0f, "%.1f s");
                    HelpMarker("Default fade time used for starting/stopping music and menu pause fades.");
                    ImGuiMCP::SetNextItemWidth(230.0f);
                    ImGuiMCP::SliderFloat("Combat <-> Ambient Fade (sec)", &Settings.combatAmbientFadeDuration, 0.0f, 5.0f, "%.1f s");
                    HelpMarker("Fade time when switching between ambient music and combat music, including resume after combat.");
                    ImGuiMCP::Checkbox("Mute Vanilla Skyrim Combat Music", &Settings.muteVanillaCombat);
                    HelpMarker("Attempts to stop/finish vanilla combat/boss music types so custom tracks are not mixed with the base game.");
                    ImGuiMCP::Checkbox("Shuffle Tracks in Category", &Settings.randomizeTracks);
                    HelpMarker("When enabled, picks random tracks from the selected category using a no-immediate-repeat shuffle bag. When a category has more than one track, every track plays to its full length before advancing.");
                    if (OStimInstalled) {
                        if (ImGuiMCP::Checkbox("Auto-Pause During OStim Scenes", &Settings.autoPauseOStim)) {
                            Config::Save();
                            // If disabled mid-scene, AmbientDetector will resume on next tick; also request immediate check.
                            Ambient::AmbientDetector::GetSingleton()->NotifySettingChanged();
                        }
                        HelpMarker("Automatically fades out and pauses custom music while an OStim scene is active, then resumes afterward.");
                    }

                    ImGuiMCP::TableNextColumn();

                    // Right column: Phase 2, Live Preview Player, Save Settings.
                    SectionHeader("Phase 2 (Climax Transition)");
                    ImGuiMCP::Checkbox("Enable Phase 2 Music Switch", &Settings.enablePhase2);
                    HelpMarker("Switches boss music to Phase 2 tracks when the primary boss drops below the HP threshold (if Phase 2 tracks exist for that boss/category).");
                    if (Settings.enablePhase2) {
                        float thresholdPct = Settings.phase2HealthThreshold * 100.0f;
                        ImGuiMCP::SetNextItemWidth(230.0f);
                        if (ImGuiMCP::SliderFloat("Trigger at Boss HP %", &thresholdPct, 10.0f, 80.0f, "%.0f%%")) {
                            Settings.phase2HealthThreshold = thresholdPct / 100.0f;
                        }
                        HelpMarker("Boss health percentage that triggers the Phase 2 music switch.");
                    }

                    ImGuiMCP::Dummy(ImVec2(0.0f, 6.0f));
                    SectionHeader("Live Preview Player");
                    ImGuiMCP::Text("Now Playing: %s", CurrentlyPlayingTrack.c_str());
                    if (ImGuiMCP::Button("Play Test Track")) {
                        bool selectedIsAmbient = (SelectedCategory == "Inns" || SelectedCategory == "Cities" ||
                            SelectedCategory == "Shops" || SelectedCategory == "Dungeons" ||
                            SelectedCategory == "Towns" || SelectedCategory == "Exploration");
                        Audio::AudioEngine::GetSingleton().ClearAllTrackCooldowns();
                        Audio::AudioEngine::GetSingleton().PlayRandomFromCategory(SelectedCategory, 0.5f, selectedIsAmbient);
                    }
                    ImGuiMCP::SameLine();
                    if (ImGuiMCP::Button("Stop Audio")) {
                        Audio::AudioEngine::GetSingleton().Stop(0.5f);
                    }

                    ImGuiMCP::Dummy(ImVec2(0.0f, 6.0f));
                    if (ImGuiMCP::Button("Save Settings")) {
                        Config::Save();
                    }

                    ImGuiMCP::EndTable();
                }

                ImGuiMCP::PopStyleVar(2);
                ImGuiMCP::EndTabItem();
            }

            // =================================================================
            // SEKME 2: CATEGORIES & TRACKS
            // =================================================================
            if (ImGuiMCP::BeginTabItem("Categories & Tracks")) {
                static bool showAmbientCategories = false;
                static std::string selectedCombatCategory = "General";
                static std::string selectedAmbientCategory = "Inns";

                ImGuiMCP::Spacing();
                if (ImGuiMCP::Button("Rescan Music Folders")) {
                    Audio::AudioEngine::GetSingleton().ScanDirectories();
                }
                ImGuiMCP::SameLine();
                if (ModeToggleButton("Combat", !showAmbientCategories, kCombatAccent)) {
                    showAmbientCategories = false;
                    SelectedCategory = selectedCombatCategory;
                }
                ImGuiMCP::SameLine();
                if (ModeToggleButton("Ambient / World", showAmbientCategories, kAmbientAccent)) {
                    showAmbientCategories = true;
                    SelectedCategory = selectedAmbientCategory;
                }
                ImGuiMCP::SameLine();
                MutedText("Root: Data/Music/DynamicMusic (MO2 VFS-safe)");
                HelpMarker("Folder structure: Combat/<Category>/, Combat/<Category>/Boss/ (optional boss-only tracks, falling back to Combat/<Category>/), UniqueBosses/<Name>/, and World/ ambient folders. Shared Library tracks can be assigned without copying files.");

                ImGuiMCP::Spacing();

                const auto& presetAdditions = Config::GetPresetCategoryAdditions();
                auto sharedCountForCategory = [](const std::string& cat) {
                    int count = 0;
                    for (const auto& entry : UI::LibraryAssignments) {
                        if (std::find(entry.second.begin(), entry.second.end(), cat) != entry.second.end()) ++count;
                    }
                    return count;
                };
                auto totalCountForCategory = [&](const std::string& cat) {
                    int total = sharedCountForCategory(cat);
                    auto localIt = UI::CategoryTracks.find(cat);
                    if (localIt != UI::CategoryTracks.end()) total += (int)localIt->second.size();
                    auto presetIt = presetAdditions.find(cat);
                    if (presetIt != presetAdditions.end()) total += (int)presetIt->second.size();
                    return total;
                };

                const bool ambientMode = showAmbientCategories;
                std::string& categorySel = ambientMode ? selectedAmbientCategory : selectedCombatCategory;
                float listHeight = std::max(320.0f, ImGuiMCP::GetContentRegionAvail().y - 12.0f);

                ImGuiMCP::PushStyleVar(ImGuiMCP::ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));
                if (ImGuiMCP::BeginChild(ambientMode ? "AmbientCatList" : "CombatCatList", ImVec2(200, listHeight), true)) {
                    for (const auto& cat : Categories) {
                        bool isAmbient = (cat == "Inns" || cat == "Cities" || cat == "Shops" || cat == "Dungeons" || cat == "Towns" || cat == "Exploration");
                        bool isLibrary = (cat == "Library");
                        bool isInternalBossCat = (cat.find("::Boss") != std::string::npos);
                        if (isInternalBossCat) continue;
                        if (ambientMode) {
                            if (!isAmbient) continue;
                        } else {
                            if (isAmbient || isLibrary) continue;
                        }
                        bool isSelected = (categorySel == cat);
                        int count = totalCountForCategory(cat);
                        std::string label = cat + " (" + std::to_string(count) + ")";
                        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_Header, kGoldAccent.base);
                        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_HeaderHovered, kGoldAccent.hovered);
                        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_HeaderActive, kGoldAccent.active);
                        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_Text, (count > 0 || isSelected) ? kTrackFilenameWhite : kMutedTextColor);
                        if (ImGuiMCP::Selectable(label.c_str(), isSelected)) {
                            categorySel = cat;
                            SelectedCategory = cat;
                        }
                        ImGuiMCP::PopStyleColor(4);
                    }
                }
                ImGuiMCP::EndChild();
                ImGuiMCP::SameLine();
                if (ImGuiMCP::BeginChild(ambientMode ? "AmbientTrackList" : "CombatTrackList", ImVec2(0, listHeight), true)) {
                    char header[256];
                    std::snprintf(header, sizeof(header), "Tracks in [%s]", categorySel.c_str());
                    SectionHeader(header);
                    ImGuiMCP::Separator();

                    std::vector<std::string> sharedTracks;
                    for (const auto& entry : UI::LibraryAssignments) {
                        if (std::find(entry.second.begin(), entry.second.end(), categorySel) != entry.second.end()) {
                            sharedTracks.push_back(entry.first);
                        }
                    }
                    std::sort(sharedTracks.begin(), sharedTracks.end());
                    std::vector<std::string> localTracks;
                    auto localIt = UI::CategoryTracks.find(categorySel);
                    if (localIt != UI::CategoryTracks.end()) localTracks = localIt->second;

                    if (localTracks.empty() && sharedTracks.empty()) {
                        ImGuiMCP::Spacing();
                        ImGuiMCP::PushTextWrapPos(0.0f);
                        ImGuiMCP::TextColored(kTrackFilenameWhite, "No local or shared tracks in this category yet.");
                        ImGuiMCP::TextColored(kMutedTextColor, "Add audio files (.mp3, .wav, .ogg, .flac) under Data/Music/DynamicMusic/%s and click Rescan Music Folders, or open the Shared Library tab and use Send to... or Assign To... to route Library tracks here.", ambientMode ? "World/..." : "Combat/...");
                        auto presetIt = presetAdditions.find(categorySel);
                        if (presetIt != presetAdditions.end() && !presetIt->second.empty()) {
                            ImGuiMCP::TextColored(kPoolActiveMint, "%d track(s) in this category are supplied by active presets.", (int)presetIt->second.size());
                        }
                        ImGuiMCP::PopTextWrapPos();
                    } else {
                        ImGuiMCP::PushStyleVar(ImGuiMCP::ImGuiStyleVar_CellPadding, ImVec2(8.0f, 7.0f));
                        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_TableRowBg, kCategoryRowBg);
                        ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_TableRowBgAlt, kCategoryRowBgAlt);
                        if (ImGuiMCP::BeginTable("DMF_CategoryTrackList", 3,
                                ImGuiMCP::ImGuiTableFlags_SizingStretchProp |
                                ImGuiMCP::ImGuiTableFlags_BordersOuter |
                                ImGuiMCP::ImGuiTableFlags_BordersInnerH |
                                ImGuiMCP::ImGuiTableFlags_RowBg |
                                ImGuiMCP::ImGuiTableFlags_PadOuterX,
                                ImVec2(0.0f, 0.0f))) {
                            ImGuiMCP::TableSetupColumn("Track", ImGuiMCP::ImGuiTableColumnFlags_WidthStretch, 1.0f);
                            ImGuiMCP::TableSetupColumn("Source", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 86.0f);
                            ImGuiMCP::TableSetupColumn("Preview", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 72.0f);

                            auto renderTrackRow = [&](const std::string& trackRef, bool isLibrary) {
                                std::string key = categorySel + "|" + trackRef;
                                bool enabled = (UI::DisabledTracks.count(key) == 0);
                                ImGuiMCP::PushID(key.c_str());
                                ImGuiMCP::TableNextRow();
                                ImGuiMCP::TableNextColumn();
                                if (ImGuiMCP::Checkbox("##chk", &enabled)) {
                                    if (enabled) UI::DisabledTracks.erase(key);
                                    else UI::DisabledTracks.insert(key);
                                    Config::Save();
                                }
                                ImGuiMCP::SameLine();
                                if (isLibrary && trackRef.rfind("Library/", 0) == 0) {
                                    MutedText("Library/");
                                    ImGuiMCP::SameLine(0.0f, 0.0f);
                                    ImGuiMCP::TextColored(kTrackFilenameWhite, "%s", trackRef.c_str() + 8);
                                } else {
                                    ImGuiMCP::TextColored(kTrackFilenameWhite, "%s", trackRef.c_str());
                                }
                                ImGuiMCP::TableNextColumn();
                                ImGuiMCP::TextColored(isLibrary ? kSourceLibraryTag : kSourceLocalTag, "%s", isLibrary ? "[Library]" : "[Local]");
                                ImGuiMCP::TableNextColumn();
                                if (AccentSmallButton("Play", kPlayAccent, isLibrary ? "Preview this shared Library track." : "Preview this local track.")) {
                                    std::string fullPath = Audio::AudioEngine::GetSingleton().GetTrackFullPath(isLibrary ? "Library" : categorySel, trackRef);
                                    if (fullPath.empty()) fullPath = trackRef;
                                    Audio::AudioEngine::GetSingleton().ClearTrackCooldown(fullPath);
                                    Audio::AudioEngine::GetSingleton().PlayFile(fullPath, std::filesystem::path(trackRef).filename().string(), 0.3f,
                                        ambientMode, categorySel, true);
                                }
                                ImGuiMCP::PopID();
                            };

                            for (const auto& track : localTracks) renderTrackRow(track, false);
                            for (const auto& track : sharedTracks) renderTrackRow(track, true);
                            ImGuiMCP::EndTable();
                        }
                        ImGuiMCP::PopStyleColor(2);
                        ImGuiMCP::PopStyleVar();
                    }
                }
                ImGuiMCP::EndChild();
                ImGuiMCP::PopStyleVar();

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
                MutedText("Library root: Data/Music/DynamicMusic/Library");
                ImGuiMCP::Spacing();

                auto isWorldCategory = [](const std::string& c) {
                    return c == "Inns" || c == "Cities" || c == "Shops" ||
                           c == "Dungeons" || c == "Towns" || c == "Exploration";
                };
                auto isBossSubpool = [](const std::string& c) {
                    return c.find("::Boss") != std::string::npos;
                };
                auto isUniqueBossCategory = [](const std::string& c) {
                    return c.rfind("UniqueBoss:", 0) == 0 || c.rfind("UniqueBossPhase2:", 0) == 0;
                };
                auto addUnique = [](std::vector<std::string>& list, const std::string& cat) {
                    if (cat.empty()) return;
                    if (std::find(list.begin(), list.end(), cat) == list.end()) list.push_back(cat);
                };
                auto categoryDisplayName = [](const std::string& cat) {
                    std::string out = cat;
                    auto pos = out.find("::Boss");
                    if (pos != std::string::npos) out.replace(pos, 6, " / Boss");
                    return out;
                };

                // Build the assignable pool lists from the current category set.
                std::vector<std::string> ambientCats;
                std::vector<std::string> combatCats;
                for (const auto& cat : UI::Categories) {
                    if (cat.empty() || cat == "Library" || cat == "GeneralBoss") continue;
                    if (isBossSubpool(cat) || isUniqueBossCategory(cat)) continue;
                    if (isWorldCategory(cat)) addUnique(ambientCats, cat);
                    else addUnique(combatCats, cat);
                }
                std::vector<std::string> bossSubpools;
                for (const auto& cat : combatCats) addUnique(bossSubpools, cat + "::Boss");

                // All Bosses covers General Bosses, Dragons, Legendary Dragons,
                // the legacy GeneralBoss alias and every per-category Boss pool.
                std::vector<std::string> bossCats;
                addUnique(bossCats, "Bosses");
                addUnique(bossCats, "GeneralBoss");
                addUnique(bossCats, "Dragons");
                addUnique(bossCats, "LegendaryDragons");
                for (const auto& cat : bossSubpools) addUnique(bossCats, cat);

                // Every category shown as a checkbox in the Assign To... popup.
                std::vector<std::string> allAssignableCats;
                for (const auto& cat : ambientCats) addUnique(allAssignableCats, cat);
                for (const auto& cat : combatCats) addUnique(allAssignableCats, cat);
                for (const auto& cat : bossSubpools) addUnique(allAssignableCats, cat);
                addUnique(allAssignableCats, "GeneralBoss");

                auto toggleAssignment = [](const std::string& trackRef, const std::string& category) {
                    UI::ToggleLibraryAssignment(trackRef, category);
                    Config::Save();
                };
                auto assignTrackTo = [&](const std::string& trackRef, const std::vector<std::string>& cats) {
                    int added = 0;
                    for (const auto& cat : cats) {
                        if (cat.empty() || cat == "Library") continue;
                        // Skip categories that already contain this track.
                        if (UI::IsLibraryAssignedTo(trackRef, cat)) continue;
                        if (UI::ToggleLibraryAssignment(trackRef, cat)) ++added;
                    }
                    if (added > 0) Config::Save();
                    return added;
                };

                static std::string popupTrack;
                static std::vector<std::string> popupSelection;
                static bool assignPopupRequested = false;
                auto selectionHas = [&](const std::string& cat) {
                    return std::find(popupSelection.begin(), popupSelection.end(), cat) != popupSelection.end();
                };
                auto addSelection = [&](const std::string& cat) {
                    if (!selectionHas(cat)) popupSelection.push_back(cat);
                };
                auto removeSelection = [&](const std::string& cat) {
                    auto it = std::find(popupSelection.begin(), popupSelection.end(), cat);
                    if (it != popupSelection.end()) popupSelection.erase(it);
                };

                auto& libTracks = UI::CategoryTracks["Library"];
                if (libTracks.empty()) {
                    MutedText("No audio files found in Library/ (.mp3, .wav, .ogg, .flac).");
                    MutedText("Put files in Data/Music/DynamicMusic/Library and click Rescan Music Folders.");
                } else {
                    static char libFilter[128] = "";
                    ImGuiMCP::SetNextItemWidth(std::max(260.0f, ImGuiMCP::GetContentRegionAvail().x * 0.70f));
                    MutedHintInput("##LibFilter", "Filter shared tracks...", libFilter, sizeof(libFilter));
                    int assignedTrackCount = 0;
                    size_t activePoolCount = 0;
                    for (const auto& libTrack : libTracks) {
                        auto it = UI::LibraryAssignments.find(libTrack);
                        if (it != UI::LibraryAssignments.end() && !it->second.empty()) {
                            ++assignedTrackCount;
                            activePoolCount += it->second.size();
                        }
                    }
                    ImGuiMCP::Text("%d shared track(s), %d assigned to %zu pool(s)",
                                   (int)libTracks.size(), assignedTrackCount, activePoolCount);
                    ImGuiMCP::PushStyleVar(ImGuiMCP::ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));
                    bool libChildOpen = ImGuiMCP::BeginChild("LibraryTrackList", ImVec2(0, 430), true);
                    if (libChildOpen) {
                        std::string lf = libFilter;
                        std::transform(lf.begin(), lf.end(), lf.begin(), [](unsigned char c){ return (char)std::tolower(c); });
                        size_t visibleTrackCount = 0;
                        for (const auto& libTrack : libTracks) {
                            std::string lower = libTrack;
                            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c){ return (char)std::tolower(c); });
                            if (lf.empty() || lower.find(lf) != std::string::npos) ++visibleTrackCount;
                        }
                        size_t renderedTrackCount = 0;
                        for (const auto& track : libTracks) {
                            std::string trackLower = track;
                            std::transform(trackLower.begin(), trackLower.end(), trackLower.begin(), [](unsigned char c){ return (char)std::tolower(c); });
                            if (!lf.empty() && trackLower.find(lf) == std::string::npos) continue;
                            ++renderedTrackCount;

                            std::string key = "Library|" + track;
                            bool enabled = (UI::DisabledTracks.count(key) == 0);
                            auto assigned = UI::LibraryAssignments.find(track);
                            int trackPoolCount = (assigned != UI::LibraryAssignments.end()) ? (int)assigned->second.size() : 0;

                            ImGuiMCP::PushID(track.c_str());

                            const float rowWidth = ImGuiMCP::GetContentRegionAvail().x;
                            const ImVec2 rowScreenStart = ImGuiMCP::GetCursorScreenPos();
                            const float estimatedRowHeight = ImGuiMCP::GetTextLineHeightWithSpacing() + 4.0f +
                                ImGuiMCP::GetFrameHeight() + 10.0f;
                            const bool rowHovered = ImGuiMCP::IsMouseHoveringRect(rowScreenStart,
                                ImVec2(rowScreenStart.x + rowWidth, rowScreenStart.y + estimatedRowHeight));

                            ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_Border, rowHovered ? kBorderSlateHover : kBorderSlate);
                            ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_TableBorderStrong, rowHovered ? kBorderSlateHover : kTableBorderStrong);
                            ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_TableBorderLight, rowHovered ? kBorderSlateHover : kTableBorderLight);
                            if (ImGuiMCP::BeginTable("DMF_SharedLibraryRow", 2,
                                    ImGuiMCP::ImGuiTableFlags_SizingStretchProp |
                                    ImGuiMCP::ImGuiTableFlags_BordersOuter |
                                    ImGuiMCP::ImGuiTableFlags_PadOuterX,
                                    ImVec2(rowWidth, 0.0f))) {
                                ImGuiMCP::TableSetupColumn("Track", ImGuiMCP::ImGuiTableColumnFlags_WidthStretch, 1.0f);
                                ImGuiMCP::TableSetupColumn("Pools", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 260.0f);
                                ImGuiMCP::TableNextRow();
                                ImGuiMCP::TableNextColumn();

                                if (ImGuiMCP::Checkbox("##libchk", &enabled)) {
                                    if (enabled) UI::DisabledTracks.erase(key);
                                    else UI::DisabledTracks.insert(key);
                                    Config::Save();
                                }
                                ImGuiMCP::SameLine();
                                if (track.rfind("Library/", 0) == 0) {
                                    MutedText("Library/");
                                    ImGuiMCP::SameLine(0.0f, 0.0f);
                                    ImGuiMCP::TextColored(kTrackFilenameWhite, "%s", track.c_str() + 8);
                                } else {
                                    ImGuiMCP::TextColored(kTrackFilenameWhite, "%s", track.c_str());
                                }

                                ImGuiMCP::Dummy(ImVec2(0.0f, 4.0f));
                                ImGuiMCP::PushStyleVar(ImGuiMCP::ImGuiStyleVar_ItemSpacing, ImVec2(11.0f, 6.0f));
                                ImGuiMCP::PushStyleVar(ImGuiMCP::ImGuiStyleVar_FramePadding, ImVec2(8.0f, 4.0f));

                                if (AccentSmallButton("Play", kPlayAccent, "Preview this shared Library track.")) {
                                    std::string fullPath = Audio::AudioEngine::GetSingleton().GetTrackFullPath("Library", track);
                                    if (fullPath.empty()) fullPath = track;
                                    Audio::AudioEngine::GetSingleton().ClearTrackCooldown(fullPath);
                                    Audio::AudioEngine::GetSingleton().PlayFile(fullPath, std::filesystem::path(track).filename().string(), 0.3f);
                                }
                                ImGuiMCP::SameLine();

                                if (AccentSmallButton("All Combat", kCombatAccent, "Assigns this track to every combat category pool (General, Phase2, Bosses, Dragons, LegendaryDragons, Undead, Vampires, Daedra, Dwarven, Falmer, Ghosts, Spriggans, Creatures, Animals, Giants, Trolls, Werewolves, CivilWar, CivilWarFinale, NPCs). Categories that already contain the track are skipped.")) {
                                    assignTrackTo(track, combatCats);
                                }
                                ImGuiMCP::SameLine();

                                if (AccentSmallButton("All Ambient", kAmbientAccent, "Assigns this track to every ambient/zone category pool (Inns, Cities, Shops, Dungeons, Towns, Exploration). Categories that already contain the track are skipped.")) {
                                    assignTrackTo(track, ambientCats);
                                }
                                ImGuiMCP::SameLine();

                                if (AccentSmallButton("All Bosses", kBossAccent, "Assigns this track to all boss pools: General Bosses (Bosses + GeneralBoss + General::Boss), Dragons, Legendary Dragons, and every per-category Combat/<Category>/Boss/ pool. Categories that already contain the track are skipped.")) {
                                    assignTrackTo(track, bossCats);
                                }
                                ImGuiMCP::SameLine();

                                if (AccentSmallButton("Assign To...", kGoldAccent, "Opens a checklist of every category and boss pool. Choose any combination, then click Apply to persist this track's assignments.")) {
                                    popupTrack = track;
                                    popupSelection.clear();
                                    for (const auto& cat : allAssignableCats) {
                                        if (UI::IsLibraryAssignedTo(track, cat)) popupSelection.push_back(cat);
                                    }
                                    assignPopupRequested = true;
                                }
                                ImGuiMCP::PopStyleVar(2);

                                ImGuiMCP::TableNextColumn();
                                if (trackPoolCount > 0) {
                                    ImGuiMCP::TextColored(kPoolActiveMint, "(%d active pool%s)", trackPoolCount, trackPoolCount == 1 ? "" : "s");
                                } else {
                                    MutedText("(no pools assigned)");
                                }

                                ImGuiMCP::Dummy(ImVec2(0.0f, 4.0f));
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
                                        preview += categoryDisplayName(cat);
                                        ++shown;
                                    }
                                }

                                ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_FrameBg, kSendToFrameBg);
                                ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_FrameBgHovered, kSendToFrameBgHovered);
                                ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_FrameBgActive, kSendToFrameBgActive);
                                ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_Border, kSendToBorderGold);
                                ImGuiMCP::SetNextItemWidth(-1.0f);
                                if (ImGuiMCP::BeginCombo("##SendToCombo", preview.c_str())) {
                                    MutedText("World / Ambient");
                                    for (const auto& cat : ambientCats) {
                                        bool selected = UI::IsLibraryAssignedTo(track, cat);
                                        std::string shown = categoryDisplayName(cat);
                                        std::string label = shown + (selected ? "  (assigned)" : "") + "##" + cat;
                                        if (ImGuiMCP::Selectable(label.c_str(), selected)) toggleAssignment(track, cat);
                                    }
                                    ImGuiMCP::Separator();
                                    MutedText("Combat");
                                    for (const auto& cat : combatCats) {
                                        bool selected = UI::IsLibraryAssignedTo(track, cat);
                                        std::string shown = categoryDisplayName(cat);
                                        std::string label = shown + (selected ? "  (assigned)" : "") + "##" + cat;
                                        if (ImGuiMCP::Selectable(label.c_str(), selected)) toggleAssignment(track, cat);
                                    }
                                    ImGuiMCP::Separator();
                                    MutedText("Boss Pools & Boss Subfolders");
                                    for (const auto& cat : bossCats) {
                                        // Base categories already appear in Combat above.
                                        if (cat == "Bosses" || cat == "Dragons" || cat == "LegendaryDragons") continue;
                                        if (std::find(combatCats.begin(), combatCats.end(), cat) != combatCats.end()) continue;
                                        bool selected = UI::IsLibraryAssignedTo(track, cat);
                                        std::string shown = categoryDisplayName(cat);
                                        std::string label = shown + (selected ? "  (assigned)" : "") + "##" + cat;
                                        if (ImGuiMCP::Selectable(label.c_str(), selected)) toggleAssignment(track, cat);
                                    }
                                    ImGuiMCP::EndCombo();
                                }
                                ImGuiMCP::PopStyleColor(4);

                                ImGuiMCP::EndTable();
                            }
                            ImGuiMCP::PopStyleColor(3);

                            ImGuiMCP::PopID();

                            if (renderedTrackCount < visibleTrackCount) {
                                ImGuiMCP::Dummy(ImVec2(0.0f, 8.0f));
                                ImGuiMCP::Separator();
                                ImGuiMCP::Dummy(ImVec2(0.0f, 8.0f));
                            }
                        }
                    }
                    ImGuiMCP::EndChild();
                    ImGuiMCP::PopStyleVar();

                    // Single shared assignment popup, opened and rendered in the same
                    // window/ID scope outside the row table and scrollable child.
                    if (assignPopupRequested) {
                        ImGuiMCP::OpenPopup("AssignToPopup");
                        assignPopupRequested = false;
                    }
                    ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_PopupBg, kPopupBgSolid);
                    ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_Border, kPopupBorderGold);
                    ImGuiMCP::PushStyleVar(ImGuiMCP::ImGuiStyleVar_PopupBorderSize, 1.0f);
                    ImGuiMCP::PushStyleVar(ImGuiMCP::ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 10.0f));
                    if (ImGuiMCP::BeginPopup("AssignToPopup",
                            ImGuiMCP::ImGuiWindowFlags_AlwaysAutoResize |
                            ImGuiMCP::ImGuiWindowFlags_NoSavedSettings)) {
                        const ImVec2 display = ImGuiMCP::GetIO()->DisplaySize;
                        const float fontSize = ImGuiMCP::GetFontSize();
                        const float rowHeight = ImGuiMCP::GetFrameHeightWithSpacing();

                        const float maxWidth = std::max(fontSize * 12.0f, display.x - 64.0f);
                        const float checklistWidth = std::min(maxWidth,
                            std::max(display.x * 0.45f, fontSize * 22.0f));

                        const float maxHeight = std::max(fontSize * 8.0f, display.y - rowHeight * 7.0f - 64.0f);
                        const float checklistHeight = std::min(maxHeight,
                            std::max(display.y * 0.30f, fontSize * 8.0f));
                        const ImVec2 checklistSize(checklistWidth, checklistHeight);

                        ImGuiMCP::Text("Assign shared track to pools:");
                        ImGuiMCP::PushTextWrapPos(ImGuiMCP::GetStyle()->WindowPadding.x + checklistWidth);
                        ImGuiMCP::TextUnformatted(popupTrack.c_str());
                        ImGuiMCP::PopTextWrapPos();
                        ImGuiMCP::Separator();

                        if (ImGuiMCP::SmallButton("Select All")) {
                            for (const auto& cat : allAssignableCats) addSelection(cat);
                        }
                        ImGuiMCP::SameLine();
                        if (ImGuiMCP::SmallButton("Clear")) {
                            popupSelection.clear();
                        }

                        auto renderCheckboxGroup = [&](const char* title, const std::vector<std::string>& cats) {
                            MutedText("%s", title);
                            for (const auto& cat : cats) {
                                bool checked = selectionHas(cat);
                                std::string shown = categoryDisplayName(cat);
                                if (cat == "GeneralBoss") {
                                    shown += " (legacy General boss alias)";
                                } else {
                                    auto bossPos = cat.find("::Boss");
                                    if (bossPos != std::string::npos) {
                                        shown += " (Combat/" + cat.substr(0, bossPos) + "/Boss/)";
                                    }
                                }
                                if (ImGuiMCP::Checkbox(shown.c_str(), &checked)) {
                                    if (checked) addSelection(cat);
                                    else removeSelection(cat);
                                }
                            }
                            ImGuiMCP::Spacing();
                        };

                        auto countChecked = [&](const std::vector<std::string>& cats) {
                            int count = 0;
                            for (const auto& cat : cats) {
                                if (selectionHas(cat)) ++count;
                            }
                            return count;
                        };
                        const int combatChecked = countChecked(combatCats) + countChecked(bossSubpools) +
                            (selectionHas("GeneralBoss") ? 1 : 0);
                        const int ambientChecked = countChecked(ambientCats);
                        const std::string combatTabLabel = "Combat (" + std::to_string(combatChecked) + ")###AssignCombatTab";
                        const std::string ambientTabLabel = "Ambient (" + std::to_string(ambientChecked) + ")###AssignAmbientTab";

                        if (ImGuiMCP::BeginTabBar("DMF_AssignCategoryTabs")) {
                            if (ImGuiMCP::BeginTabItem(combatTabLabel.c_str())) {
                                if (ImGuiMCP::SmallButton("All Combat")) {
                                    for (const auto& cat : combatCats) addSelection(cat);
                                    for (const auto& cat : bossSubpools) addSelection(cat);
                                    addSelection("GeneralBoss");
                                }
                                ImGuiMCP::SameLine();
                                if (ImGuiMCP::SmallButton("Clear Combat")) {
                                    for (const auto& cat : combatCats) removeSelection(cat);
                                    for (const auto& cat : bossSubpools) removeSelection(cat);
                                    removeSelection("GeneralBoss");
                                }

                                bool combatChildOpen = ImGuiMCP::BeginChild("##AssignToCombatChecklist", checklistSize, true);
                                if (combatChildOpen) {
                                    renderCheckboxGroup("Combat", combatCats);
                                    std::vector<std::string> bossChecklist = bossSubpools;
                                    addUnique(bossChecklist, "GeneralBoss");
                                    renderCheckboxGroup("Combat Boss Subfolders", bossChecklist);
                                }
                                ImGuiMCP::EndChild();
                                ImGuiMCP::EndTabItem();
                            }
                            if (ImGuiMCP::BeginTabItem(ambientTabLabel.c_str())) {
                                if (ImGuiMCP::SmallButton("All Ambient")) {
                                    for (const auto& cat : ambientCats) addSelection(cat);
                                }
                                ImGuiMCP::SameLine();
                                if (ImGuiMCP::SmallButton("Clear Ambient")) {
                                    for (const auto& cat : ambientCats) removeSelection(cat);
                                }

                                bool ambientChildOpen = ImGuiMCP::BeginChild("##AssignToAmbientChecklist", checklistSize, true);
                                if (ambientChildOpen) {
                                    renderCheckboxGroup("Ambient / World", ambientCats);
                                }
                                ImGuiMCP::EndChild();
                                ImGuiMCP::EndTabItem();
                            }
                            ImGuiMCP::EndTabBar();
                        }

                        ImGuiMCP::Separator();
                        if (ImGuiMCP::Button("Apply")) {
                            bool changed = false;
                            for (const auto& cat : allAssignableCats) {
                                bool want = selectionHas(cat);
                                bool have = UI::IsLibraryAssignedTo(popupTrack, cat);
                                if (want != have) {
                                    UI::ToggleLibraryAssignment(popupTrack, cat);
                                    changed = true;
                                }
                            }
                            if (changed) Config::Save();
                            ImGuiMCP::CloseCurrentPopup();
                        }
                        ImGuiMCP::SameLine();
                        if (ImGuiMCP::Button("Close")) {
                            ImGuiMCP::CloseCurrentPopup();
                        }
                        ImGuiMCP::SameLine();
                        MutedText("%zu pool(s) selected", popupSelection.size());
                        ImGuiMCP::EndPopup();
                    }
                    ImGuiMCP::PopStyleVar(2);
                    ImGuiMCP::PopStyleColor(2);

                    ImGuiMCP::Spacing();
                    MutedText("Tip: use All Combat / All Ambient / All Bosses for one-click bulk assignment, Assign To... for custom selections, or Send to... to toggle individual categories.");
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
                // Deferred selection changes are stored here and applied only after
                // all tables/panes have finished rendering. This avoids mutating UI
                // state (and invalidating iterators/pointers) mid-table.
                struct PendingSelection {
                    bool set = false;
                    std::string formKey;
                    std::string displayName;
                    std::string editorId;
                    std::vector<std::string> formKeys;
                };
                PendingSelection pendingSelection;

                ImGuiMCP::Spacing();
                WrappedHelpText(
                    "Assign Phase 1 / Phase 2 tracks to specific NPCs/bosses by FormID. Tracks are referenced by relative path (no file duplication). Grouped entries (same name+race) apply to all variants.",
                    "The NPC list is scanned from the full load order at game data load (TESDataHandler::GetFormArray<TESNPC>). Every named TESNPC record from A to Z is searchable. Use Rebuild NPC List after changing mods.");

                static char searchBuf[256] = "";
                if (BossSearchText.size() >= sizeof(searchBuf)) BossSearchText.resize(sizeof(searchBuf) - 1);
                std::strncpy(searchBuf, BossSearchText.c_str(), sizeof(searchBuf) - 1);
                searchBuf[sizeof(searchBuf) - 1] = '\0';
                if (MutedHintInput("##BossSearch", "Search by Name, EditorID, or FormID...", searchBuf, sizeof(searchBuf))) {
                    BossSearchText = searchBuf;
                }
                HelpMarker("Records with no name are always excluded; entries with EditorID or name starting with Test/Dummy/FX/Template are also excluded.");

                // Filter controls below the search bar.
                if (ImGuiMCP::Checkbox("Unique NPCs Only", &NpcUniqueOnly)) { }
                HelpMarker("Show only grouped entries whose TESNPC record has the Unique flag (kUnique).");
                ImGuiMCP::SameLine();
                if (ImGuiMCP::Checkbox("Assigned Only", &NpcAssignedOnly)) { }
                HelpMarker("Show only groups that already have a Phase 1/Phase 2 or category override assigned.");
                ImGuiMCP::SameLine();

                std::vector<std::string> pluginNames;
                pluginNames.reserve(32);
                for (const auto& e : NpcBrowserCache) {
                    for (const auto& p : e.variantPlugins) {
                        if (!p.empty() && std::find(pluginNames.begin(), pluginNames.end(), p) == pluginNames.end()) {
                            pluginNames.push_back(p);
                        }
                    }
                }
                std::sort(pluginNames.begin(), pluginNames.end());
                if (NpcPluginFilter != "All plugins" &&
                    std::find(pluginNames.begin(), pluginNames.end(), NpcPluginFilter) == pluginNames.end()) {
                    NpcPluginFilter = "All plugins";
                }
                ImGuiMCP::SetNextItemWidth(220.0f);
                if (ImGuiMCP::BeginCombo("Plugin##NpcPluginFilter", NpcPluginFilter.c_str())) {
                    if (ImGuiMCP::Selectable("All plugins", NpcPluginFilter == "All plugins")) {
                        NpcPluginFilter = "All plugins";
                    }
                    for (const auto& p : pluginNames) {
                        std::string label = p + "##plugin_" + p;
                        if (ImGuiMCP::Selectable(label.c_str(), NpcPluginFilter == p)) {
                            NpcPluginFilter = p;
                        }
                    }
                    ImGuiMCP::EndCombo();
                }

                if (ImGuiMCP::Button("Select Current Target / Nearby Boss")) {
                    RE::Actor* target = nullptr;
                    if (auto* crosshair = RE::CrosshairPickData::GetSingleton()) {
                        if (auto ref = crosshair->targetActor.get()) {
                            target = ref->As<RE::Actor>();
                        }
                    }
                    if (!target) {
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
                        pendingSelection.set = true;
                        pendingSelection.formKey = form ? MakeFormKey(form) : "";
                        pendingSelection.editorId = (ed && ed[0]) ? ed : "";
                        pendingSelection.displayName = (nm && nm[0]) ? nm : pendingSelection.editorId;
                        pendingSelection.formKeys.clear();
                        if (!pendingSelection.formKey.empty()) pendingSelection.formKeys.push_back(pendingSelection.formKey);
                        for (const auto& e : NpcBrowserCache) {
                            if (std::find(e.formKeys.begin(), e.formKeys.end(), pendingSelection.formKey) != e.formKeys.end()) {
                                pendingSelection.formKeys = e.formKeys;
                                pendingSelection.displayName = e.name;
                                pendingSelection.editorId = e.primaryEditorId;
                                break;
                            }
                        }
                    }
                }
                ImGuiMCP::SameLine();
                if (ImGuiMCP::Button("Rescan Tracks")) {
                    Audio::AudioEngine::GetSingleton().ScanDirectories();
                }
                ImGuiMCP::SameLine();
                if (ImGuiMCP::SmallButton("Rebuild NPC List")) { NpcBrowserCacheBuilt = false; }

                if (!NpcBrowserCacheBuilt) {
                    BuildNpcBrowserCache();
                }

                // Build assigned-form-key set once per frame for the Assigned Only filter.
                std::set<std::string> assignedFormKeys;
                for (const auto& ov : UI::Overrides) {
                    if (OverrideHasAnyAssignment(ov)) assignedFormKeys.insert(ov.formKey);
                }

                const std::string queryTrim = TrimCopy(BossSearchText);
                const std::string queryLower = ToLowerAscii(queryTrim);
                const bool queryIsFormId = LooksLikeFormIdQuery(queryTrim);
                const std::string queryFormHex = queryIsFormId ? NormalizeFormIdHex(queryTrim) : std::string{};
                const bool filterActive = !queryLower.empty() || NpcUniqueOnly || NpcAssignedOnly ||
                                          NpcPluginFilter != "All plugins";

                std::vector<const NpcBrowserEntry*> matched;
                matched.reserve(NpcBrowserCache.size());
                for (const auto& entry : NpcBrowserCache) {
                    if (!EntryMatchesSearch(entry, queryLower, queryIsFormId, queryFormHex)) continue;
                    if (NpcUniqueOnly && !entry.isUnique) continue;
                    if (NpcAssignedOnly) {
                        bool assigned = false;
                        for (const auto& fk : entry.formKeys) {
                            if (assignedFormKeys.count(fk) > 0) { assigned = true; break; }
                        }
                        if (!assigned) continue;
                    }
                    if (NpcPluginFilter != "All plugins") {
                        bool fromPlugin = false;
                        for (const auto& p : entry.variantPlugins) {
                            if (p == NpcPluginFilter) { fromPlugin = true; break; }
                        }
                        if (!fromPlugin) continue;
                    }
                    matched.push_back(&entry);
                }

                // Relevance sort: exact name > prefix > substring; tie-break alphabetically.
                if (!queryLower.empty()) {
                    std::sort(matched.begin(), matched.end(), [&](const NpcBrowserEntry* a, const NpcBrowserEntry* b) {
                        int pa = MatchPriority(*a, queryLower);
                        int pb = MatchPriority(*b, queryLower);
                        if (pa != pb) return pa < pb;
                        if (a->displayNameLower != b->displayNameLower) return a->displayNameLower < b->displayNameLower;
                        return a->primaryFormKey < b->primaryFormKey;
                    });
                }

                auto allTrackRefs = Audio::AudioEngine::GetSingleton().GetAllTrackRefs();

                // Batch assignment row (filter/search yielding 2+ groups).
                static std::string batchTrackRef;
                if (filterActive && matched.size() >= 2) {
                    if (!batchTrackRef.empty() &&
                        std::find(allTrackRefs.begin(), allTrackRefs.end(), batchTrackRef) == allTrackRefs.end()) {
                        batchTrackRef.clear();
                    }
                    if (batchTrackRef.empty()) {
                        for (const auto& fk : SelectedBossGroupFormKeys) {
                            if (auto* ov = FindOverride(fk)) {
                                if (!ov->phase1.empty()) { batchTrackRef = ov->phase1.front(); break; }
                            }
                        }
                        if (batchTrackRef.empty()) {
                            for (const auto* e : matched) {
                                for (const auto& fk : e->formKeys) {
                                    if (auto* ov = FindOverride(fk)) {
                                        if (!ov->phase1.empty()) { batchTrackRef = ov->phase1.front(); break; }
                                    }
                                }
                                if (!batchTrackRef.empty()) break;
                            }
                        }
                    }
                    ImGuiMCP::TextUnformatted("Batch track:");
                    ImGuiMCP::SameLine();
                    ImGuiMCP::SetNextItemWidth(300.0f);
                    const char* batchPreview = batchTrackRef.empty() ? "<select a track>" : batchTrackRef.c_str();
                    if (ImGuiMCP::BeginCombo("##BatchTrack", batchPreview)) {
                        for (const auto& r : allTrackRefs) {
                            std::string label = r + "##batch_" + r;
                            if (ImGuiMCP::Selectable(label.c_str(), r == batchTrackRef)) {
                                batchTrackRef = r;
                            }
                        }
                        ImGuiMCP::EndCombo();
                    }
                    ImGuiMCP::SameLine();
                    std::string batchLabel = "Assign Track to All Matching (" + std::to_string(matched.size()) + ")";
                    if (ImGuiMCP::Button(batchLabel.c_str())) {
                        if (!batchTrackRef.empty()) {
                            for (const auto* e : matched) {
                                ApplyGroupAssignment(e->formKeys, e->primaryFormKey, e->name,
                                    e->primaryEditorId, { batchTrackRef }, {});
                            }
                            Config::Save();
                        }
                    }
                    HelpMarker("Assigns the selected track as Phase 1 to every grouped entry currently matching the search and filters.");
                }

                // Side-by-side layout, sized from the remaining window height.
                float paneHeight = std::max(300.0f, ImGuiMCP::GetContentRegionAvail().y);
                struct ClipperGuard {
                    ImGuiMCP::ImGuiListClipper* ptr = nullptr;
                    ClipperGuard() : ptr(ImGuiMCP::ImGuiListClipperManager::Create()) {}
                    ~ClipperGuard() {
                        if (ptr) {
                            ImGuiMCP::ImGuiListClipperManager::End(ptr);
                            ImGuiMCP::ImGuiListClipperManager::Destroy(ptr);
                        }
                    }
                };

                if (ImGuiMCP::BeginChild("NPCListPane", ImVec2(330.0f, paneHeight), true)) {
                    ImGuiMCP::Text("NPC / Boss Browser (%zu / %zu)", matched.size(), NpcBrowserCache.size());
                    HelpMarker("Full load-order TESNPC list, grouped by same name + race. Example: Alduin (6 variants). Selecting a group assigns tracks to all its FormIDs.");
                    ImGuiMCP::Separator();

                    if (matched.empty()) {
                        MutedText("No NPC matches.");
                    } else {
                        auto drawEntry = [&](int index) {
                            const auto& entry = *matched[static_cast<size_t>(index)];
                            bool sel = !SelectedBossFormKey.empty() &&
                                std::find(entry.formKeys.begin(), entry.formKeys.end(), SelectedBossFormKey) != entry.formKeys.end();
                            std::string label = entry.displayName + "##npc_" + entry.primaryFormKey;
                            if (ImGuiMCP::Selectable(label.c_str(), sel)) {
                                // Defer the actual state change until after all tables finish.
                                pendingSelection.set = true;
                                pendingSelection.formKey = entry.primaryFormKey;
                                pendingSelection.displayName = entry.name;
                                pendingSelection.editorId = entry.primaryEditorId;
                                pendingSelection.formKeys = entry.formKeys;
                            }
                            if (ImGuiMCP::IsItemHovered()) {
                                if (ImGuiMCP::BeginTooltip()) {
                                    ImGuiMCP::PushTextWrapPos(ImGuiMCP::GetFontSize() * 28.0f);
                                    ImGuiMCP::Text("%zu variant(s) — applying assigns all FormIDs", entry.formKeys.size());
                                    ImGuiMCP::Separator();
                                    size_t n = 0;
                                    for (const auto& v : entry.variants) {
                                        const std::string line = v.first + "  " + (v.second.empty() ? "-" : v.second);
                                        ImGuiMCP::TextUnformatted(line.c_str());
                                        if (++n >= 12) {
                                            MutedText("... (%zu more)", entry.variants.size() - n);
                                            break;
                                        }
                                    }
                                    ImGuiMCP::PopTextWrapPos();
                                    ImGuiMCP::EndTooltip();
                                }
                            }
                        };

                        ClipperGuard clipper;
                        if (clipper.ptr) {
                            ImGuiMCP::ImGuiListClipperManager::Begin(clipper.ptr, static_cast<int>(matched.size()),
                                ImGuiMCP::GetTextLineHeightWithSpacing());
                            while (ImGuiMCP::ImGuiListClipperManager::Step(clipper.ptr)) {
                                const int begin = std::max(0, clipper.ptr->DisplayStart);
                                const int end = std::min(static_cast<int>(matched.size()), clipper.ptr->DisplayEnd);
                                for (int i = begin; i < end; ++i) drawEntry(i);
                            }
                            ImGuiMCP::ImGuiListClipperManager::End(clipper.ptr);
                        } else {
                            for (int i = 0; i < static_cast<int>(matched.size()); ++i) drawEntry(i);
                        }
                    }
                }
                ImGuiMCP::EndChild();

                ImGuiMCP::SameLine();
                if (ImGuiMCP::BeginChild("BossAssignPanel", ImVec2(0, paneHeight), true)) {
                    ImGuiMCP::Text("Selected: %s", SelectedBossName.empty() ? "<none>" : SelectedBossName.c_str());
                    MutedText("Primary EditorID: %s", SelectedBossEditorId.empty() ? "-" : SelectedBossEditorId.c_str());
                    MutedText("Primary FormKey: %s", SelectedBossFormKey.empty() ? "-" : SelectedBossFormKey.c_str());

                    std::vector<std::string> groupKeys = SelectedBossGroupFormKeys;
                    if (groupKeys.empty() && !SelectedBossFormKey.empty()) {
                        groupKeys.push_back(SelectedBossFormKey);
                    }

                    if (groupKeys.size() > 1) {
                        ImGuiMCP::TextColored(ImVec4(0.5f, 0.9f, 0.6f, 1.0f), "Grouped assignment: %zu variants", groupKeys.size());
                        HelpMarker("This selection groups NPC records with the same non-empty name and race. Saving applies the same Phase 1/Phase 2 assignment to every FormID in the group.");

                        static bool showGroupVariants = false;
                        if (ImGuiMCP::Button("Show variants")) {
                            showGroupVariants = !showGroupVariants;
                        }
                        if (showGroupVariants) {
                            if (ImGuiMCP::BeginChild("VariantList", ImVec2(0, 90), true)) {
                                for (const auto& fk : groupKeys) {
                                    std::string ed;
                                    for (const auto& e : NpcBrowserCache) {
                                        if (std::find(e.formKeys.begin(), e.formKeys.end(), fk) == e.formKeys.end()) continue;
                                        for (const auto& v : e.variants) { if (v.first == fk) { ed = v.second; break; } }
                                        break;
                                    }
                                    ImGuiMCP::TextUnformatted((fk + (ed.empty() ? "" : "  |  " + ed)).c_str());
                                }
                            }
                            ImGuiMCP::EndChild();
                        }
                    } else {
                        HelpMarker("Assign Phase 1/Phase 2 tracks to this NPC. Tracks are stored as relative paths (zero-copy).");
                    }

                    if (!SelectedBossFormKey.empty()) {
                        if (groupKeys.empty()) groupKeys.push_back(SelectedBossFormKey);

                        // Read the editable override state into local copies. Global
                        // Overrides are only mutated AFTER the table ends.
                        std::vector<std::string> editPhase1;
                        std::vector<std::string> editPhase2;
                        bool hasExistingOverride = false;
                        for (const auto& ov : UI::Overrides) {
                            if (ov.formKey == SelectedBossFormKey) {
                                editPhase1 = ov.phase1;
                                editPhase2 = ov.phase2;
                                hasExistingOverride = true;
                                break;
                            }
                        }
                        bool assignmentDirty = false;

                        static char trackFilter[128] = "";
                        MutedHintInput("##TrackFilter", "Filter tracks...", trackFilter, sizeof(trackFilter));
                        HelpMarker("Type to filter the track lists below. Click Play to preview a track.");
                        std::string tf = ToLowerAscii(trackFilter);

                        auto drawTrackList = [&](const char* label, std::vector<std::string>& refs) {
                            ImGuiMCP::PushID(label);
                            ImGuiMCP::Separator();
                            ImGuiMCP::Text("%s (%d)", label, static_cast<int>(refs.size()));
                            if (ImGuiMCP::BeginChild("TrackListChild", ImVec2(0, 160.0f), true)) {
                                bool any = false;
                                for (const auto& r : allTrackRefs) {
                                    std::string rLower = ToLowerAscii(r);
                                    if (!tf.empty() && rLower.find(tf) == std::string::npos) continue;
                                    any = true;
                                    bool checked = std::find(refs.begin(), refs.end(), r) != refs.end();
                                    std::string chk = "##track_" + r;
                                    if (ImGuiMCP::Checkbox(chk.c_str(), &checked)) {
                                        if (checked) {
                                            if (std::find(refs.begin(), refs.end(), r) == refs.end()) refs.push_back(r);
                                        } else {
                                            refs.erase(std::remove(refs.begin(), refs.end(), r), refs.end());
                                        }
                                        assignmentDirty = true;
                                    }
                                    ImGuiMCP::SameLine();
                                    ImGuiMCP::TextUnformatted(r.c_str());
                                    ImGuiMCP::SameLine(std::max(80.0f, ImGuiMCP::GetWindowWidth() - 78.0f));
                                    std::string playBtn = "Play##play_" + r;
                                    if (ImGuiMCP::SmallButton(playBtn.c_str())) {
                                        Audio::AudioEngine::GetSingleton().ClearTrackCooldown(r);
                                        Audio::AudioEngine::GetSingleton().PlayFile(r, std::filesystem::path(r).filename().string(), 0.2f);
                                    }
                                }
                                if (!any) MutedText("No matching tracks.");
                            }
                            ImGuiMCP::EndChild();
                            ImGuiMCP::PopID();
                        };

                        if (ImGuiMCP::BeginTable("PhaseAssignTable", 2,
                                ImGuiMCP::ImGuiTableFlags_Resizable | ImGuiMCP::ImGuiTableFlags_BordersInnerV,
                                ImVec2(0.0f, 0.0f))) {
                            ImGuiMCP::TableSetupColumn("Phase 1", ImGuiMCP::ImGuiTableColumnFlags_WidthStretch);
                            ImGuiMCP::TableSetupColumn("Phase 2", ImGuiMCP::ImGuiTableColumnFlags_WidthStretch);
                            ImGuiMCP::TableNextRow();
                            ImGuiMCP::TableNextColumn();
                            drawTrackList("Phase 1 Tracks", editPhase1);
                            ImGuiMCP::TableNextColumn();
                            drawTrackList("Phase 2 Tracks", editPhase2);
                            ImGuiMCP::EndTable();
                        } else {
                            drawTrackList("Phase 1 Tracks", editPhase1);
                            drawTrackList("Phase 2 Tracks", editPhase2);
                        }

                        // Deferred override mutation: safe to update all grouped FormIDs
                        // now that the table has ended.
                        if (assignmentDirty) {
                            ApplyGroupAssignment(groupKeys, SelectedBossFormKey, SelectedBossName,
                                SelectedBossEditorId, editPhase1, editPhase2);
                            Config::Save();
                            hasExistingOverride = !editPhase1.empty() || !editPhase2.empty() || hasExistingOverride;
                        }

                        ImGuiMCP::Spacing();
                        if (ImGuiMCP::Button("Save Overrides")) {
                            if (assignmentDirty || hasExistingOverride || !editPhase1.empty() || !editPhase2.empty()) {
                                ApplyGroupAssignment(groupKeys, SelectedBossFormKey, SelectedBossName,
                                    SelectedBossEditorId, editPhase1, editPhase2);
                                Config::Save();
                            }
                        }
                        ImGuiMCP::SameLine();
                        if (ImGuiMCP::Button("Clear Override for Selected")) {
                            for (const auto& fk : groupKeys) {
                                UI::Overrides.erase(std::remove_if(UI::Overrides.begin(), UI::Overrides.end(),
                                    [&](const BossMusicOverride& o) { return o.formKey == fk; }), UI::Overrides.end());
                            }
                            Config::Save();
                            editPhase1.clear();
                            editPhase2.clear();
                            hasExistingOverride = false;
                        }
                        ImGuiMCP::SameLine();
                        if (ImGuiMCP::Button("Stop Preview")) {
                            Audio::AudioEngine::GetSingleton().Stop(0.2f);
                        }
                    } else {
                        MutedText("Select an NPC/boss to assign tracks.");
                    }
                }
                ImGuiMCP::EndChild();

                // Apply the deferred NPC/target selection only after all tables and
                // panes have completed rendering.
                if (pendingSelection.set) {
                    SelectedBossFormKey = pendingSelection.formKey;
                    SelectedBossName = pendingSelection.displayName;
                    SelectedBossEditorId = pendingSelection.editorId;
                    SelectedBossGroupFormKeys = pendingSelection.formKeys;
                    if (SelectedBossGroupFormKeys.empty() && !SelectedBossFormKey.empty()) {
                        SelectedBossGroupFormKeys.push_back(SelectedBossFormKey);
                    }
                }

                ImGuiMCP::EndTabItem();
            }

            // =================================================================
            // PRESETS & RULES (v1.3.0)
            // =================================================================
            if (ImGuiMCP::BeginTabItem("Presets & Rules")) {
                ImGuiMCP::Spacing();
                if (ImGuiMCP::BeginTabBar("PresetsRulesSubTabs")) {

                    // ---------------------------------------------------------
                    // Modular JSON Presets
                    // ---------------------------------------------------------
                    if (ImGuiMCP::BeginTabItem("Presets")) {
                        static std::string presetStatus;
                        static bool presetStatusOk = true;

                        if (ImGuiMCP::Button("Refresh Presets")) {
                            auto res = Config::RefreshPresets();
                            presetStatus = res.message;
                            presetStatusOk = res.ok;
                        }
                        ImGuiMCP::SameLine();
                        MutedText("Folder: %s", Config::PresetsDirectory().c_str());
                        HelpMarkerBelow("Modular preset JSON files are loaded from Data/SKSE/Plugins/DynamicMusicFramework/Presets/*.json at game load and on Refresh. Enabled presets resolve by ascending priority (higher priority overrides lower on conflicts); your own main-config overrides always win. New presets default to enabled; enable/disable state is saved by filename.");

                        ImGuiMCP::Spacing();
                        PresetStatusLegend();
                        ImGuiMCP::Spacing();
                        if (UI::Presets.empty()) {
                            ImGuiMCP::TextWrapped("No presets loaded. Drop schemaVersion 1 preset JSON files into the Presets folder and click Refresh Presets.");
                        } else if (ImGuiMCP::BeginTable("PresetsTable", 8,
                                ImGuiMCP::ImGuiTableFlags_RowBg | ImGuiMCP::ImGuiTableFlags_BordersInnerH |
                                ImGuiMCP::ImGuiTableFlags_BordersInnerV | ImGuiMCP::ImGuiTableFlags_Resizable |
                                ImGuiMCP::ImGuiTableFlags_SizingStretchProp)) {
                            ImGuiMCP::TableSetupColumn("On", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 36.0f);
                            ImGuiMCP::TableSetupColumn("Preset", ImGuiMCP::ImGuiTableColumnFlags_WidthStretch, 1.0f);
                            ImGuiMCP::TableSetupColumn("Status", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 96.0f);
                            ImGuiMCP::TableSetupColumn("Author", ImGuiMCP::ImGuiTableColumnFlags_WidthStretch, 1.15f);
                            ImGuiMCP::TableSetupColumn("Version", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 64.0f);
                            ImGuiMCP::TableSetupColumn("Priority", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 58.0f);
                            ImGuiMCP::TableSetupColumn("Rules", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 64.0f);
                            ImGuiMCP::TableSetupColumn("Actions", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 112.0f);
                            const char* presetHeaders[] = {"On", "Preset", "Status", "Author", "Version", "Priority", "Rules", "Actions"};
                            ImGuiMCP::TableNextRow(ImGuiMCP::ImGuiTableRowFlags_Headers);
                            for (int col = 0; col < 8; ++col) {
                                ImGuiMCP::TableSetColumnIndex(col);
                                ImGuiMCP::TableHeader(presetHeaders[col]);
                                if (col == 2) {
                                    ItemTooltip(kPresetStatusHeaderTooltip);
                                }
                            }

                            for (const auto& p : UI::Presets) {
                                ImGuiMCP::TableNextColumn();
                                bool enabled = UI::IsPresetEnabled(p.fileName);
                                std::string chkId = "##enable_preset_" + p.fileName;
                                if (ImGuiMCP::Checkbox(chkId.c_str(), &enabled)) {
                                    UI::PresetStates[p.fileName] = enabled;
                                    Config::Save();
                                    presetStatus = std::string("Preset '") + p.presetName + "' " + (enabled ? "enabled." : "disabled.");
                                    presetStatusOk = true;
                                }
                                const auto ruleStatus = Config::GetPresetRuleStatus(p);
                                const int catTrackCount = ruleStatus.categoryTrackCount;

                                ImGuiMCP::TableNextColumn();
                                ImGuiMCP::TextUnformatted(p.presetName.c_str());
                                std::string desc = p.description.empty() ? "(No description provided)" : p.description;
                                desc += "\n\nFile: " + p.fileName;
                                desc += "\nPriority: " + std::to_string(p.priority);
                                desc += "\nStatus: " + std::string(PresetStatusLabel(ruleStatus.state));
                                desc += "\nPlugin rules: " + std::to_string(ruleStatus.pluginRuleCount);
                                desc += "\nNPC overrides: " + std::to_string(ruleStatus.npcOverrideCount);
                                desc += "\nCategory additions: " + std::to_string(ruleStatus.categoryCount) +
                                    " category(ies), " + std::to_string(ruleStatus.categoryTrackCount) + " track(s)";
                                desc += "\nActive winning rules: " + std::to_string(ruleStatus.activeRuleCount) +
                                    " / Shadowed rules: " + std::to_string(ruleStatus.shadowedRuleCount);
                                desc += "\nMissing audio tracks skipped: " + std::to_string(p.missingTrackCount);
                                if (!ruleStatus.enabled) {
                                    desc += "\n\nPreset is disabled; its rules are inactive.";
                                } else if (!ruleStatus.shadowedRules.empty()) {
                                    desc += "\n\nOverridden / shadowed rules:";
                                    for (const auto& line : ruleStatus.shadowedRules) {
                                        desc += "\n- " + line;
                                    }
                                }
                                HelpMarker(desc.c_str());

                                ImGuiMCP::TableNextColumn();
                                ImGuiMCP::TextColored(PresetStatusColor(ruleStatus.state), "%s",
                                    PresetStatusLabel(ruleStatus.state));
                                ItemTooltip(desc.c_str());

                                ImGuiMCP::TableNextColumn();
                                ImGuiMCP::TextUnformatted(p.author.empty() ? "-" : p.author.c_str());
                                ImGuiMCP::TableNextColumn();
                                ImGuiMCP::TextUnformatted(p.version.empty() ? "-" : p.version.c_str());
                                ImGuiMCP::TableNextColumn();
                                ImGuiMCP::Text("%d", p.priority);
                                ImGuiMCP::TableNextColumn();
                                if (p.missingTrackCount > 0) {
                                    ImGuiMCP::Text("%zu / %zu / %d (-%d missing)", p.pluginRules.size(), p.npcOverrides.size(), catTrackCount, p.missingTrackCount);
                                } else {
                                    ImGuiMCP::Text("%zu / %zu / %d", p.pluginRules.size(), p.npcOverrides.size(), catTrackCount);
                                }
                                ImGuiMCP::TableNextColumn();
                                std::string copyId = "Copy##copy_preset_" + p.fileName;
                                if (ImGuiMCP::SmallButton(copyId.c_str())) {
                                    auto res = Config::ImportPresetIntoMainConfig(p.fileName);
                                    presetStatus = res.message;
                                    presetStatusOk = res.ok;
                                }
                                HelpMarker("Copy preset rules to Config");
                            }
                            ImGuiMCP::EndTable();
                        }
                        if (!presetStatus.empty()) {
                            ImGuiMCP::Spacing();
                            ImGuiMCP::TextColored(presetStatusOk ? ImVec4(0.5f, 0.9f, 0.6f, 1.0f) : ImVec4(1.0f, 0.35f, 0.35f, 1.0f),
                                "%s", presetStatus.c_str());
                        }
                        ImGuiMCP::EndTabItem();
                    }

                    // ---------------------------------------------------------
                    // Plugin-Wide Rules
                    // ---------------------------------------------------------
                    if (ImGuiMCP::BeginTabItem("Plugin-Wide Rules")) {
                        static int editRuleIndex = -1;
                        static std::string editPlugin;
                        static bool editBossOnly = false;
                        static std::vector<std::string> editCombatTracks;
                        static std::vector<std::string> editBossTracks;
                        static std::vector<std::string> editPhase2Tracks;
                        static std::string rulesStatus;
                        static bool rulesStatusOk = true;

                        auto allTrackRefs = Audio::AudioEngine::GetSingleton().GetAllTrackRefs();

                        WrappedHelpText(
                            "Apply track sets to every enemy whose base TESNPC is defined by a plugin (case-insensitive filename). Direct NPC overrides and group overrides take priority; plugin rules beat category/General pools.",
                            "Priority chain: direct FormID/NPC override (yours > enabled presets) -> variant group override (yours > presets) -> plugin rule (yours > presets: bossTracks for boss-flagged actors, otherwise combatTracks when Boss Only is off; optional phase2Tracks) -> category pool / Combat\\<Category>\\Boss\\ -> Combat\\General\\. Loading a rule for an unloaded plugin keeps it saved and flags it as Plugin Not Loaded (inactive).");

                        if (ImGuiMCP::Button("New Rule")) {
                            editRuleIndex = -1;
                            editPlugin.clear();
                            editBossOnly = false;
                            editCombatTracks.clear();
                            editBossTracks.clear();
                            editPhase2Tracks.clear();
                            rulesStatus = "Editing a new plugin rule.";
                            rulesStatusOk = true;
                        }
                        ImGuiMCP::SameLine();
                        if (editRuleIndex >= 0 && editRuleIndex < static_cast<int>(UI::PluginRules.size())) {
                            MutedText("Editing saved rule #%d", editRuleIndex + 1);
                        } else {
                            MutedText("Editing new rule");
                        }

                        ImGuiMCP::SetNextItemWidth(300.0f);
                        const char* pluginPreview = editPlugin.empty() ? "<select plugin>" : editPlugin.c_str();
                        if (ImGuiMCP::BeginCombo("Plugin##PluginRulePlugin", pluginPreview)) {
                            bool pluginListed = editPlugin.empty();
                            for (const auto& plugin : UI::LoadedNpcPlugins) {
                                if (ToLowerAscii(plugin) == ToLowerAscii(editPlugin)) pluginListed = true;
                                std::string itemLabel = plugin + "##ruleplugin_" + plugin;
                                if (ImGuiMCP::Selectable(itemLabel.c_str(), ToLowerAscii(plugin) == ToLowerAscii(editPlugin))) {
                                    editPlugin = plugin;
                                }
                            }
                            if (!editPlugin.empty() && !pluginListed) {
                                std::string itemLabel = editPlugin + " (not loaded)##ruleplugin_unloaded";
                                if (ImGuiMCP::Selectable(itemLabel.c_str(), true)) {
                                    editPlugin = editPlugin;
                                }
                            }
                            ImGuiMCP::EndCombo();
                        }
                        ImGuiMCP::SameLine();
                        if (!editPlugin.empty() && !Config::IsPluginCurrentlyLoaded(editPlugin)) {
                            ImGuiMCP::TextColored(kMutedTextColor, "Plugin Not Loaded");
                        } else if (!editPlugin.empty()) {
                            ImGuiMCP::TextColored(ImVec4(0.5f, 0.9f, 0.6f, 1.0f), "Plugin Loaded");
                        }
                        HelpMarker("Dropdown lists loaded plugins that contain at least one TESNPC record. Manual saved plugin rules are automatically active whenever their plugin is loaded in the load order. Rules for unloaded plugins stay saved as inactive (Plugin Not Loaded) until the plugin loads.");

                        ImGuiMCP::Checkbox("Boss Only", &editBossOnly);
                        HelpMarker("When checked, this rule applies only to boss-flagged actors and its Combat Tracks list is ignored. When unchecked, Combat Tracks apply to non-boss enemies from this plugin.");

                        auto drawTrackSelector = [&](const char* label, std::vector<std::string>& tracks) {
                            ImGuiMCP::Spacing();
                            ImGuiMCP::TextUnformatted(label);
                            ImGuiMCP::SetNextItemWidth(360.0f);
                            std::string comboId = std::string("##addtrack_") + label;
                            if (ImGuiMCP::BeginCombo(comboId.c_str(), "<add track...>")) {
                                if (allTrackRefs.empty()) {
                                    MutedText("No tracks scanned.");
                                }
                                for (const auto& ref : allTrackRefs) {
                                    std::string itemId = ref + "##pick_" + label;
                                    if (ImGuiMCP::Selectable(itemId.c_str(), std::find(tracks.begin(), tracks.end(), ref) != tracks.end())) {
                                        if (std::find(tracks.begin(), tracks.end(), ref) == tracks.end()) {
                                            tracks.push_back(ref);
                                        }
                                    }
                                }
                                ImGuiMCP::EndCombo();
                            }
                            if (!tracks.empty()) {
                                for (size_t i = 0; i < tracks.size(); ) {
                                    ImGuiMCP::BulletText("%s", tracks[i].c_str());
                                    ImGuiMCP::SameLine();
                                    std::string rmId = std::string("x##rm_") + label + "_" + std::to_string(i);
                                    if (ImGuiMCP::SmallButton(rmId.c_str())) {
                                        tracks.erase(tracks.begin() + static_cast<std::ptrdiff_t>(i));
                                        continue;
                                    }
                                    ++i;
                                }
                            }
                        };
                        drawTrackSelector("Combat Tracks", editCombatTracks);
                        drawTrackSelector("Boss Tracks", editBossTracks);
                        drawTrackSelector("Phase 2 Tracks", editPhase2Tracks);

                        ImGuiMCP::Spacing();
                        if (ImGuiMCP::Button("Save Rule")) {
                            std::string plugin = TrimCopy(editPlugin);
                            if (plugin.empty()) {
                                rulesStatus = "Select a plugin before saving the rule.";
                                rulesStatusOk = false;
                            } else {
                                UI::PluginRule rule;
                                rule.plugin = plugin;
                                rule.bossOnly = editBossOnly;
                                rule.combatTracks = editCombatTracks;
                                rule.bossTracks = editBossTracks;
                                rule.phase2Tracks = editPhase2Tracks;
                                int targetIndex = -1;
                                if (editRuleIndex >= 0 && editRuleIndex < static_cast<int>(UI::PluginRules.size())) {
                                    targetIndex = editRuleIndex;
                                } else {
                                    for (int i = 0; i < static_cast<int>(UI::PluginRules.size()); ++i) {
                                        if (ToLowerAscii(TrimCopy(UI::PluginRules[i].plugin)) == ToLowerAscii(plugin)) {
                                            targetIndex = i;
                                            break;
                                        }
                                    }
                                }
                                if (targetIndex >= 0) {
                                    UI::PluginRules[targetIndex] = rule;
                                    editRuleIndex = targetIndex;
                                    rulesStatus = "Updated plugin rule for " + plugin + ".";
                                } else {
                                    UI::PluginRules.push_back(rule);
                                    editRuleIndex = static_cast<int>(UI::PluginRules.size()) - 1;
                                    rulesStatus = "Added plugin rule for " + plugin + ".";
                                }
                                Config::Save();
                                rulesStatusOk = true;
                            }
                        }
                        ImGuiMCP::SameLine();
                        if (ImGuiMCP::Button("Remove Rule") && editRuleIndex >= 0 &&
                            editRuleIndex < static_cast<int>(UI::PluginRules.size())) {
                            std::string removed = UI::PluginRules[editRuleIndex].plugin;
                            UI::PluginRules.erase(UI::PluginRules.begin() + editRuleIndex);
                            editRuleIndex = -1;
                            editPlugin.clear();
                            editBossOnly = false;
                            editCombatTracks.clear();
                            editBossTracks.clear();
                            editPhase2Tracks.clear();
                            Config::Save();
                            rulesStatus = "Removed plugin rule for " + removed + ".";
                            rulesStatusOk = true;
                        }
                        if (!rulesStatus.empty()) {
                            ImGuiMCP::SameLine();
                            ImGuiMCP::TextColored(rulesStatusOk ? ImVec4(0.5f, 0.9f, 0.6f, 1.0f) : ImVec4(1.0f, 0.35f, 0.35f, 1.0f),
                                "%s", rulesStatus.c_str());
                        }

                        ImGuiMCP::Spacing();
                        StyledSeparatorText("Saved Plugin Rules");
                        int editRequest = -1;
                        int removeRequest = -1;
                        if (UI::PluginRules.empty()) {
                            MutedText("No plugin-wide rules saved yet.");
                        } else {
                            float rulesTableHeight = ImGuiMCP::GetTextLineHeightWithSpacing() *
                                (static_cast<float>(UI::PluginRules.size()) + 2.0f) + 8.0f;
                            rulesTableHeight = std::min(rulesTableHeight, 320.0f);
                            if (ImGuiMCP::BeginTable("PluginRulesTable", 7,
                                    ImGuiMCP::ImGuiTableFlags_RowBg | ImGuiMCP::ImGuiTableFlags_BordersInnerH |
                                    ImGuiMCP::ImGuiTableFlags_BordersInnerV | ImGuiMCP::ImGuiTableFlags_Resizable |
                                    ImGuiMCP::ImGuiTableFlags_SizingStretchProp | ImGuiMCP::ImGuiTableFlags_ScrollY,
                                    ImVec2(0.0f, rulesTableHeight))) {
                                ImGuiMCP::TableSetupColumn("Plugin", ImGuiMCP::ImGuiTableColumnFlags_WidthStretch, 1.6f);
                                ImGuiMCP::TableSetupColumn("Status", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 98.0f);
                                ImGuiMCP::TableSetupColumn("Boss Only", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 88.0f);
                                ImGuiMCP::TableSetupColumn("Combat", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 58.0f);
                                ImGuiMCP::TableSetupColumn("Boss", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 50.0f);
                                ImGuiMCP::TableSetupColumn("Phase 2", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 62.0f);
                                ImGuiMCP::TableSetupColumn("Actions", ImGuiMCP::ImGuiTableColumnFlags_WidthFixed, 150.0f);
                                ImGuiMCP::TableHeadersRow();

                                for (int i = 0; i < static_cast<int>(UI::PluginRules.size()); ++i) {
                                    const auto& r = UI::PluginRules[i];
                                    const bool loaded = Config::IsPluginCurrentlyLoaded(r.plugin);
                                    const auto overriddenPresets = Config::GetEnabledPresetsForPluginRule(r.plugin);
                                    const std::string presetNames = JoinCommaList(overriddenPresets);
                                    ImGuiMCP::TableNextColumn();
                                    ImGuiMCP::TextUnformatted(r.plugin.c_str());
                                    if (!presetNames.empty()) {
                                        ImGuiMCP::SameLine();
                                        std::string suffix = "(overrides preset: " + presetNames + ")";
                                        MutedText("%s", suffix.c_str());
                                    }
                                    ImGuiMCP::TableNextColumn();
                                    std::string statusTip;
                                    if (loaded) {
                                        statusTip = "Plugin is loaded. This manual rule is active. Overrides any preset rule for this plugin; direct NPC/group overrides still take priority.";
                                        if (!presetNames.empty()) {
                                            statusTip += "\nOverrides enabled preset rule(s): " + presetNames + ".";
                                        }
                                    } else {
                                        statusTip = "Plugin is not currently loaded in the load order. This rule is saved but inactive until the plugin loads.";
                                        if (!presetNames.empty()) {
                                            statusTip += "\nIf loaded, it would override enabled preset rule(s): " + presetNames + ".";
                                        }
                                    }
                                    ImGuiMCP::TextColored(loaded ? ImVec4(0.5f, 0.9f, 0.6f, 1.0f) : kMutedTextColor,
                                        "%s", loaded ? "Active" : "Unloaded");
                                    HelpMarker(statusTip.c_str());
                                    ImGuiMCP::TableNextColumn();
                                    ImGuiMCP::TextUnformatted(r.bossOnly ? "Yes" : "No");
                                    ImGuiMCP::TableNextColumn();
                                    ImGuiMCP::Text("%zu", r.combatTracks.size());
                                    ImGuiMCP::TableNextColumn();
                                    ImGuiMCP::Text("%zu", r.bossTracks.size());
                                    ImGuiMCP::TableNextColumn();
                                    ImGuiMCP::Text("%zu", r.phase2Tracks.size());
                                    ImGuiMCP::TableNextColumn();
                                    std::string editId = "Edit##edit_rule_" + std::to_string(i);
                                    if (ImGuiMCP::SmallButton(editId.c_str())) editRequest = i;
                                    ImGuiMCP::SameLine();
                                    std::string delId = "Remove##del_rule_" + std::to_string(i);
                                    if (ImGuiMCP::SmallButton(delId.c_str())) removeRequest = i;
                                }
                                ImGuiMCP::EndTable();
                            }
                        }

                        if (editRequest >= 0 && editRequest < static_cast<int>(UI::PluginRules.size())) {
                            const auto& r = UI::PluginRules[editRequest];
                            editRuleIndex = editRequest;
                            editPlugin = r.plugin;
                            editBossOnly = r.bossOnly;
                            editCombatTracks = r.combatTracks;
                            editBossTracks = r.bossTracks;
                            editPhase2Tracks = r.phase2Tracks;
                            rulesStatus = "Loaded plugin rule for " + r.plugin + " into the editor.";
                            rulesStatusOk = true;
                        }
                        if (removeRequest >= 0 && removeRequest < static_cast<int>(UI::PluginRules.size())) {
                            std::string removed = UI::PluginRules[removeRequest].plugin;
                            UI::PluginRules.erase(UI::PluginRules.begin() + removeRequest);
                            editRuleIndex = -1;
                            editPlugin.clear();
                            Config::Save();
                            rulesStatus = "Removed plugin rule for " + removed + ".";
                            rulesStatusOk = true;
                        }
                        ImGuiMCP::EndTabItem();
                    }

                    // ---------------------------------------------------------
                    // Export & Import
                    // ---------------------------------------------------------
                    if (ImGuiMCP::BeginTabItem("Export & Import")) {
                        static char exportName[256] = "";
                        static bool includeSettings = false;
                        static std::string exportStatus;
                        static bool exportStatusOk = true;
                        static std::string importStatus;
                        static bool importStatusOk = true;
                        static int importMode = 0; // 0 = Merge, 1 = Replace All
                        static bool overwriteConflicts = false;
                        static std::string selectedImportFile;
                        static std::vector<std::string> exportFiles;
                        static bool exportFilesLoaded = false;

                        WrappedHelpText(
                            "Share your Dynamic Music Framework setup as a schemaVersion 1 JSON file. Exports are written atomically (temporary file then replace) into Data/SKSE/Plugins/DynamicMusicFramework/Exports/.",
                            "Exports include schemaVersion, npcOverrides, pluginRules, and categoryAssignments (shared library assignments, disabled tracks, preset toggle states). Volume and general settings are optional. Matching audio tracks and plugins are validated on import and reported without crashing.");

                        StyledSeparatorText("Export");
                        ImGuiMCP::SetNextItemWidth(360.0f);
                        MutedHintInput("##ExportFileName", "dmf_backup_YYYYMMDD_HHMMSS.json (blank = timestamped)", exportName, sizeof(exportName));
                        ImGuiMCP::SameLine();
                        if (ImGuiMCP::SmallButton("Timestamp")) {
                            std::string def = Config::DefaultExportFileName();
                            std::strncpy(exportName, def.c_str(), sizeof(exportName) - 1);
                            exportName[sizeof(exportName) - 1] = '\0';
                        }
                        ImGuiMCP::Checkbox("Include Volume & General Settings", &includeSettings);
                        HelpMarker("When enabled, the export's settings block also stores enable state, volumes, fade durations, vanilla combat mute, phase 2 options, shuffle, ambient, and OStim auto-pause.");
                        if (ImGuiMCP::Button("Export Config")) {
                            auto res = Config::ExportConfig(exportName, includeSettings);
                            exportStatus = res.message;
                            exportStatusOk = res.ok;
                            exportFiles = Config::ListExportFiles();
                            exportFilesLoaded = true;
                        }
                        if (!exportStatus.empty()) {
                            ImGuiMCP::SameLine();
                            ImGuiMCP::TextColored(exportStatusOk ? ImVec4(0.5f, 0.9f, 0.6f, 1.0f) : ImVec4(1.0f, 0.35f, 0.35f, 1.0f),
                                "%s", exportStatus.c_str());
                        }

                        ImGuiMCP::Spacing();
                        StyledSeparatorText("Import");
                        if (!exportFilesLoaded) {
                            exportFiles = Config::ListExportFiles();
                            exportFilesLoaded = true;
                        }
                        if (!selectedImportFile.empty() &&
                            std::find(exportFiles.begin(), exportFiles.end(), selectedImportFile) == exportFiles.end()) {
                            selectedImportFile.clear();
                        }
                        ImGuiMCP::SetNextItemWidth(360.0f);
                        const char* importPreview = selectedImportFile.empty() ? "<select an export file>" : selectedImportFile.c_str();
                        if (ImGuiMCP::BeginCombo("##ImportFile", importPreview)) {
                            if (exportFiles.empty()) {
                                MutedText("No .json files in Exports/.");
                            }
                            for (const auto& f : exportFiles) {
                                std::string itemId = f + "##importfile_" + f;
                                if (ImGuiMCP::Selectable(itemId.c_str(), selectedImportFile == f)) {
                                    selectedImportFile = f;
                                }
                            }
                            ImGuiMCP::EndCombo();
                        }
                        ImGuiMCP::SameLine();
                        if (ImGuiMCP::SmallButton("Refresh")) {
                            exportFiles = Config::ListExportFiles();
                            exportFilesLoaded = true;
                            importStatus = "Refreshed Exports/ (" + std::to_string(exportFiles.size()) + " file(s)).";
                            importStatusOk = true;
                        }
                        ImGuiMCP::SameLine();
                        MutedText("Exports: %s", Config::ExportsDirectory().c_str());

                        ImGuiMCP::RadioButton("Merge (Recommended)", &importMode, 0);
                        ImGuiMCP::SameLine();
                        ImGuiMCP::Checkbox("Overwrite Conflicts", &overwriteConflicts);
                        HelpMarker("Merge keeps your existing entries and adds everything new from the export. Existing NPC overrides, plugin rules, library assignments, and preset states are kept unless Overwrite Conflicts is checked. Leave off to protect your current setup.");
                        ImGuiMCP::RadioButton("Replace All (backs up current config automatically)", &importMode, 1);
                        HelpMarker("Replace All first copies DynamicBossMusic.json to DynamicBossMusic.json.bak (and boss_overrides.json to .bak if present), then replaces your NPC overrides, plugin rules, category assignments, preset states, and optional settings with the export. Missing audio files and unloaded plugins are reported but do not prevent the import.");

                        std::string importBtn = importMode == 0 ? "Import (Merge)" : "Import (Replace All)";
                        if (ImGuiMCP::Button(importBtn.c_str())) {
                            if (selectedImportFile.empty()) {
                                importStatus = "Select an export file from Exports/ first.";
                                importStatusOk = false;
                            } else {
                                auto res = Config::ImportConfig(selectedImportFile, importMode == 0, overwriteConflicts);
                                importStatus = res.message;
                                importStatusOk = res.ok;
                            }
                        }
                        if (!importStatus.empty()) {
                            ImGuiMCP::SameLine();
                            ImGuiMCP::TextColored(importStatusOk ? ImVec4(0.5f, 0.9f, 0.6f, 1.0f) : ImVec4(1.0f, 0.35f, 0.35f, 1.0f),
                                "%s", importStatus.c_str());
                        }
                        ImGuiMCP::EndTabItem();
                    }
                    ImGuiMCP::EndTabBar();
                }
                ImGuiMCP::EndTabItem();
            }

            ImGuiMCP::EndTabBar();
        }

        if (!Settings.enabled) {
            ImGuiMCP::EndDisabled();
        }

        ImGuiMCP::PopStyleColor(6);
    }
}
