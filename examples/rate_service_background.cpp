#include <rateweaver/providers/cdn.hpp>
#include <rateweaver/service.hpp>

#include <chrono>
#include <iostream>
#include <thread>

int main(int argc, char** argv) {
    kurlyk::init(true);
    int status = 1;
    {
        rateweaver::RateService service;
        auto provider = rateweaver::cdn_provider("USD");
        if (argc > 1) provider.url = argv[1];
        service.add_provider(std::move(provider));
        if (!service.start()) {
            status = 1;
        } else {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (std::chrono::steady_clock::now() < deadline && !service.is_ready()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            const auto result = service.convert(100.0, "USD", "EUR");
            if (result) {
                std::cout << *result.amount << " EUR\n";
                status = 0;
            }
            service.stop();
        }
    }
    kurlyk::deinit();
    return status;
}
