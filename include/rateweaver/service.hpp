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

/// \brief Routing policy for all conversions and polling interval for the optional worker.
struct RateServiceOptions {
    RouterOptions routing;
    std::chrono::milliseconds process_interval{100}; ///< Positive, independent of provider cadence.
};

/// \brief Settings for one persistent HTTP client and its refresh schedule.
struct ProviderOptions {
    RefreshOptions refresh;
    long timeout_seconds = 15;
    long connect_timeout_seconds = 5;
    long retry_attempts = 2;
    long retry_delay_ms = 250;
    /// \brief Synchronous registration hook for headers, TLS, proxies and similar settings.
    /// The reference is borrowed for this call only. Do not submit requests here.
    /// The service applies its admission and sequential limit settings afterwards.
    std::function<void(kurlyk::HttpClient&)> configure_client;
};

/// \brief A published graph and its own QuoteBook revision.
struct RatesUpdatedEvent {
    std::uint64_t revision = 0;
    std::shared_ptr<const QuoteGraph> graph;
};

/// \brief One completed provider refresh, including HTTP 304 and failures.
struct ProviderResultEvent {
    std::string source_id;
    RefreshResult result;
};

/// \brief Refreshes independent providers and shares immutable graphs with readers.
///
/// Initialize Kurlyk before registering providers. The host owns network progress
/// and teardown independently of the service's manual or background mode.
/// Parsers and event handlers run on the processing thread without service locks.
/// A handler may read rates, replace handlers or request stop. Handler exceptions
/// are contained individually. Event references are borrowed until return.
class RateService final {
public:
    /// \brief Creates an idle service. The worker interval must be positive.
    explicit RateService(RateServiceOptions options = {})
        : m_state(std::make_shared<State>(std::move(options))) {}

    ~RateService() { stop(); }

    RateService(const RateService&) = delete;
    RateService& operator=(const RateService&) = delete;

    /// \brief Registers a dedicated client before the first process() or start().
    /// \throws std::logic_error If registration is closed.
    /// \throws std::invalid_argument For invalid provider settings or a duplicate source.
    void add_provider(Provider provider, ProviderOptions options = {}) {
        const auto state = m_state;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            check_registration(*state, provider.source_id);
        }
        if (provider.source_id.empty() || provider.url.empty() || !provider.parse ||
            options.refresh.min_interval_ms < 0 || options.refresh.max_body_bytes == 0 ||
            options.timeout_seconds < 0 || options.connect_timeout_seconds < 0 ||
            options.retry_attempts < 0 || options.retry_delay_ms < 0) {
            throw std::invalid_argument("Invalid RateService provider or refresh settings");
        }
        auto client = std::make_unique<kurlyk::HttpClient>();
        client->set_timeout(options.timeout_seconds);
        client->set_connect_timeout(options.connect_timeout_seconds);
        client->set_retry_attempts(options.retry_attempts, options.retry_delay_ms);
        if (options.configure_client) options.configure_client(*client);
        // A new request may be queued while the previous native callback returns.
        client->set_max_in_flight(0);
        client->set_rate_limit(0, 1000, kurlyk::RateLimitType::RL_GENERAL, true);

        const auto source_id = provider.source_id;
        auto refresh = std::make_unique<KurlykRefresh>(
            state->book, *client, std::move(provider), options.refresh);
        ProviderSlot slot{source_id, std::move(client), std::move(refresh)};
        // The configuration hook can re-enter the service. Commit only if still idle.
        std::lock_guard<std::mutex> lock(state->mutex);
        check_registration(*state, source_id);
        state->providers.push_back(std::move(slot));
    }

    /// \brief Selects manual mode on first use and advances one nonblocking pass.
    /// \return False for background mode, overlapping or nested calls, or after stop().
    /// \note Call from the host loop outside Kurlyk callbacks. Never drives Kurlyk.
    bool process() {
        const auto state = m_state;
        return process_once(*state, Mode::Manual);
    }

    /// \brief Starts an immediate pass followed by interruptible timed waits.
    /// \return False if either processing mode has already been selected or stopped.
    bool start() {
        const auto state = m_state;
        std::lock_guard<std::mutex> lock(state->mutex);
        if (state->mode != Mode::Idle) return false;
        // The new thread takes this same lock before its first pass. A failed
        // thread construction leaves registration and manual mode available.
        state->worker = std::thread([state] { worker_loop(*state); });
        state->mode = Mode::Background;
        return true;
    }

    /// \brief Permanently closes registration, cancels owned requests and stops delivery.
    /// From a parser or handler this only requests stop. An external caller waits
    /// for the active pass and joins the worker, even after a prior stop request.
    /// Native cancellation is asynchronous. Destroy the service before Kurlyk teardown.
    void stop() noexcept {
        const auto state = m_state;
        bool on_processor;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->mode = Mode::Stopped;
            on_processor = state->processor == std::this_thread::get_id();
        }
        state->changed.notify_all();
        // Registration is now closed. KurlykRefresh::stop is concurrent and idempotent.
        for (auto& slot : state->providers) slot.refresh->stop();
        if (on_processor) return;

        // Only external callers participate in the barrier. A handler can still
        // request stop while another thread is already waiting for it.
        std::call_once(state->drained, [&] {
            if (state->worker.joinable()) {
                state->worker.join();
            } else {
                std::unique_lock<std::mutex> lock(state->mutex);
                state->changed.wait(lock, [&] { return state->processor == std::thread::id{}; });
            }
        });
    }

    /// \brief True while background processing is selected and stop has not been requested.
    bool is_running() const noexcept {
        std::lock_guard<std::mutex> lock(m_state->mutex);
        return m_state->mode == Mode::Background;
    }

    /// \brief At least one nonempty snapshot exists. Individual routes can still fail.
    bool is_ready() const noexcept { return static_cast<bool>(snapshot()); }

    /// \brief Uses one snapshot per call. Returns NoRoute before the first publication.
    ConversionResult convert(double amount, std::string_view from,
                             std::string_view to) const {
        const auto graph = snapshot();
        if (!graph) return {};
        return RateRouter(*graph, m_state->options.routing).convert(amount, from, to);
    }

    /// \brief Returns the converted value of one unit, or empty on failure.
    std::optional<double> get_rate(std::string_view from, std::string_view to) const {
        return convert(1.0, from, to).amount;
    }

    /// \brief Retains the graph and its revision across updates, stop and destruction.
    std::shared_ptr<const QuoteGraph> snapshot() const noexcept {
        return std::atomic_load(&m_state->graph);
    }

    /// \brief Replaces the graph handler. An empty function clears it.
    void set_on_updated(std::function<void(const RatesUpdatedEvent&)> callback) {
        set_handler(m_state->on_updated, std::move(callback));
    }

    /// \brief Replaces the provider handler. An empty function clears it.
    void set_on_provider_result(std::function<void(const ProviderResultEvent&)> callback) {
        set_handler(m_state->on_provider_result, std::move(callback));
    }

