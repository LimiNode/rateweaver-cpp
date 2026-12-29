# RateWeaver

**Currency conversion in C++17 with a record of every rate used.**

[![MIT License](https://img.shields.io/badge/license-MIT-green.svg)](LICENSE)
![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux-blue)
![C++ Standard](https://img.shields.io/badge/C%2B%2B-17-orange)
[![C++17 package](https://github.com/LimiNode/rateweaver-cpp/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/LimiNode/rateweaver-cpp/actions/workflows/ci.yml)

[README на русском](README-RU.md) · [v0.2.0 candidate](docs/release-notes-v0.2.0.md) · [Changes for v0.1.1](docs/release-notes-v0.1.1.md) · [v0.1.0](docs/release-notes-v0.1.0.md)

RateWeaver is a header-only library for valuing amounts in another currency.
Supply your own quotes or parse daily reference rates from the CDN, CBR or ECB
feeds. Each successful result includes the route, the original quotes, their
sources and timestamps. A failed conversion has a status and no amount.

The offline core uses Time Shield 2 and platform threads. It performs no
network I/O and starts no worker. JSON, XML and asynchronous HTTP are
independent options. Daily reference rates are suitable for valuation.
Execution prices, historical lookup and accounting rules belong to the host.

## First conversion

This complete example uses a fictional quote and a fixed valuation time.
The output is `12.5 USD`.

```cpp
#include <rateweaver.hpp>

#include <iostream>
#include <vector>

int main() {
    using namespace rateweaver;
    constexpr ts_ms_t t = 1700000000000LL;
    Quote quote{"EUR", "USD", 1.25, "demo"};
    quote.published_at = t;
    quote.effective_at = t;
    quote.retrieved_at = t + 100;

    const QuoteGraph graph(std::vector<Quote>{quote});
    RouterOptions options;
    options.aggregation.reference_time = t + 200;
    options.aggregation.max_age_ms = 1000;
    const auto result = RateRouter(graph, options).convert(10.0, "EUR", "USD");
    if (!result) {
        std::cerr << "Conversion failed (" << static_cast<int>(result.status) << ")\n";
        return 1;
    }
    std::cout << *result.amount << " USD\n";
}
```

The [annotated example](examples/convert.cpp) also prints the source, origin,
usage and direction of each contributing quote. The one-second age limit above
is for the fixed example. Choose a suitable window for a daily feed.

## Build and install

Use CMake 3.21 or newer and a C++17 compiler. From the repository root,
initialize the recorded Time Shield revision and build the offline core.
These commands use MinGW on Windows.

```sh
git submodule update --init external/time-shield-cpp
cmake -S . -B build-mingw -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DRATEWEAVER_BUILD_EXAMPLES=ON
cmake --build build-mingw
ctest --test-dir build-mingw -C Release --output-on-failure
cmake --install build-mingw --prefix /path/to/rateweaver-prefix
```

On Linux use `Unix Makefiles` or omit the generator. With MSVC use
`-G "Visual Studio 17 2022" -A x64` and pass `--config Release` to the build
and install commands. For an installed consumer, put the installation prefix
on `CMAKE_PREFIX_PATH` and link the target.

```cmake
find_package(rateweaver 0.2.0 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE rateweaver::rateweaver)
```

For `add_subdirectory`, configure the shared dependencies before adding
RateWeaver. Compatible host targets always take precedence. See the
[integration guide](docs/integration.md) and [dependency registry](docs/dependencies.md).

The optional HTTP package ships Kurlyk 1.2.1. A host using WebSocket can
load full Kurlyk 1.2.0 or 1.2.1 before requesting the service component.
Use a clean install prefix when upgrading an older bundled HTTP installation.
See [how to select one client](docs/integration.md#installed-http-client).

## Components and headers

| Use | Header | CMake target | Enable |
| --- | --- | --- | --- |
| Offline conversion | `<rateweaver.hpp>` | `rateweaver::rateweaver` | Always |
| CDN and CBR JSON | `<rateweaver/providers.hpp>` | `rateweaver::providers` | `RATEWEAVER_BUILD_PROVIDERS` |
| ECB XML | `<rateweaver/providers/ecb.hpp>` | `rateweaver::ecb` | `RATEWEAVER_ENABLE_ECB` |
| HTTP refresh | `<rateweaver/runtime.hpp>` | `rateweaver::kurlyk` | `RATEWEAVER_ENABLE_KURLYK` |
| Provider service facade | `<rateweaver/service.hpp>` | `rateweaver::service` | `RATEWEAVER_ENABLE_KURLYK` |

Optional components default to off. Request the corresponding installed
components by name, e.g. `find_package(rateweaver 0.2.0 CONFIG REQUIRED COMPONENTS providers service)`.
For narrower offline includes use `<rateweaver/core.hpp>`,
`<rateweaver/aggregation.hpp>` or `<rateweaver/routing.hpp>`.

| Other option | Default | Purpose |
| --- | --- | --- |
| `RATEWEAVER_DEPENDENCY_MODE` | `BUNDLED` standalone, `EXISTING` embedded | Pinned submodules or host targets and packages |
| `RATEWEAVER_CURL_MODE` | `AUTO` | Resolve libcurl through `SYSTEM`, `PREBUILT` or `SOURCE` |
| `RATEWEAVER_BUILD_TESTS` | On standalone, off embedded | Offline tests, loopback servers and independent consumers |
| `RATEWEAVER_BUILD_EXAMPLES` | Off | Conversion, persistent refresh and service examples with HTTP and JSON |
| `RATEWEAVER_BUILD_LIVE_SMOKE` | Off | Diagnostic HTTPS requests to the public feeds |
| `RATEWEAVER_INSTALL` | On | Headers and exported CMake package |

## How conversion works

1. `QuoteBook::replace_source()` replaces a complete batch atomically. An invalid
   batch preserves the quotes and revision. An explicit empty batch removes
   the source. Keep the old batch when a provider fails.
2. `QuoteGraph` owns an immutable snapshot. It derives reciprocal edges unless
   that source already provides the reverse direction. `RateRouter` borrows an
   lvalue graph, which must outlive the router. A temporary or moved graph is
   retained by the router and shared by its copies.
3. At each step, the policy checks timestamps, source exclusions, quorum and
   outliers. Choose median, mean or source priority. Different source IDs
   prevent duplicate votes but cannot prove independent upstream observations.
4. The router selects the shortest acceptable simple path. Ties use currency
   code order. Search is bounded by hop and state limits. For a required path,
   pass an ordered vector of codes. `diagnose_pair()` explains direct-pair
   exclusions. Inspect `result.route` for the actual contributors.

Rates must be finite and positive. Finite amounts may be zero or negative.
Normalization trims surrounding ASCII whitespace and uppercases ASCII letters.
Identifiers match `[A-Z0-9][A-Z0-9_.:-]{0,31}`. There is no ISO whitelist or alias
mapping. `USD` and `USDT` are distinct. Equal valid codes require no quote or
graph membership. Use `QuoteGraph::has_currency()` on the normalized code if
your application requires membership.

## Time, freshness and precision

`ts_ms_t` is Time Shield's Unix time in milliseconds. Freshness uses
`published_at`, then `effective_at`, then `retrieved_at`. A daily date is an
effective date. A later download cannot make an old rate fresh. Future
effective rates are unavailable even with clock skew tolerance.

**Set `max_age_ms` explicitly for financial use.** Its default disables age
filtering. With a limit, an observed quote without a timestamp is rejected.
`LastKnownFallback` can relax age within a second explicit limit and preserves
the observed origin. `NoConsensus` remains final. Synthetic rates require
opt-in and never participate in an observed-rate median.

`reference_time` checks the supplied observations. Historical valuation needs
the corresponding historical quotes. Convert known currency components before
adding them. The host chooses decimal precision, minor units and rounding for
accounting. RateWeaver uses binary `double`.

## Automatic updates with RateService

Link `rateweaver::service` and `rateweaver::providers` for this example.
The program prints the available USD/RUB rate after each graph update until
you press Enter. Configure [TLS trust](docs/integration.md#shared-curl-deployment-and-tls-trust)
for the feeds and choose a freshness policy for your application.

```cpp
#include <rateweaver/providers.hpp>
#include <rateweaver/service.hpp>
#include <iostream>

int main() {
    kurlyk::init(true);
    {
        rateweaver::RateService service;
        service.add_provider(rateweaver::cbr_provider());
        service.add_provider(rateweaver::cdn_provider("USD"));
        service.set_on_updated([&](const auto&) {
            if (const auto rate = service.get_rate("USD", "RUB")) {
                std::cout << *rate << " RUB\n";
            }
        });
        if (service.start()) std::cin.get();
        service.stop();
    }
    kurlyk::deinit();
}
```

Each provider gets a dedicated client on the shared Kurlyk runtime.
`is_ready()` means a nonempty graph is available. An individual pair can
still fail policy or have no route, in which case `get_rate()` returns an
empty optional. Use `convert()` for status and route details, or retain
`snapshot()` for several conversions on one graph revision.

The [background example](examples/rate_service_background.cpp) uses `start()`.
For an [application loop](examples/rate_service_manual.cpp), call `process()`
instead. The first call selects the service mode and closes registration.
The host owns Kurlyk startup, network progress and teardown. A callback can
request stop. The owner calls `stop()` to wait for completion. Create a
new service to restart. See the [API and lifecycle](docs/integration.md#rateservice-facade).

## Low-level HTTP refresh

The [persistent-client example](examples/provider_refresh.cpp) uses one
host-owned Kurlyk v1.2.1 client. Configure its sequential rate limit before
constructing `KurlykRefresh`. Call `start()` and poll from the host event
loop. Only `Updated` replaces a source. `NotModified` preserves the revision
and all timestamps. `cancel()` prevents publication and requests nonblocking
cancellation by ID. `stop()` also prevents future starts. Keep processing
Kurlyk until pending callbacks drain.

`max_body_bytes` limits decoded body bytes, default 1 MiB. The optional
`max_receive_memory_bytes` limits native receive staging per attempt. Zero
preserves the client setting. The host owns the shared engine budget.
Check `RefreshStatus` even on HTTP 200. The [provider guide](docs/providers.md)
and [Kurlyk integration notes](docs/kurlyk-limitations.md) cover limits,
thread ownership and teardown.

For the full test build, initialize `external/kurlyk`, `external/json` and
`external/pugixml`, plus Kurlyk's Asio and Simple-WebSocket-Server test
dependencies. [Build commands](docs/dependencies.md#bundled-standalone)
include the exact submodule steps. Native tests need Python 3 and provision
a pinned OpenSSL package on Windows. The HTTP-only target needs no WebSocket stack.

MinGW x64 can use the pinned curl 8.24.0 DLL with `PREBUILT`. `AUTO` checks for
an installed curl first. `SOURCE` needs `external/curl`. On Windows configure
a trusted CA file with `HttpClient::set_ca_file()` or deploy `curl-ca-bundle.crt`
beside the executable. The prebuilt archive omits this bundle. The helper
`rateweaver_copy_runtime_dlls(my_app)` deploys imported runtime DLLs.
See [TLS deployment](docs/integration.md#shared-curl-deployment-and-tls-trust)
and the [dated curl qualification](docs/dependencies.md#curl-version-and-security-limit).

## Further reading

- [Architecture and API review](docs/architecture-review.md) and [implementation inventory](docs/implementation-inventory.md)
- [Validation results](docs/validation.md) and [optional live smoke](examples/live_providers.cpp)
- [Development guidelines](AGENTS.md) and [MIT license](LICENSE)
