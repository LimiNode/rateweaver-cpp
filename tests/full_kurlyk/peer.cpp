// Exercise a host that includes native headers before the service.
#include <kurlyk.hpp>
#include <rateweaver/runtime/kurlyk_refresh.hpp>
#include <rateweaver/service.hpp>

#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

#include "features.hpp"

const void* peer_runtime() {
    return &kurlyk::core::NetworkWorker::get_instance();
}

#ifndef EXPECT_HTTP_ONLY
void peer_websocket(const std::string& base) {
    using namespace std::chrono_literals;
    std::atomic<bool> echoed{false}, failed{false}, closed{false};
    // Callback state outlives the native client's disconnect/destruction barrier.
    kurlyk::WebSocketClient client("ws" + base.substr(4) + "/websocket");
    client.on_event([&echoed, &failed, &closed](std::unique_ptr<kurlyk::WebSocketEventData> event) {
        switch (event->event_type) {
        case kurlyk::WebSocketEventType::WS_OPEN:
            event->sender->send_message("full-host-probe", 0);
            break;
        case kurlyk::WebSocketEventType::WS_MESSAGE:
            echoed.store(event->message == "full-host-probe");
            break;
        case kurlyk::WebSocketEventType::WS_ERROR:
            failed.store(true);
            break;
        case kurlyk::WebSocketEventType::WS_CLOSE:
            closed.store(true);
            break;
        }
    });
    client.connect();
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!echoed.load() && !failed.load() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(1ms);
    client.disconnect_and_wait();
    if (!echoed.load() || failed.load() || !closed.load())
        throw std::runtime_error("full host WebSocket echo/close lifecycle failed");
}
#endif
