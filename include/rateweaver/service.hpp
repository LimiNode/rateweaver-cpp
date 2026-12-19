#pragma once

/// \file service.hpp
/// \brief High-level provider-refresh and currency-conversion facade.

#include <rateweaver/routing.hpp>
#include <rateweaver/runtime.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace rateweaver {

/// \brief Service-wide options.
struct RateServiceOptions {
    RouterOptions routing;
    std::chrono::milliseconds process_interval{100};
};

/// \brief Per-provider transport and refresh options.
struct ProviderOptions {
    RefreshOptions refresh;
    long timeout_seconds = 15;
    long connect_timeout_seconds = 5;
    long retry_attempts = 2;
    long retry_delay_ms = 250;
    std::function<void(kurlyk::HttpClient&)> configure_client;
};

/// \brief Published immutable graph notification.
struct RatesUpdatedEvent {
    std::uint64_t revision = 0;
    std::shared_ptr<const QuoteGraph> graph;
};

/// \brief One terminal provider refresh notification.
struct ProviderResultEvent {
    std::string source_id;
    RefreshResult result;
};

/// \brief Owns provider refreshers and exposes a thread-safe conversion facade.
///
/// The service does not initialize or tear down the global Kurlyk runtime. The
/// embedding application chooses `kurlyk::init(true)` for the background mode,
/// or `kurlyk::init(false)` and its own `kurlyk::process()` loop for manual mode.
/// `process()` only advances RateWeaver refresh state and never calls the global
/// Kurlyk processor itself.
class RateService final {
public:
    explicit RateService(RateServiceOptions options = {})
        : m_state(std::make_shared<State>(std::move(options))) {}

    ~RateService() { stop(); }

    RateService(const RateService&) = delete;
    RateService& operator=(const RateService&) = delete;

    /// \brief Registers a provider before the first process/start call.
    /// \throws std::logic_error after processing has begun.
    /// \throws std::invalid_argument for an empty or duplicate source ID.
    void add_provider(Provider provider, ProviderOptions options = {}) {
        const auto state = m_state;
        if (provider.source_id.empty() || provider.url.empty() || !provider.parse) {
            throw std::invalid_argument("RateService provider requires source_id, url and parse");
        }
        auto client = std::make_unique<kurlyk::HttpClient>();
        client->set_timeout(options.timeout_seconds);
        client->set_connect_timeout(options.connect_timeout_seconds);
        client->set_retry_attempts(options.retry_attempts, options.retry_delay_ms);
        // Sequential limits queue a later refresh instead of rejecting it while
        // a provider's previous callback is returning.
        client->set_max_in_flight(0);
        client->set_rate_limit(0, 1000, kurlyk::RateLimitType::RL_GENERAL, true);
        if (options.configure_client) options.configure_client(*client);

        const std::string source_id = provider.source_id;
        auto refresh = std::make_unique<KurlykRefresh>(
            state->book, *client, std::move(provider), options.refresh);
        std::lock_guard<std::mutex> lock(state->lifecycle_mutex);
        if (state->started_processing.load(std::memory_order_acquire) ||
            state->stop_requested.load(std::memory_order_acquire)) {
            throw std::logic_error("RateService providers must be registered before processing starts");
        }
        for (const auto& slot : state->providers) {
            if (slot.source_id == source_id) {
                throw std::invalid_argument("RateService provider source_id is already registered");
            }
        }
        state->providers.push_back(ProviderSlot{source_id, std::move(client), std::move(refresh)});
    }

    /// \brief Processes providers once on the calling thread.
    /// \note This method does not call `kurlyk::process()`.
    void process() {
        const auto state = m_state;
        state->started_processing.store(true, std::memory_order_release);
        PendingEvents events;
        {
            std::lock_guard<std::recursive_mutex> lock(state->process_mutex);
            events = process_once(*state);
        }
        dispatch(*state, std::move(events));
    }

    /// \brief Starts the optional background process loop.
    /// \return False when already running or after the terminal stop().
    bool start() {
        const auto state = m_state;
        std::lock_guard<std::mutex> lock(state->stop_mutex);
        if (state->stop_requested.load(std::memory_order_acquire) ||
            state->running.load(std::memory_order_acquire)) return false;
        if (state->started_processing.exchange(true, std::memory_order_acq_rel)) return false;
        state->running.store(true, std::memory_order_release);
        try {
            state->worker = std::thread([state] { worker_loop(state); });
        } catch (...) {
            state->running.store(false, std::memory_order_release);
            throw;
        }
        return true;
    }

