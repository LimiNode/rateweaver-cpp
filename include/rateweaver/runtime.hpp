#pragma once

#include <rateweaver/core/quote_book.hpp>
#include <rateweaver/core/types.hpp>
#include <rateweaver/providers/common.hpp>
#include <kurlyk.hpp>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

/// \file runtime.hpp
/// \brief Refreshes one provider through a host-owned Kurlyk HTTP client.
/// \note The implementation lives in this domain umbrella.

namespace rateweaver {

/// \brief Configuration for one persistent provider client.
struct RefreshOptions {
    /// Minimum monotonic time between starts, including failed attempts.
    ts_ms_t min_interval_ms = 60000;
    /// Maximum decoded response body size for each native HTTP attempt.
    std::size_t max_body_bytes = 1024 * 1024;
    /// Allow a partial batch to replace the entire previous source.
    bool accept_partial = false;
    /// Optional per-attempt native receive-memory budget. Zero keeps the
    /// client's configured value unchanged.
    std::size_t max_receive_memory_bytes = 0;
};

/// \brief Start decisions and terminal outcomes. Only Updated publishes a new batch.
enum class RefreshStatus {
    Started, Updated, NotModified, NotDue, Busy, Cancelled, Stopped,
    InvalidOptions, NetworkError, Timeout, HttpError, ResponseTooLarge,
    ParseError, NoData, PartialData, PublicationRejected, ReceiveMemoryLimitExceeded
};

/// \brief One terminal result. HTTP 200 alone does not imply successful reception.
struct RefreshResult {
    RefreshStatus status = RefreshStatus::NoData;
    long http_status = 0;
    long attempts = 0;
    ParseStatus parse_status = ParseStatus::NoData;
    std::size_t rejected_entries = 0;
    std::error_code native_error;
    std::string diagnostic;

    /// \brief Reports whether an update or a validated 304 succeeded.
    explicit operator bool() const noexcept {
        return status == RefreshStatus::Updated || status == RefreshStatus::NotModified;
    }
};

/// \brief Nonblocking refresh and host-thread publication through a dedicated native client.
/// Configure the client's headers, limits, retries and timeouts before construction.
/// Construction sets the URL, streaming, body limit and valid 304 status.
/// A nonzero receive budget also overrides the client default for future requests.
/// Keep the client and book alive through every host call; callbacks own only state.
/// Host calls start/poll serially. cancel/stop may also run concurrently with them.
/// The monotonic clock runs on host/start; the UTC clock runs on native/final.
/// UTC clock captures must survive callback drain, and must not destroy/wait on
/// the client. Both clocks run outside RateWeaver's mutex.
/// Destroy the client on its owning host thread, never from a network callback.
/// See docs/kurlyk-limitations.md for cancellation and receive budget semantics.
class KurlykRefresh final {
public:
    /// \brief Binds a provider and configures its dedicated client once.
    /// \param book Destination for complete, accepted batches.
    /// \param client Persistent client owned and drained by the caller.
    /// \param provider Source ID, feed URL and host-thread parser.
    /// \param options Cadence, partial batch policy and native receive limits.
    /// \param utc_clock Completion time source, called on the Kurlyk processor.
    /// \param monotonic_clock Start time source, called on the host thread.
    KurlykRefresh(QuoteBook& book, kurlyk::HttpClient& client, Provider provider,
                  RefreshOptions options = {},
                  std::function<ts_ms_t()> utc_clock = current_time_ms,
                  std::function<ts_ms_t()> monotonic_clock = monotonic_time_ms)
        : m_state(std::make_shared<State>(book, std::move(provider), options,
                  std::move(utc_clock), std::move(monotonic_clock))),
          m_client(client) {
        client.set_host(m_state->provider.url);
        client.set_streaming(true);
        client.set_max_response_body_bytes(options.max_body_bytes);
        if (options.max_receive_memory_bytes != 0) {
            client.set_max_receive_memory_bytes(options.max_receive_memory_bytes);
        }
        client.add_valid_status(304);
    }

    KurlykRefresh(const KurlykRefresh&) = delete;
    KurlykRefresh& operator=(const KurlykRefresh&) = delete;
    ~KurlykRefresh() { stop(); }

