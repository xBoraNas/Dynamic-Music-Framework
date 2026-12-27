#include "HotkeyManager.h"

#include "AmbientDetector.h"
#include "AudioEngine.h"
#include "ConfigManager.h"
#include "MenuUI.h"
#include "LoadGate.h"
#include "MusicDetector.h"

#include <SKSE/SKSE.h>
#include <chrono>

namespace DynamicBossMusic::Hotkey {
    namespace {
        class HotkeyListener : public RE::BSTEventSink<RE::InputEvent*> {
        public:
            static HotkeyListener* GetSingleton() {
                static HotkeyListener singleton;
                return &singleton;
            }

            RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event,
                                                  RE::BSTEventSource<RE::InputEvent*>*) override {
                if (!a_event) return RE::BSEventNotifyControl::kContinue;

                const bool binding = _binding.load(std::memory_order_acquire);
                const std::uint32_t hotkey = UI::Settings.rescanHotkey;
                if (!binding && hotkey == 0) {
                    return RE::BSEventNotifyControl::kContinue;
                }

                if (UI::IsHotkeyCaptureBlocked(binding)) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                if (LoadGate::IsGameLoadingOrSettling()) {
                    return RE::BSEventNotifyControl::kContinue;
                }

                for (auto* event = *a_event; event; event = event->next) {
                    if (event->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) continue;
                    const auto* button = event->AsButtonEvent();
                    if (!button || !button->IsDown()) continue;
                    if (button->GetDevice() != RE::INPUT_DEVICE::kKeyboard) continue;

                    const std::uint32_t key = button->GetIDCode();
                    if (binding) {
                        _binding.store(false, std::memory_order_release);
                        if (key == 0x01) { // Esc cancels bind
                            SKSE::log::info("[DMF Hotkey] bind cancelled");
                            return RE::BSEventNotifyControl::kContinue;
                        }
                        UI::Settings.rescanHotkey = key;
                        Config::Save();
                        SKSE::log::info("[DMF Hotkey] rescan hotkey bound to dx scancode {} ({})", key, GetKeyName(key));
                        return RE::BSEventNotifyControl::kContinue;
                    }

                    if (key == hotkey) {
                        const auto now = std::chrono::steady_clock::now();
                        if (_lastTrigger.time_since_epoch().count() != 0 &&
                            (now - _lastTrigger) < std::chrono::milliseconds(1000)) {
                            return RE::BSEventNotifyControl::kContinue;
                        }
                        _lastTrigger = now;

                        if (auto* task = SKSE::GetTaskInterface()) {
                            task->AddTask([]() { RunRescanSync(); });
                        }
                    }
                }

                return RE::BSEventNotifyControl::kContinue;
            }

            void StartBind() { _binding.store(true, std::memory_order_release); }
            void StopBind() { _binding.store(false, std::memory_order_release); }
            bool IsBinding() const { return _binding.load(std::memory_order_acquire); }

        private:
            static void RunRescanSync() {
                if (LoadGate::IsGameLoadingOrSettling()) return;
                auto* ambient = Ambient::AmbientDetector::GetSingleton();
                auto* combat = Combat::MusicDetector::GetSingleton();
                auto& engine = Audio::AudioEngine::GetSingleton();

                ambient->HandleExternalMusicCompatibility();
                ambient->ResetOStimSceneState();

                auto* player = RE::PlayerCharacter::GetSingleton();
                const bool inCombat = player && player->IsInCombat();
                const bool externalBlocked = ambient->ShouldDeferCombatMusicForExternal();
                const bool combatMusicEnabled = UI::Settings.enabled && UI::Settings.enableCombatMusic;

                if (inCombat && combatMusicEnabled && !externalBlocked) {
                    combat->RescanAndSyncCombatNow();
                    SKSE::log::info("[DMF Hotkey] manual rescan -> combat sync (inCombat=true externalBlocked=false)");
                } else if (!inCombat) {
                    if (combat->IsEncounterActive() || engine.HasCombatPlayback()) {
                        combat->ForceEndEncounter();
                    }
                    ambient->NotifySettingChanged();
                    SKSE::log::info("[DMF Hotkey] manual rescan -> no combat; cleared stale combat and synced ambient");
                } else {
                    combat->ValidateActiveBosses();
                    ambient->NotifySettingChanged();
                    SKSE::log::info("[DMF Hotkey] manual rescan -> combat present but sync deferred/disabled (combatEnabled={} externalBlocked={})",
                        combatMusicEnabled, externalBlocked);
                }
            }

            std::atomic<bool> _binding{ false };
            std::chrono::steady_clock::time_point _lastTrigger{};
        };
    }

    void Register() {
        auto* mgr = RE::BSInputDeviceManager::GetSingleton();
        if (!mgr) {
            SKSE::log::warn("[DMF Hotkey] BSInputDeviceManager unavailable; rescan hotkey not registered");
            return;
        }
        mgr->AddEventSink<RE::InputEvent*>(HotkeyListener::GetSingleton());
        SKSE::log::info("[DMF Hotkey] input listener registered");
    }

    void RequestBind() { HotkeyListener::GetSingleton()->StartBind(); }
    void CancelBind() { HotkeyListener::GetSingleton()->StopBind(); }
    bool IsBinding() { return HotkeyListener::GetSingleton()->IsBinding(); }

    const char* GetKeyName(std::uint32_t dxScanCode) {
        static const char* names[256] = {
            "None","Esc","1","2","3","4","5","6","7","8","9","0","-","=","Backspace","Tab",
            "Q","W","E","R","T","Y","U","I","O","P","[","]","Enter","L Ctrl","A","S",
            "D","F","G","H","J","K","L",";","'","`","L Shift","\\","Z","X","C","V",
            "B","N","M",",",".","/","R Shift","Num *","L Alt","Space","CapsLock","F1","F2","F3","F4",
            "F5","F6","F7","F8","F9","F10","NumLock","ScrollLock","Num 7","Num 8","Num 9","Num -","Num 4","Num 5","Num 6","Num +",
            "Num 1","Num 2","Num 3","Num 0","Num .",nullptr,nullptr,"F11","F12",nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,
            nullptr,nullptr,nullptr,nullptr,"F13","F14","F15",nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,
            nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,
            nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,"Num Enter","R Ctrl",nullptr,nullptr,
            nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,"Prev Track",nullptr,
            nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,"Next Track",nullptr,nullptr,"Num Enter","R Ctrl",nullptr,nullptr,
            "Mute","Calculator","Play/Pause",nullptr,"Stop",nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,"Volume Down",nullptr,
            "Volume Up",nullptr,"Web Home","Num ,",nullptr,"Num /",nullptr,"SysRq","R Alt",nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,
            nullptr,nullptr,nullptr,nullptr,nullptr,"Pause",nullptr,"Home","Up","PgUp",nullptr,"Left",nullptr,"Right",nullptr,"End",
            "Down","PgDn","Insert","Delete",nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,"L Win","R Win","Apps",nullptr,"Sleep",
            nullptr,nullptr,nullptr,nullptr,nullptr,"Browser Search","Browser Favorites","Browser Refresh","Browser Stop","Browser Forward","Browser Back","My Computer","Mail","Media Select",nullptr,nullptr
        };
        if (dxScanCode < 256 && names[dxScanCode]) return names[dxScanCode];
        if (dxScanCode == 0) return "None";
        return "Unknown";
    }
}
