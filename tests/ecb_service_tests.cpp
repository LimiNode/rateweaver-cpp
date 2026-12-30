#include <rateweaver/providers/ecb.hpp>
#include <rateweaver/service.hpp>

#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
using namespace rateweaver;
using namespace std::chrono_literals;

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error( \
    std::string("line ") + std::to_string(__LINE__) + ": " #expr); } while (false)

void check_feed(const std::string& url, bool accept_partial) {
    RateServiceOptions options;
    options.routing.aggregation.reference_time = 1704196800000LL;
    ProviderOptions config;
    config.refresh.accept_partial = accept_partial;
    config.refresh.min_interval_ms = 50;
    config.retry_attempts = 1;
    config.configure_client = [](kurlyk::HttpClient& client) { client.set_direct_connection(true); };

    std::vector<RefreshResult> results;
    std::uint64_t publications = 0;
    RateService service(options);
    auto provider = ecb_provider();
    provider.url = url + (accept_partial ? "/partial" : "/strict");
    service.add_provider(std::move(provider), config);
    service.set_on_provider_result([&](const auto& event) { results.push_back(event.result); });
    service.set_on_updated([&](const auto&) { ++publications; });

    const auto next = [&](RefreshStatus status, long http_status, std::uint64_t revision, double rate) {
        const auto count = results.size() + 1;
        const auto deadline = std::chrono::steady_clock::now() + 8s;
        while (results.size() < count && std::chrono::steady_clock::now() < deadline) {
            kurlyk::process();
            CHECK(service.process());
            std::this_thread::sleep_for(1ms);
        }
        CHECK(results.size() == count);
        CHECK(results.back().status == status && results.back().http_status == http_status);
        const auto graph = service.snapshot();
        CHECK(graph && graph->revision() == revision);
        CHECK(publications == revision && service.get_rate("EUR", "USD") == rate);
        return graph;
    };

    const auto first = next(RefreshStatus::Updated, 200, 1, 1.25);
    CHECK(next(RefreshStatus::ParseError, 200, 1, 1.25) == first);
    CHECK(results.back().parse_status == ParseStatus::Malformed);
    CHECK(next(RefreshStatus::NotModified, 304, 1, 1.25) == first);
    const auto recovered = next(RefreshStatus::Updated, 200, 2, 1.28);
    CHECK(recovered != first && first->revision() == 1);
    // The fifth request must use the ETag of the recovered feed.
    CHECK(next(RefreshStatus::NotModified, 304, 2, 1.28) == recovered);
    service.stop();
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    kurlyk::init(false);
    try {
        for (const auto* encoding : {"decimal", "hex"}) {
            for (const bool partial : {false, true}) {
                check_feed(std::string(argv[1]) + "/service-ecb/" + encoding, partial);
                std::cout << "ECB " << encoding << " accept_partial=" << partial
                          << " preserved revision 1 and recovered to revision 2\n";
            }
        }
    } catch (const std::exception& error) {
        std::cerr << "ECB service failure: " << error.what() << '\n';
        kurlyk::deinit();
        return 1;
    }
    kurlyk::deinit();
    return 0;
}