private:
    enum class Mode { Idle, Manual, Background, Stopped };

    struct ProviderSlot {
        std::string source_id;
        std::unique_ptr<kurlyk::HttpClient> client;
        std::unique_ptr<KurlykRefresh> refresh; // Destroyed before its borrowed client.
    };

    template<class Event>
    using Handler = std::shared_ptr<const std::function<void(const Event&)>>;

    struct State {
        explicit State(RateServiceOptions config) : options(std::move(config)) {
            if (options.process_interval.count() <= 0)
                throw std::invalid_argument("RateService process interval must be positive");
        }

        ~State() {
            // Only possible when a handler released the last facade owner.
            // At this point the worker has finished its loop and cannot join itself.
            if (worker.joinable()) worker.detach();
        }

        const RateServiceOptions options;
        QuoteBook book;
        std::vector<ProviderSlot> providers;
        std::shared_ptr<const QuoteGraph> graph;
        bool graph_dirty = false; // Only the active pass reads or writes this flag.
        Handler<RatesUpdatedEvent> on_updated;
        Handler<ProviderResultEvent> on_provider_result;
        std::mutex mutex;
        std::condition_variable changed;
        Mode mode = Mode::Idle;
        std::thread::id processor;
        std::thread worker;
        std::once_flag drained;
    };

    static void check_registration(const State& state, const std::string& id) {
        if (state.mode != Mode::Idle)
            throw std::logic_error("RateService provider registration is closed");
        for (const auto& slot : state.providers) {
            if (slot.source_id == id)
                throw std::invalid_argument("Duplicate RateService provider source ID");
        }
    }

    template<class Event>
    static void set_handler(Handler<Event>& target, std::function<void(const Event&)> callback) {
        Handler<Event> next;
        if (callback) next = std::make_shared<const std::function<void(const Event&)>>(std::move(callback));
        std::atomic_store(&target, std::move(next));
    }

    template<class Event>
    static void notify(State& state, const Handler<Event>& target, const Event& event) {
        // Retain the callable without copying user-defined captures under a lock.
        const auto handler = std::atomic_load(&target);
        if (!handler) return;
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            if (state.mode == Mode::Stopped) return;
        }
        try { (*handler)(event); } catch (...) {} // One failing subscriber cannot suppress the next event.
    }

    struct EndPass {
        State& state;
        ~EndPass() {
            std::lock_guard<std::mutex> lock(state.mutex);
            state.processor = {};
            if (state.mode == Mode::Stopped) state.changed.notify_all();
        }
    };

    static bool process_once(State& state, Mode caller) {
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            if (state.mode == Mode::Idle) state.mode = Mode::Manual;
            if (state.mode != caller || state.processor != std::thread::id{}) return false;
            state.processor = std::this_thread::get_id();
        }
        // Reserve the entire pass including dispatch, without locking across parsers.
        EndPass finish{state};
        std::vector<ProviderResultEvent> results;
        for (auto& slot : state.providers) {
            if (auto result = slot.refresh->poll()) {
                if (result->status == RefreshStatus::Updated) state.graph_dirty = true;
                results.push_back({slot.source_id, std::move(*result)});
            }
            if (!slot.refresh->busy()) slot.refresh->start();
        }

        std::shared_ptr<const QuoteGraph> updated;
        if (state.graph_dirty) {
            // Only Updated publishes a nonempty batch. Build once per pass and
            // retain the old graph on failure. The next pass retries construction.
            updated = std::make_shared<const QuoteGraph>(state.book.snapshot());
            std::lock_guard<std::mutex> lock(state.mutex);
            if (state.mode == Mode::Stopped) return true;
            std::atomic_store(&state.graph, updated);
            state.graph_dirty = false;
        }
        for (const auto& event : results) notify(state, state.on_provider_result, event);
        if (updated) notify(state, state.on_updated, RatesUpdatedEvent{updated->revision(), updated});
        return true;
    }

    static void worker_loop(State& state) {
        for (;;) {
            try {
                if (!process_once(state, Mode::Background)) return;
            } catch (...) {
                // Unexpected processing errors leave the last snapshot readable.
                // Wait for the next tick even on failure.
            }
            std::unique_lock<std::mutex> lock(state.mutex);
            if (state.changed.wait_for(lock, state.options.process_interval,
                    [&] { return state.mode == Mode::Stopped; })) return;
        }
    }

    const std::shared_ptr<State> m_state;
};

} // namespace rateweaver
