#include <rateweaver/providers/cdn.hpp>
#include <rateweaver/service.hpp>

#include <chrono>
#include <exception>
#include <iostream>
#include <string_view>
#include <thread>
#include <utility>

int main(int argc, char** argv) {
    using namespace std::chrono_literals;
    kurlyk::init(false); // The host drives both loops. Build with KURLYK_AUTO_INIT=0.
    int status = 1;
    try {
        rateweaver::RateService service;
        auto provider = rateweaver::cdn_provider("USD");
        rateweaver::ProviderOptions options;
        if (argc > 1) provider.url = argv[1];
        if (argc > 2 && std::string_view(argv[2]) == "--direct")
            options.configure_client = [](auto& client) { client.set_direct_connection(true); };
        service.add_provider(std::move(provider), options);

        const auto deadline = std::chrono::steady_clock::now() + 10s;
        while (!service.is_ready() && std::chrono::steady_clock::now() < deadline) {
            kurlyk::process();
            service.process();
            std::this_thread::sleep_for(5ms);
        }
        if (const auto result = service.convert(100.0, "USD", "EUR")) {
            std::cout << *result.amount << " EUR\n";
            status = 0;
        } else {
            std::cerr << "USD/EUR unavailable\n";
        }
        service.stop();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    }
    kurlyk::deinit(); // All service clients have been destroyed.
    return status;
}