    /// \brief Permanently stops refreshes and the optional worker.
    /// \note It never stops the global Kurlyk runtime.
    void stop() noexcept {
        const auto state = m_state;
        std::unique_lock<std::mutex> stop_lock(state->stop_mutex);
        state->stop_requested.store(true, std::memory_order_release);
        state->running.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(state->lifecycle_mutex);
            for (auto& slot : state->providers) {
                if (slot.refresh) {
                    try { slot.refresh->stop(); } catch (...) {}
                }
            }
        }
        state->condition.notify_all();
        std::thread worker;
        if (state->worker.joinable()) worker = std::move(state->worker);
        stop_lock.unlock();
        if (!worker.joinable()) return;
        if (worker.get_id() == std::this_thread::get_id()) {
            worker.detach();
            return;
        }
        try { worker.join(); } catch (...) {}
    }

    bool is_running() const noexcept {
        return m_state->running.load(std::memory_order_acquire);
    }

    bool is_ready() const noexcept {
        return static_cast<bool>(std::atomic_load_explicit(
            &m_state->graph, std::memory_order_acquire));
    }

    /// \brief Converts using one immutable graph snapshot.
    ConversionResult convert(double amount, std::string_view from,
                             std::string_view to) const {
        const auto graph = std::atomic_load_explicit(&m_state->graph, std::memory_order_acquire);
        if (!graph) return ConversionResult{};
        return RateRouter(*graph, m_state->options.routing).convert(amount, from, to);
    }

    /// \brief Returns the effective rate, or empty when no usable route exists.
    std::optional<double> get_rate(std::string_view from, std::string_view to) const {
        const auto result = convert(1.0, from, to);
        if (!result) return std::nullopt;
        return result.amount;
    }

    /// \brief Returns the current immutable graph snapshot, if one is published.
    std::shared_ptr<const QuoteGraph> snapshot() const noexcept {
        return std::atomic_load_explicit(&m_state->graph, std::memory_order_acquire);
    }

    void set_on_updated(std::function<void(const RatesUpdatedEvent&)> callback) {
        std::lock_guard<std::mutex> lock(m_state->callback_mutex);
        m_state->on_updated = std::move(callback);
    }

    void set_on_provider_result(std::function<void(const ProviderResultEvent&)> callback) {
        std::lock_guard<std::mutex> lock(m_state->callback_mutex);
        m_state->on_provider_result = std::move(callback);
    }

private:
    struct ProviderSlot {
        std::string source_id;
        std::unique_ptr<kurlyk::HttpClient> client;
        std::unique_ptr<KurlykRefresh> refresh;
    };

    struct State {
        explicit State(RateServiceOptions options_) : options(std::move(options_)) {
            if (options.process_interval.count() <= 0) options.process_interval = std::chrono::milliseconds(1);
        }
        QuoteBook book;
        RateServiceOptions options;
        std::vector<ProviderSlot> providers;
        std::shared_ptr<const QuoteGraph> graph;
        std::uint64_t graph_revision = 0;
        std::mutex lifecycle_mutex;
        std::recursive_mutex process_mutex;
        std::mutex callback_mutex;
        std::mutex stop_mutex;
        std::condition_variable condition;
        std::function<void(const RatesUpdatedEvent&)> on_updated;
        std::function<void(const ProviderResultEvent&)> on_provider_result;
        std::thread worker;
        std::atomic<bool> started_processing{false};
        std::atomic<bool> stop_requested{false};
        std::atomic<bool> running{false};
    };

    struct PendingEvents {
        std::vector<ProviderResultEvent> results;
        std::shared_ptr<const QuoteGraph> updated_graph;
    };

    static void worker_loop(const std::shared_ptr<State>& state) noexcept {
        while (!state->stop_requested.load(std::memory_order_acquire)) {
            PendingEvents events;
            try {
                {
                    std::lock_guard<std::recursive_mutex> lock(state->process_mutex);
                    events = process_once(*state);
                }
                dispatch(*state, std::move(events));
            } catch (...) {
                // A failed allocation or callback must not terminate the host
                // process through the service worker.
            }
            std::unique_lock<std::mutex> lock(state->stop_mutex);
            state->condition.wait_for(lock, state->options.process_interval, [&] {
                return state->stop_requested.load(std::memory_order_acquire);
            });
        }
        state->running.store(false, std::memory_order_release);
    }

    static PendingEvents process_once(State& state) {
        PendingEvents pending;
        if (state.stop_requested.load(std::memory_order_acquire)) return pending;
        bool changed = false;
        for (auto& slot : state.providers) {
            if (state.stop_requested.load(std::memory_order_acquire)) break;
            try {
                if (const auto result = slot.refresh->poll()) {
                    changed = changed || result->status == RefreshStatus::Updated;
                    pending.results.push_back(ProviderResultEvent{slot.source_id, *result});
                }
                if (!slot.refresh->busy()) {
                    const auto status = slot.refresh->start();
                    if (status == RefreshStatus::Started) {
                        // The first start is intentionally attempted immediately.
                    }
                }
            } catch (const std::exception& error) {
                RefreshResult result;
                result.status = RefreshStatus::NetworkError;
                result.diagnostic = error.what();
                pending.results.push_back(ProviderResultEvent{slot.source_id, std::move(result)});
            } catch (...) {
                RefreshResult result;
                result.status = RefreshStatus::NetworkError;
                result.diagnostic = "provider processing failed";
                pending.results.push_back(ProviderResultEvent{slot.source_id, std::move(result)});
            }
        }

        if (changed) {
            try {
                const auto snapshot = state.book.snapshot();
                if (snapshot.revision != state.graph_revision) {
                    pending.updated_graph = std::make_shared<const QuoteGraph>(snapshot);
                    std::atomic_store_explicit(&state.graph, pending.updated_graph, std::memory_order_release);
                    state.graph_revision = snapshot.revision;
                }
            } catch (...) {
                // Keep the last valid graph when a new graph cannot be built.
            }
        }

        return pending;
    }

    static void dispatch(State& state, PendingEvents pending) {
        std::function<void(const ProviderResultEvent&)> on_result;
        std::function<void(const RatesUpdatedEvent&)> on_updated;
        {
            std::lock_guard<std::mutex> lock(state.callback_mutex);
            on_result = state.on_provider_result;
            on_updated = state.on_updated;
        }
        if (on_result) {
            for (const auto& event : pending.results) {
                try { on_result(event); } catch (...) {}
            }
        }
        if (pending.updated_graph && on_updated) {
            RatesUpdatedEvent event{pending.updated_graph->revision(), std::move(pending.updated_graph)};
            try { on_updated(event); } catch (...) {}
        }
    }

    std::shared_ptr<State> m_state;
};

} // namespace rateweaver
