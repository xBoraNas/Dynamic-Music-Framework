#include "LoadGate.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

namespace DynamicBossMusic::LoadGate {
    namespace {
        std::atomic<bool> g_loading{ false };
        std::atomic<bool> g_needsPostLoadResync{ false };
        std::atomic<long long> g_postLoadReadyAtMs{ 0 };

        long long NowMs() {
            using namespace std::chrono;
            return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
        }

        bool IsLoadMenuOpen() {
            auto* ui = RE::UI::GetSingleton();
            if (!ui) return false;
            return ui->IsMenuOpen("Loading Menu") || ui->IsMenuOpen("Main Menu") || ui->IsMenuOpen("Fader Menu");
        }
    }

    void MarkLoading() {
        g_loading.store(true, std::memory_order_release);
        g_needsPostLoadResync.store(false, std::memory_order_release);
        g_postLoadReadyAtMs.store(0, std::memory_order_release);
        SKSE::log::info("[DMF LoadGate] load started -> gate on");
    }

    void MarkPostLoad() {
        g_loading.store(false, std::memory_order_release);
        g_postLoadReadyAtMs.store(NowMs() + 2000, std::memory_order_release);
        g_needsPostLoadResync.store(true, std::memory_order_release);
        SKSE::log::info("[DMF LoadGate] post-load/new-game -> settle window 2000ms");
    }

    bool IsGameLoadingOrSettling() {
        if (g_loading.load(std::memory_order_acquire)) return true;
        if (IsLoadMenuOpen()) {
            // Re-arm settle window while loading/fader/menu transition is active.
            g_postLoadReadyAtMs.store(NowMs() + 2000, std::memory_order_release);
            g_needsPostLoadResync.store(true, std::memory_order_release);
            return true;
        }
        const auto readyAt = g_postLoadReadyAtMs.load(std::memory_order_acquire);
        if (readyAt == 0) return false;
        if (NowMs() < readyAt) return true;
        return false;
    }

    bool ConsumePostLoadResync() {
        if (IsGameLoadingOrSettling()) return false;
        bool expected = true;
        if (g_needsPostLoadResync.compare_exchange_strong(expected, false, std::memory_order_acq_rel)) {
            SKSE::log::info("[DMF LoadGate] settle complete -> running one post-load resync");
            return true;
        }
        return false;
    }
}