    /// \brief Starts an attempt without waiting for HTTP completion.
    /// \return Started requires polling, even when native admission fails.
    ///         Other statuses have no new result to collect.
    RefreshStatus start() {
        const auto state = m_state;
        auto& client = m_client;
        auto operation = std::make_shared<Operation>();
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->stopped) return RefreshStatus::Stopped;
            if (state->current) return RefreshStatus::Busy;
            if (state->provider.source_id.empty() || state->provider.url.empty() ||
                !state->provider.parse || !state->utc_clock || !state->monotonic_clock ||
                state->options.min_interval_ms < 0 ||
                state->options.max_body_bytes == 0) {
                return RefreshStatus::InvalidOptions;
            }
            state->current = operation;
        }
        ExceptionCleanup cleanup{state, operation};
        const auto started_tick = state->monotonic_clock();
        kurlyk::Headers headers;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->stopped || operation->cancelled) {
                state->current.reset();
                return state->stopped ? RefreshStatus::Stopped : RefreshStatus::Cancelled;
            }
            if (!due(*state, started_tick)) {
                state->current.reset();
                return RefreshStatus::NotDue;
            }
            state->last_attempt_tick = started_tick;
            operation->etag = state->etag;
            if (!operation->etag.empty()) headers.emplace("If-None-Match", operation->etag);
        }
        // Network callbacks never access the book, client or KurlykRefresh object.
        std::uint64_t request_id = 0;
        std::string submission_error;
        try {
            request_id = client.request_with_id("GET", "", {}, headers, {},
                [state, operation](kurlyk::HttpResponsePtr response) {
                    receive(state, operation, std::move(response));
                });
            if (request_id == 0) submission_error = "kurlyk rejected request admission";
        } catch (const std::exception& error) {
            submission_error = error.what();
        } catch (...) {
            submission_error = "kurlyk request submission failed";
        }
        bool cancel_after_submission = false;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (request_id == 0) {
                // A rejected submission has no native callback to wait for.
                operation->submission_error = std::move(submission_error);
                operation->ready = true;
            } else if (!operation->ready) {
                // Cancellation can arrive before the native ID is available.
                operation->request_id = request_id;
                cancel_after_submission = operation->cancelled;
            }
        }
        if (cancel_after_submission) cancel_native(request_id);
        return RefreshStatus::Started;
    }

    /// \brief Takes one available result and publishes on the caller's thread.
    /// \return Empty while waiting or idle. A terminal result clears busy(),
    ///         including after cancellation or native submission failure.
    std::optional<RefreshResult> poll() {
        const auto state = m_state;
        std::shared_ptr<Operation> operation;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            operation = state->current;
            if (!operation || !operation->ready || operation->processing) return std::nullopt;
            if (operation->cancelled) {
                auto result = metadata(*operation);
                result.status = state->stopped ? RefreshStatus::Stopped : RefreshStatus::Cancelled;
                state->current.reset();
                return result;
            }
            operation->processing = true;
        }
        ExceptionCleanup cleanup{state, operation};
        auto result = metadata(*operation);
        const auto& response = operation->response;
        ParseResult parsed;
        std::string etag;
        try {
            if (!response) {
                result.status = RefreshStatus::NetworkError;
                result.diagnostic = operation->submission_error;
            } else if (response->error_code) {
                result.status = native_failure(*response);
                result.diagnostic = result.status == RefreshStatus::HttpError
                    ? "HTTP " + std::to_string(response->status_code) : response->error_message;
            } else if (!operation->retrieved_at) {
                result.status = RefreshStatus::ParseError;
                result.diagnostic = operation->completion_error;
            } else if (response->status_code == 304) {
                result.status = operation->etag.empty() ? RefreshStatus::HttpError : RefreshStatus::NotModified;
            } else if (response->status_code != 200) {
                result.status = RefreshStatus::HttpError;
            } else {
                // Parsing may re-enter cancel/stop. Publication rechecks the fence.
                parsed = state->provider.parse(response->content, *operation->retrieved_at);
                result.parse_status = parsed.status;
                result.rejected_entries = parsed.rejected_entries;
                result.diagnostic = parsed.diagnostic;
                result.status = parse_outcome(parsed, state->options.accept_partial);
                const auto found = response->headers.find("ETag");
                if (found != response->headers.end()) etag = found->second;
            }
        } catch (const std::exception& error) {
            result.status = RefreshStatus::ParseError;
            result.diagnostic = error.what();
        } catch (...) {
            result.status = RefreshStatus::ParseError;
            result.diagnostic = "Clock or parser threw an unknown exception";
        }
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->stopped) result.status = RefreshStatus::Stopped;
            else if (operation->cancelled) result.status = RefreshStatus::Cancelled;
            else if (result.status == RefreshStatus::Updated) {
                const auto published = state->book.replace_source(state->provider.source_id, std::move(parsed.quotes));
                if (published == QuotePublishStatus::Success) state->etag = std::move(etag);
                else result.status = RefreshStatus::PublicationRejected;
            }
            state->current.reset();
        }
        return result;
    }

    /// \brief Prevents publication and requests nonblocking cancellation by request ID.
    /// A later start is allowed once poll() consumes the terminal result.
    void cancel() { cancel_current(false); }

    /// \brief Like cancel(), but permanently disables new starts.
    void stop() { cancel_current(true); }

    /// \brief Includes pending cancellation, unconsumed results and host-side parsing.
    bool busy() const {
        const auto state = m_state;
        std::lock_guard<std::mutex> lock(state->mutex);
        return static_cast<bool>(state->current);
    }

