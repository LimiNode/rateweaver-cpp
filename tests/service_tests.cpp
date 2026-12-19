#include <rateweaver/providers/cdn.hpp>
#include <rateweaver/service.hpp>

#include <chrono>
#include <atomic>
#include <cmath>
#include <iostream>
#include <string>
#include <thread>

namespace {

bool approximately_equal(double left, double right) {
    return std::abs(left - right) < 1e-12;
}

int run(const std::string& url, bool background) {
    if (background) kurlyk::init(true);
    else kurlyk::init(false);

    int status = 1;
    {
        rateweaver::RateService service;
        auto provider = rateweaver::cdn_provider("USD");
        provider.url = url;
        service.add_provider(std::move(provider));

        std::atomic<bool> callback_observed{false};
        service.set_on_updated([&](const rateweaver::RatesUpdatedEvent& event) {
            bool observed = event.graph && event.revision != 0;
            // Conversion is intentionally performed from the callback. The
            // service must not hold its internal publication lock here.
            const auto value = service.get_rate("USD", "EUR");
            observed = observed && value && approximately_equal(*value, 0.8);
            callback_observed.store(observed, std::memory_order_release);
            if (!background) service.process();
            if (background) service.stop();
        });
        std::atomic<bool> provider_result_observed{false};
        service.set_on_provider_result([&](const rateweaver::ProviderResultEvent& event) {
            provider_result_observed.store(event.source_id == "cdn:usd" &&
                event.result.status == rateweaver::RefreshStatus::Updated,
                std::memory_order_release);
        });

        if (background) {
            if (!service.start()) {
                status = 1;
            } else {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
                while (std::chrono::steady_clock::now() < deadline && !service.is_ready()) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                }
            }
        } else {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
            while (std::chrono::steady_clock::now() < deadline && !service.is_ready()) {
                kurlyk::process();
                service.process();
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
        if (service.is_ready()) {
            const auto result = service.convert(100.0, "USD", "EUR");
            const auto rate = service.get_rate("USD", "EUR");
            status = result && rate && approximately_equal(*result.amount, 80.0) &&
                approximately_equal(*rate, 0.8) && !service.get_rate("USD", "ZZZ") &&
                service.snapshot() && callback_observed.load(std::memory_order_acquire) &&
                provider_result_observed.load(std::memory_order_acquire) ? 0 : 1;
        }
        service.stop();
        if (service.start()) status = 1;
    }
    kurlyk::deinit();
    return status;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    try { return run(argv[1], argc > 2 && std::string(argv[2]) != "manual"); }
    catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
