#include <rateweaver/providers.hpp>
#include <rateweaver/service.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifndef RATEWEAVER_TEST_PUBLICATIONS
#define RATEWEAVER_TEST_PUBLICATIONS 10
#endif

namespace {
using namespace rateweaver;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error( \
    std::string("line ") + std::to_string(__LINE__) + ": " #expr); } while (false)

template<class Error, class Function>
void expect_exception(Function fn) {
    try { fn(); }
    catch (const Error&) { return; }
    throw std::runtime_error("expected exception was not thrown");
}

RateServiceOptions settings() {
    RateServiceOptions options;
    options.routing.aggregation.reference_time = 1704196800000LL;
    options.process_interval = 5ms;
    return options;
}

ProviderOptions direct(ts_ms_t interval = 3600000) {
    ProviderOptions options;
    options.refresh.min_interval_ms = interval;
    options.retry_attempts = 1;
    options.configure_client = [](kurlyk::HttpClient& client) { client.set_direct_connection(true); };
    return options;
}

// The same service suite runs with a host-driven Kurlyk pump and a native worker.
// Control requests belong to the host and must survive service shutdown.
struct Host {
    explicit Host(std::string url, bool manual_)
        : base(std::move(url)), manual(manual_), commands(base) {
        commands.set_direct_connection(true);
        commands.set_timeout(5);
    }

    Provider feed(const std::string& path, Provider provider = cdn_provider()) const {
        provider.url = base + path;
        return provider;
    }

    template<class Predicate>
    void until(const char* operation, Predicate ready) const {
        const auto deadline = Clock::now() + 8s;
        while (!ready()) {
            if (Clock::now() >= deadline) throw std::runtime_error(std::string("timeout: ") + operation);
            if (manual) kurlyk::process();
            std::this_thread::sleep_for(1ms);
        }
    }

    std::string control(const std::string& path) {
        auto result = commands.get(path, {}, {});
        until(path.c_str(), [&] { return result.wait_for(0ms) == std::future_status::ready; });
        const auto response = result.get();
        CHECK(response && !response->error_code && response->status_code == 200);
        return response->content;
    }

    std::string base;
    bool manual;
    kurlyk::HttpClient commands;
};

void registration(Host& host) {
    auto options = settings();
    options.process_interval = 0ms;
    expect_exception<std::invalid_argument>([&] { RateService invalid(options); });

    RateService service;
    auto provider = host.feed("/cdn");
    expect_exception<std::invalid_argument>([&] { service.add_provider({}); });
    expect_exception<std::invalid_argument>([&] { service.add_provider(provider, direct(-1)); });
    auto bad = direct();
    bad.refresh.max_body_bytes = 0;
    expect_exception<std::invalid_argument>([&] { service.add_provider(provider, bad); });
    service.add_provider(provider, direct());
    expect_exception<std::invalid_argument>([&] { service.add_provider(provider); });
    service.stop();
    service.stop();
    CHECK(!service.process() && !service.start() && !service.is_running());

    RateService reentrant;
    auto config = direct();
    config.configure_client = [&](auto&) { reentrant.stop(); };
    expect_exception<std::logic_error>([&] { reentrant.add_provider(provider, config); });
    CHECK(!reentrant.start());

    RateService started;
    config.configure_client = [&](auto&) {
        if (!started.start()) throw std::runtime_error("start in configuration failed");
    };
    expect_exception<std::logic_error>([&] { started.add_provider(provider, config); });
    CHECK(started.is_running());
    expect_exception<std::logic_error>([&] { started.add_provider(provider); });
    started.stop();
}

void manual_refresh(Host& host) {
    const auto caller = std::this_thread::get_id();
    std::vector<ProviderResultEvent> events;
    std::vector<RatesUpdatedEvent> publications;
    bool context_ok = true;
    RateService service(settings());
    CHECK(!service.is_ready() && !service.snapshot() && !service.is_running());
    CHECK(!service.get_rate("USD", "EUR"));
    CHECK(service.convert(1, "USD", "EUR").status == ConversionStatus::NoRoute);
    service.add_provider(host.feed("/etag"), direct(200));
    service.set_on_provider_result([&](const ProviderResultEvent& event) {
        context_ok = context_ok && std::this_thread::get_id() == caller &&
            !kurlyk::core::NetworkWorker::get_instance().is_worker_thread() && !service.process();
        events.push_back(event);
        throw std::runtime_error("observer failure must not suppress graph delivery");
    });
    service.set_on_updated([&](const RatesUpdatedEvent& event) {
        const auto result = service.convert(100, "USD", "EUR");
        context_ok = context_ok && std::this_thread::get_id() == caller &&
            !kurlyk::core::NetworkWorker::get_instance().is_worker_thread() &&
            !service.process() && !service.start() && result && result.amount == 80 &&
            service.get_rate("USD", "EUR") == 0.8 && service.snapshot() == event.graph;
        publications.push_back(event);
    });

    const auto first = Clock::now();
    CHECK(service.process());
    CHECK(!service.is_running() && !service.start());
    expect_exception<std::logic_error>([&] { service.add_provider(host.feed("/cbr", cbr_provider())); });
    // No second pass until the server has seen the very first submission.
    host.until("immediate first refresh", [&] { return host.control("/count/etag") == "1"; });
    CHECK(!service.is_ready());
    host.until("first publication", [&] { return service.process() && service.is_ready(); });
    const auto retained = service.snapshot();
    CHECK(retained && retained->quote_count() == 2 && retained->revision() == 1);
    CHECK(publications.size() == 1 && publications[0].graph == retained);
    CHECK(publications[0].revision == retained->revision());
    CHECK(events.size() == 1 && events[0].source_id == "cdn:usd");
    CHECK(events[0].result.status == RefreshStatus::Updated);
    for (int i = 0; i != 20; ++i) {
        CHECK(service.get_rate("USD", "EUR") == 0.8 && service.snapshot() == retained);
    }
    CHECK(!service.get_rate("USD", "XXX"));
    CHECK(service.get_rate("USD", "usd") == 1.0);
    host.until("conditional refresh", [&] { return service.process() && events.size() >= 2; });
    CHECK(Clock::now() - first >= 180ms); // Allow for coarse monotonic clock ticks.
    CHECK(context_ok && events[1].result.status == RefreshStatus::NotModified);
    CHECK(events[1].result.http_status == 304 && publications.size() == 1);
    CHECK(service.snapshot() == retained);
    service.stop();
    CHECK(!service.start() && !service.process());
    CHECK(service.is_ready() && service.snapshot() == retained);
}

void preserve_observations(Host& host) {
    RateService service(settings());
    auto config = direct(0);
    config.refresh.max_body_bytes = 1024;
    config.refresh.accept_partial = true; // A malformed document never qualifies as a partial batch.
    service.add_provider(host.feed("/service-preserve"), config);
    std::vector<RefreshResult> results;
    int publications = 0;
    service.set_on_provider_result([&](const auto& event) { results.push_back(event.result); });
    service.set_on_updated([&](const auto&) { ++publications; });
    host.until("initial graph", [&] { return service.process() && service.is_ready(); });
    const auto graph = service.snapshot();
    CHECK(graph->revision() == 1 && results.size() == 1 && results.front().status == RefreshStatus::Updated);
    const auto first = service.convert(1, "USD", "EUR");
    CHECK(first && first.route.size() == 1 && !first.route[0].contributors.empty());
    const auto& original = first.route[0].contributors.front().quote;
    for (auto expected : {RefreshStatus::NotModified, RefreshStatus::ParseError,
                          RefreshStatus::ResponseTooLarge, RefreshStatus::NetworkError,
                          RefreshStatus::ParseError}) {
        const auto next = results.size() + 1;
        host.until("non-publishing response", [&] { return service.process() && results.size() >= next; });
        CHECK(results.size() == next && results.back().status == expected);
        if (expected == RefreshStatus::ParseError) {
            CHECK(results.back().http_status == 200 && results.back().parse_status == ParseStatus::Malformed);
        }
        CHECK(service.snapshot() == graph && publications == 1);
        const auto kept = service.convert(1, "USD", "EUR");
        CHECK(kept && kept.amount == 0.8);
        const auto& quote = kept.route[0].contributors.front().quote;
        CHECK(quote.retrieved_at == original.retrieved_at && quote.effective_at == original.effective_at);
    }
    const auto next = results.size() + 1;
    host.until("recovery after malformed response", [&] { return service.process() && results.size() >= next; });
    CHECK(results.size() == next && results.back().status == RefreshStatus::Updated);
    CHECK(publications == 2 && service.snapshot()->revision() == 2);
    CHECK(service.get_rate("USD", "EUR") == 0.83 && graph->revision() == 1);
    service.stop();
}

void independent_providers(Host& host) {
    int successes = 0, failures = 0, cbr_results = 0, unavailable = 0;
    const int cbr_before = std::stoi(host.control("/count/cbr"));
    bool preserved = false;
    RateService service(settings());
    // The gated request remains in flight while one feed refreshes twice and
    // another has a much longer interval. All use distinct source identities.
    service.add_provider(host.feed("/gate/slow", cdn_provider("GBP")), direct());
    service.add_provider(host.feed("/error", cdn_provider("AUD")), direct());
    service.add_provider(host.feed("/cbr", cbr_provider()), direct());
    service.add_provider(host.feed("/service-flaky"), direct(100));
    service.set_on_provider_result([&](const ProviderResultEvent& event) {
        if (event.source_id == "cbr-daily" && event.result) ++cbr_results;
        if (event.source_id == "cdn:aud" && event.result.status == RefreshStatus::HttpError)
            ++unavailable;
        if (event.source_id != "cdn:usd") return;
        if (event.result.status == RefreshStatus::Updated) ++successes;
        if (event.result.status == RefreshStatus::HttpError && event.result.http_status == 503) {
            ++failures;
            preserved = service.get_rate("USD", "EUR") == 0.8;
        }
    });
    host.until("independent intervals", [&] {
        return service.process() && failures && cbr_results && unavailable &&
            host.control("/state/slow") == "1";
    });
    CHECK(service.is_ready() && preserved && successes == 1 && cbr_results == 1 && unavailable == 1);
    CHECK(service.snapshot()->revision() == 2 && service.snapshot()->quote_count() == 3);
    CHECK(service.get_rate("USD", "RUB") == 90 && !service.get_rate("GBP", "USD"));
    CHECK(!service.get_rate("AUD", "USD"));
    CHECK(std::stoi(host.control("/count/cbr")) == cbr_before + 1 && host.control("/count/gate/slow") == "1" &&
          host.control("/count/error") == "1");
    service.stop();
    host.until("independent cancellation", [&] { return host.control("/disconnected/slow") == "1"; });

    auto stale = settings();
    stale.routing.aggregation.max_age_ms = 1;
    RateService bounded(stale);
    bounded.add_provider(host.feed("/cdn"), direct());
    host.until("stale snapshot", [&] { return bounded.process() && bounded.is_ready(); });
    CHECK(!bounded.get_rate("USD", "EUR"));
    CHECK(bounded.convert(1, "USD", "EUR").status == ConversionStatus::PolicyRejected);
}

void batched_publication(Host& host) {
    std::vector<std::string> events;
    std::vector<std::uint64_t> revisions;
    RateService service(settings());
    auto options = direct();
    options.configure_client = [](auto& client) {
        client.set_direct_connection(true);
        client.set_headers({{"X-Host-Setting", "preserved"}});
    };
    service.add_provider(host.feed("/headers"), options);
    service.add_provider(host.feed("/cbr", cbr_provider()), direct());
    service.set_on_provider_result([&](const auto& event) {
        events.push_back(event.source_id);
        const auto graph = service.snapshot();
        revisions.push_back(event.result && graph ? graph->revision() : 0);
    });
    service.set_on_updated([&](const auto& event) {
        events.push_back("graph");
        revisions.push_back(event.revision);
    });

    // Let both native callbacks complete before polling either result.
    CHECK(service.process());
    host.until("two native completions", [] {
        return !kurlyk::HttpRequestManager::get_instance().is_loaded();
    });
    CHECK(events.empty() && !service.is_ready());
    CHECK(service.process());
    CHECK(events == std::vector<std::string>({"cdn:usd", "cbr-daily", "graph"}));
    CHECK(revisions == std::vector<std::uint64_t>({2, 2, 2}));
    CHECK(service.snapshot()->quote_count() == 3);
}

void background_snapshots(Host& host) {
    const auto caller = std::this_thread::get_id();
    std::shared_ptr<const QuoteGraph> retained;
    std::thread::id worker;
    bool valid = true;
    std::atomic<int> updates{0};
    {
        RateService service(settings());
        auto config = direct(0);
        config.configure_client = [](auto& client) {
            client.set_direct_connection(true);
            // The service must install its own sequential general limit after this hook.
            client.set_rate_limit(1, 60000);
        };
        service.add_provider(host.feed("/service-vary"), config);
        service.set_on_provider_result([&](const ProviderResultEvent& event) {
            if (worker == std::thread::id{}) worker = std::this_thread::get_id();
            valid = valid && worker != caller && std::this_thread::get_id() == worker &&
                !kurlyk::core::NetworkWorker::get_instance().is_worker_thread() &&
                event.result.status == RefreshStatus::Updated && event.source_id == "cdn:usd";
        });
        service.set_on_updated([&](const RatesUpdatedEvent& event) {
            const auto revision = event.graph->revision();
            const auto expected = revision % 2 ? 0.8 : 0.9;
            valid = valid && std::this_thread::get_id() == worker && !service.process() &&
                !kurlyk::core::NetworkWorker::get_instance().is_worker_thread() &&
                event.revision == revision && revision == static_cast<std::uint64_t>(updates + 1) &&
                event.graph == service.snapshot() && service.get_rate("USD", "EUR") == expected;
            if (revision == 1) retained = event.graph;
            ++updates;
            if (revision == 1) throw std::runtime_error("next update must still run");
        });
        CHECK(service.start() && service.is_running());
        CHECK(!service.start() && !service.process());
        host.until("first background graph", [&] { return updates.load() != 0; });

        auto read = [&] {
            const auto before = service.snapshot()->revision();
            const auto deadline = Clock::now() + 6s;
            do {
                const auto graph = service.snapshot();
                const RateRouter pinned(*graph, settings().routing);
                const auto eur = pinned.convert(1, "USD", "EUR");
                const auto jpy = pinned.convert(1, "USD", "JPY");
                if (!eur || !jpy || eur.amount != (graph->revision() % 2 ? 0.8 : 0.9) ||
                    jpy.amount != (graph->revision() % 2 ? 120.0 : 135.0)) return false;
                const auto cross = service.convert(1, "EUR", "JPY");
                if (!cross || std::abs(*cross.amount - 150.0) > 1e-10) return false;
                if (graph->revision() >= before + 6) return true;
                std::this_thread::sleep_for(1ms);
            } while (Clock::now() < deadline);
            return false;
        };
        auto left = std::async(std::launch::async, read);
        auto right = std::async(std::launch::async, read);
        host.until("concurrent conversion", [&] {
            return left.wait_for(0ms) == std::future_status::ready &&
                   right.wait_for(0ms) == std::future_status::ready;
        });
        CHECK(left.get() && right.get());
        service.stop();
        CHECK(valid && updates >= 7 && !service.is_running());
        CHECK(!service.process() && !service.start());
        CHECK(retained && retained != service.snapshot() && retained->revision() == 1);
    }
    const RateRouter old(*retained, settings().routing);
    CHECK(old.convert(1, "USD", "EUR").amount == 0.8);
    CHECK(old.convert(1, "USD", "JPY").amount == 120);
}

void callback_stop(Host& host, bool background) {
    std::promise<void> active, request_stop, entered, release;
    auto processing = active.get_future();
    auto allowed = request_stop.get_future();
    auto blocked = entered.get_future();
    auto resume = release.get_future();
    std::atomic<bool> exited{false};
    std::atomic<int> late{0};
    RateService service(settings());
    service.add_provider(host.feed("/cdn"), direct());
    service.set_on_updated([&](const auto&) { ++late; });
    service.set_on_provider_result([&](const auto& event) {
        if (!event.result || service.get_rate("USD", "EUR") != 0.8) return;
        service.set_on_provider_result({});
        active.set_value();
        if (allowed.wait_for(5s) != std::future_status::ready) return;
        service.stop(); // Must return here without self-join or detaching the worker.
        entered.set_value();
        if (resume.wait_for(5s) != std::future_status::ready) return;
        service.stop(); // A simultaneous external stop may already be waiting.
        exited = true;
    });

    std::future<void> manual;
    if (background) {
        CHECK(service.start());
    } else {
        manual = std::async(std::launch::async, [&] {
            const auto deadline = Clock::now() + 8s;
            while (Clock::now() < deadline && service.process())
                std::this_thread::sleep_for(1ms);
        });
    }
    host.until("callback processing", [&] { return processing.wait_for(0ms) == std::future_status::ready; });
    CHECK(service.is_running() == background && !service.process() && !service.start());
    request_stop.set_value();
    host.until("callback stop", [&] { return blocked.wait_for(0ms) == std::future_status::ready; });
    CHECK(!service.is_running() && !service.start() && !service.process());
    std::promise<void> started;
    auto outside = std::async(std::launch::async, [&] {
        started.set_value();
        service.stop();
        return exited.load();
    });
    started.get_future().wait();
    std::promise<void> another_started;
    auto concurrent = std::async(std::launch::async, [&] {
        another_started.set_value();
        service.stop();
        return exited.load();
    });
    another_started.get_future().wait();
    const auto waiting = outside.wait_for(100ms);
    const auto also_waiting = concurrent.wait_for(0ms);
    release.set_value();
    CHECK(waiting == std::future_status::timeout && also_waiting == std::future_status::timeout);
    CHECK(outside.get() && concurrent.get());
    if (manual.valid()) manual.get();
    service.stop();
    CHECK(exited && late == 0 && service.snapshot()->revision() == 1);
}

void retry_and_parser_stop(Host& host) {
    bool retried = false;
    auto options = direct(0);
    options.retry_attempts = 2;
    options.retry_delay_ms = 1;
    RateService service(settings());
    service.add_provider(host.feed("/retry"), options);
    service.set_on_provider_result([&](const auto& event) {
        retried = event.result.status == RefreshStatus::Updated && event.result.attempts == 2;
    });
    service.set_on_updated([&](const auto&) { service.stop(); });
    host.until("retry and stop on update", [&] { return service.process() && service.is_ready(); });
    CHECK(retried && !service.process() && !service.start());

    bool stopped = false;
    RateService parsing(settings());
    auto provider = host.feed("/cdn");
    provider.parse = [&, parse = provider.parse](std::string_view body, ts_ms_t at) {
        if (parsing.process()) throw std::runtime_error("nested parser pass accepted");
        parsing.stop();
        stopped = true;
        return parse(body, at);
    };
    parsing.add_provider(std::move(provider), direct());
    host.until("stop in parser", [&] { return parsing.process() && stopped; });
    CHECK(!parsing.is_ready() && !parsing.process());
}

void sequence(Host& host, bool background, int target) {
    auto options = settings();
    options.process_interval = 1ms;
    std::atomic<int> updates{0};
    std::atomic<bool> failed{false};
    int results = 0;
    RateService service(options);
    auto config = direct(0);
    config.configure_client = [](auto& client) {
        client.set_direct_connection(true);
        client.set_max_in_flight(1); // Must be replaced by sequential admission.
    };
    service.add_provider(host.feed("/service-sequence"), config);
    service.set_on_provider_result([&](const ProviderResultEvent& event) {
        ++results;
        if (event.result.status != RefreshStatus::Updated || event.result.attempts != 1) {
            std::cerr << "Unexpected provider result " << results
                      << " status=" << static_cast<int>(event.result.status)
                      << " attempts=" << event.result.attempts << " HTTP=" << event.result.http_status
                      << " native=" << event.result.native_error
                      << " diagnostic=" << event.result.diagnostic << '\n';
            failed = true;
            service.stop();
        }
    });
    service.set_on_updated([&](const RatesUpdatedEvent& event) {
        const int expected = updates.load() + 1;
        if (!event.graph || event.graph != service.snapshot() || results != expected ||
            event.revision != static_cast<std::uint64_t>(expected) ||
            event.revision != event.graph->revision() || service.get_rate("USD", "EUR") != 0.8)
            failed = true;
        if (++updates == target || failed) service.stop();
    });
    if (background) CHECK(service.start());
    // A sub-millisecond sleep can take an entire scheduler tick on Windows.
    // Bound a stall independently of the number of requested publications.
    const auto started = Clock::now();
    auto last_progress = started;
    int observed = 0;
    while (observed < target && !failed) {
        if (host.manual) kurlyk::process();
        if (!background) service.process();
        const int current = updates.load();
        if (current != observed) {
            observed = current;
            last_progress = Clock::now();
        } else if (Clock::now() - last_progress >= 8s) {
            service.stop();
            throw std::runtime_error("no publication for 8s after revision " + std::to_string(observed));
        }
        std::this_thread::sleep_for(100us);
    }
    service.stop();
    const auto graph = service.snapshot();
    std::cout << "Kurlyk worker=" << !host.manual << " service worker=" << background
              << " provider results=" << results << " updates=" << updates
              << " final revision=" << (graph ? graph->revision() : 0)
              << " elapsed_ms=" << std::chrono::duration_cast<std::chrono::milliseconds>(
                     Clock::now() - started).count() << '\n';
    CHECK(!failed && results == target && updates == target && graph &&
          graph->revision() == static_cast<std::uint64_t>(target));
}

void pending_destruction(Host& host, bool background) {
    const std::string name = background ? "worker-destroy" : "manual-destroy";
    std::atomic<int> results{0};
    {
        auto options = settings();
        options.process_interval = 1h; // First pass must run immediately, stop must wake the worker.
        RateService service(options);
        service.add_provider(host.feed("/gate/" + name), direct());
        service.set_on_provider_result([&](const auto&) { ++results; });
        if (background) CHECK(service.start());
        else CHECK(service.process());
        host.until("pending request", [&] { return host.control("/state/" + name) == "1"; });
        CHECK(!service.is_ready());
    }
    host.until("peer disconnect", [&] { return host.control("/disconnected/" + name) == "1"; });
    CHECK(results == 0);
    CHECK(host.control("/cdn").find("0.8") != std::string::npos);
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && !(argc == 3 && std::string(argv[2]) == "manual")) return 2;
    const bool manual = argc == 3;
    kurlyk::init(!manual);
    try {
        Host host(argv[1], manual);
        registration(host);
        manual_refresh(host);
        preserve_observations(host);
        independent_providers(host);
        if (manual) batched_publication(host);
        background_snapshots(host);
        retry_and_parser_stop(host);
        for (const bool background : {false, true}) {
            sequence(host, background, RATEWEAVER_TEST_PUBLICATIONS);
            callback_stop(host, background);
            pending_destruction(host, background);
        }
        std::cout << "RateService manual and background processing passed with "
                  << (manual ? "manual" : "background") << " Kurlyk\n";
    } catch (const std::exception& error) {
        std::cerr << "RateService failure: " << error.what() << '\n';
        kurlyk::deinit();
        return 1;
    }
    kurlyk::deinit();
    return 0;
}