private:
    struct Operation {
        kurlyk::HttpResponsePtr response;
        std::string etag;
        std::string submission_error;
        std::string completion_error;
        std::optional<ts_ms_t> retrieved_at;
        std::uint64_t request_id = 0;
        bool ready = false;
        bool cancelled = false;
        bool processing = false;
    };
    struct State {
        State(QuoteBook& book_, Provider provider_, RefreshOptions options_,
              std::function<ts_ms_t()> utc_clock_, std::function<ts_ms_t()> monotonic_clock_)
            : book(book_), provider(std::move(provider_)), options(options_),
              utc_clock(std::move(utc_clock_)), monotonic_clock(std::move(monotonic_clock_)) {}
        QuoteBook& book;
        const Provider provider;
        const RefreshOptions options;
        const std::function<ts_ms_t()> utc_clock;
        const std::function<ts_ms_t()> monotonic_clock;
        std::mutex mutex;
        std::shared_ptr<Operation> current;
        std::optional<ts_ms_t> last_attempt_tick;
        std::string etag;
        bool stopped = false;
    };

    // Header preparation and atomic book publication can allocate outside the
    // parser error policy. Propagated failures must still release this operation.
    struct ExceptionCleanup {
        std::shared_ptr<State> state;
        std::shared_ptr<Operation> operation;
        int exceptions = std::uncaught_exceptions();

        ~ExceptionCleanup() {
            if (std::uncaught_exceptions() <= exceptions) return;
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->current == operation) state->current.reset();
        }
    };

    static bool due(const State& state, ts_ms_t now) noexcept {
        if (!state.last_attempt_tick) return true;
        const auto last = *state.last_attempt_tick;
        // The timestamp difference can exceed the signed millisecond range.
        return now >= last && static_cast<std::uint64_t>(now) - static_cast<std::uint64_t>(last)
            >= static_cast<std::uint64_t>(state.options.min_interval_ms);
    }

    static RefreshResult metadata(const Operation& operation) {
        RefreshResult result;
        if (operation.response) {
            result.http_status = operation.response->status_code;
            result.attempts = operation.response->retry_attempt;
            result.native_error = operation.response->error_code;
        }
        return result;
    }

    static RefreshStatus parse_outcome(const ParseResult& parsed, bool accept_partial) noexcept {
        if (parsed.status == ParseStatus::Malformed) return RefreshStatus::ParseError;
        if (parsed.status == ParseStatus::NoData || parsed.quotes.empty()) return RefreshStatus::NoData;
        if (parsed.status == ParseStatus::Partial && !accept_partial) return RefreshStatus::PartialData;
        return parsed ? RefreshStatus::Updated : RefreshStatus::ParseError;
    }

    static RefreshStatus native_failure(const kurlyk::HttpResponse& response) {
        using kurlyk::utils::ClientError;
        using kurlyk::utils::make_error_code;
        if (response.error_code == make_error_code(ClientError::ResponseTooLarge))
            return RefreshStatus::ResponseTooLarge;
        if (response.error_code == make_error_code(ClientError::ReceiveMemoryLimitExceeded))
            return RefreshStatus::ReceiveMemoryLimitExceeded;
        if (response.error_code == make_error_code(CURLE_OPERATION_TIMEDOUT))
            return RefreshStatus::Timeout;
        if (response.status_code >= 400 && response.status_code <= 599 &&
            response.error_code == kurlyk::utils::make_http_error(response.status_code))
            return RefreshStatus::HttpError;
        return RefreshStatus::NetworkError;
    }

    static void cancel_native(std::uint64_t request_id) noexcept {
        // Shutdown can reject registration. The publication fence remains in
        // force even if the native queue cannot accept the cancellation.
        try { kurlyk::try_cancel_request_by_id(request_id); }
        catch (...) {}
    }

    void cancel_current(bool stop_permanently) {
        const auto state = m_state;
        std::uint64_t request_id = 0;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (stop_permanently) state->stopped = true;
            const auto& current = state->current;
            if (!current || current->cancelled) return;
            current->cancelled = true;
            if (!current->ready) request_id = current->request_id;
        }
        if (request_id != 0) cancel_native(request_id);
    }

    static void receive(const std::shared_ptr<State>& state, const std::shared_ptr<Operation>& operation,
                        kurlyk::HttpResponsePtr response) {
        // Kurlyk enforces limits per attempt. Only the terminal response owns
        // a complete body or a terminal error, possibly with an accepted prefix.
        if (!response || !response->ready) return;
        std::optional<ts_ms_t> retrieved_at;
        std::string completion_error;
        // The injected clock may call cancel/stop. Run it outside our lock.
        try { retrieved_at = state->utc_clock(); }
        catch (const std::exception& error) { completion_error = error.what(); }
        catch (...) { completion_error = "Completion clock threw an unknown exception"; }

        std::lock_guard<std::mutex> lock(state->mutex);
        if (operation->ready) return;
        operation->retrieved_at = retrieved_at;
        operation->completion_error = std::move(completion_error);
        operation->response = std::move(response);
        operation->ready = true;
    }

    std::shared_ptr<State> m_state;
    kurlyk::HttpClient& m_client;
};

} // namespace rateweaver
