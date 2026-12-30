#include <rateweaver/service.hpp>

#include <chrono>
#include <future>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "features.hpp"

const void* peer_runtime();
void peer_websocket(const std::string& base);

int main(int argc, char** argv) {
    using namespace rateweaver;
    using namespace std::chrono_literals;
    try {
        if (argc != 2 || peer_runtime() != &kurlyk::core::NetworkWorker::get_instance())
            throw std::runtime_error("translation units do not share the native runtime");
        kurlyk::init(true);
        {
            QuoteBook book;
            kurlyk::HttpClient client;
            client.set_direct_connection(true);
            client.set_timeout(3);
            client.set_max_in_flight(0);
            client.set_rate_limit(0, 1000, kurlyk::RateLimitType::RL_GENERAL, true);
            client.set_retry_attempts(1, 0);
            Provider provider{"host", std::string(argv[1]) + "/cdn", [](std::string_view body, ts_ms_t at) {
                if (body.find("2024-01-02") == std::string_view::npos)
                    throw std::runtime_error("native host HTTP did not reach the fixture");
                ParseResult parsed;
                parsed.status = ParseStatus::Success;
                parsed.quotes.emplace_back("USD", "EUR", 0.8, "host", QuoteOrigin::Observed,
                                           std::nullopt, at);
                return parsed;
            }};
            RateService service;
            ProviderOptions options;
            options.configure_client = [](auto& http) { http.set_direct_connection(true); };
            service.add_provider(provider, options);
            service.process();
            KurlykRefresh refresh(book, client, std::move(provider), {0, 4096, false},
                                  [] { return 1704196800000LL; });
            if (refresh.start() != RefreshStatus::Started) throw std::runtime_error("host HTTP admission failed");
#ifndef EXPECT_HTTP_ONLY
            peer_websocket(argv[1]);
#endif
            const auto deadline = std::chrono::steady_clock::now() + 5s;
            std::optional<RefreshResult> result;
            while (!(result = refresh.poll()) && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(1ms);
            if (!result || result->status != RefreshStatus::Updated || book.snapshot().revision != 1)
                throw std::runtime_error("full host native refresh failed");
            while (!service.is_ready() && std::chrono::steady_clock::now() < deadline) {
                service.process();
                std::this_thread::sleep_for(1ms);
            }
            if (service.get_rate("USD", "EUR") != 0.8)
                throw std::runtime_error("full host service conversion failed");
            service.stop();
            service.stop();
            // The one host-owned runtime must still serve other clients.
            auto after_stop = client.get("", {}, {});
            if (after_stop.wait_for(5s) != std::future_status::ready)
                throw std::runtime_error("host client stalled after service stop");
            const auto response = after_stop.get();
            if (!response || response->status_code != 200 || response->error_code)
                throw std::runtime_error("host HTTP failed after service stop");
        }
        kurlyk::deinit();
        std::cout << "C++17, two translation units, shared Kurlyk lifetime passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        kurlyk::deinit();
        return 1;
    }
}
