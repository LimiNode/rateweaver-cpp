#include <rateweaver/runtime/kurlyk_refresh.hpp>

#include <chrono>
#include <future>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace {
using namespace rateweaver;
using namespace std::chrono_literals;
constexpr ts_ms_t stamp = 1704196800000LL;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void configure(kurlyk::HttpClient& client, const std::string& ca) {
    client.set_ca_file(ca);
    client.set_direct_connection(true);
    client.set_timeout(3);
    client.set_connect_timeout(2);
    client.set_retry_attempts(1, 0);
}

RefreshResult finish(KurlykRefresh& refresh) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    do {
        if (auto result = refresh.poll()) return *result;
        std::this_thread::sleep_for(1ms);
    } while (std::chrono::steady_clock::now() < deadline);
    throw std::runtime_error("native HTTPS refresh timed out");
}

void exercise(const std::string& name, const std::string& url, const std::string& ca,
              CURLcode expected, QuoteBook& book, CURLcode alternative = CURLE_OK) {
    kurlyk::HttpClient client(url);
    configure(client, ca);
    auto promise = std::make_shared<std::promise<kurlyk::HttpResponsePtr>>();
    auto response = promise->get_future();
    require(client.get("", {}, {}, [promise](kurlyk::HttpResponsePtr value) {
        if (value->ready) promise->set_value(std::move(value));
    }), "native HTTPS admission failed");
    require(response.wait_for(5s) == std::future_status::ready, "native HTTPS request timed out");
    const auto received = response.get();
    std::cout << name << ": status=" << received->status_code << " native=" << received->error_code.value()
              << " diagnostic=" << received->error_message << '\n';
    require(expected == CURLE_OK ? !received->error_code :
            (received->error_code == kurlyk::utils::make_error_code(expected) ||
             (alternative != CURLE_OK && received->error_code == kurlyk::utils::make_error_code(alternative))),
            "unexpected HttpClient TLS result");
    if (expected == CURLE_OK) {
        require(received->status_code == 200 && received->content == "ok", "HTTPS fixture response differs");
    }

    int parse_calls = 0;
    Provider provider{"tls-fixture", url, [&parse_calls](std::string_view body, ts_ms_t at) {
        ++parse_calls;
        require(body == "ok", "refresh received a different HTTPS body");
        ParseResult parsed;
        parsed.status = ParseStatus::Success;
        parsed.quotes.emplace_back("USD", "EUR", 0.9, "tls-fixture", QuoteOrigin::Observed,
                                   std::nullopt, at, at);
        return parsed;
    }};
    const auto before = book.snapshot();
    KurlykRefresh refresh(book, client, std::move(provider), {0, 1024, false}, [] { return stamp; });
    require(refresh.start() == RefreshStatus::Started, "HTTPS refresh admission failed");
    const auto result = finish(refresh);
    const auto after = book.snapshot();
    if (expected == CURLE_OK) {
        require(result.status == RefreshStatus::Updated && parse_calls == 1, "trusted HTTPS refresh failed");
        require(after.revision == before.revision + 1 && after.quotes.size() == 1, "trusted HTTPS was not published");
    } else {
        require(result.status == RefreshStatus::NetworkError && parse_calls == 0, "TLS failure reached parsing/publication");
        require(result.native_error == received->error_code, "refresh lost native TLS error");
        require(after.revision == before.revision && after.quotes.size() == before.quotes.size(), "TLS failure changed snapshot");
        require(after.quotes.size() == 1 && after.quotes[0].rate == before.quotes[0].rate &&
                after.quotes[0].from == before.quotes[0].from && after.quotes[0].to == before.quotes[0].to &&
                after.quotes[0].origin == before.quotes[0].origin &&
                after.quotes[0].published_at == before.quotes[0].published_at &&
                after.quotes[0].effective_at == before.quotes[0].effective_at &&
                after.quotes[0].retrieved_at == before.quotes[0].retrieved_at &&
                after.quotes[0].source_id == before.quotes[0].source_id, "TLS failure replaced previous quote");
    }
    std::cout << name << ": HttpClient=" << received->error_code.value()
              << " KurlykRefresh=" << result.native_error.value() << " revision=" << after.revision << '\n';
}
} // namespace

int main(int argc, char** argv) {
    try {
        require(argc == 6, "expected URL and trusted/untrusted/missing/corrupt CA paths");
        kurlyk::init(true);
        {
            QuoteBook book;
            const std::string url = argv[1];
            exercise("trusted", url, argv[2], CURLE_OK, book);
            exercise("untrusted", url, argv[3], CURLE_PEER_FAILED_VERIFICATION, book);
            auto wrong_host = url;
            wrong_host.replace(wrong_host.find("localhost"), 9, "127.0.0.1");
            exercise("wrong-host", wrong_host, argv[2], CURLE_PEER_FAILED_VERIFICATION, book);
            exercise("missing-ca", url, argv[4], CURLE_SSL_CACERT_BADFILE, book);
            // Schannel accepts an empty parsed store, then rejects the peer;
            // OpenSSL/LibreSSL reject the malformed CA file itself instead.
            exercise("corrupt-ca", url, argv[5], CURLE_SSL_CACERT_BADFILE, book,
                     CURLE_PEER_FAILED_VERIFICATION);
        }
        kurlyk::deinit();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        kurlyk::deinit();
        return 1;
    }
}
