# Embedding and conversion contract

RateWeaver supplies attributed currency valuation rates. Daily reference feeds
are not broker tick streams, execution prices or a historical rate database.

## Build and dependency ownership

Link `rateweaver::rateweaver` for Core, Aggregation and Routing. Core requires
Time Shield 2.0 and platform thread support, but no HTTP, JSON or XML library.
Optional components are `rateweaver::providers` (CDN/CBR JSON),
`rateweaver::ecb` (ECB XML), `rateweaver::kurlyk` (native async refresh)
and [`rateweaver::service`](#rateservice-facade) (periodic updates and conversion).
See [dependencies](dependencies.md) for pins and dependency selection.

An embedding project supplies shared dependency targets before
`add_subdirectory(path/to/rateweaver-cpp)` and selects existing dependencies.
RateWeaver reuses those targets and does not initialize a second HTTP runtime
or change the host's global feature settings. Tests default off when embedded.
Installed consumers discover dependencies independently:

```cmake
find_package(TimeShield 2.0 CONFIG REQUIRED)
find_package(rateweaver 0.2.0 CONFIG REQUIRED COMPONENTS providers ecb kurlyk)
target_link_libraries(my_application PRIVATE
    rateweaver::providers rateweaver::ecb rateweaver::kurlyk)
```

Install RateWeaver and dependencies into separate prefixes; supply their
prefixes through `CMAKE_PREFIX_PATH`. Installed consumers need no RateWeaver
source checkout. Omit optional components for offline Core use.

For MinGW x64, `RATEWEAVER_CURL_MODE=AUTO` tries an installed curl before
the pinned prebuilt fallback. `PREBUILT` selects that binary directly; `SOURCE`
selects the source submodule. An existing `CURL::libcurl` wins in every mode.
Hosts supplying `kurlyk::kurlyk` also retain its feature definitions and
dependency graph. RateWeaver does not fetch another curl or install host-owned curl
artifacts. A host-provided target must expose Kurlyk v1.2.0 or a compatible
later version. Configure timeouts, retries and rate limits on the client.
The refresh constructor sets its own body limit and can set a receive budget.

### Installed HTTP client

Choose one Kurlyk target before loading the service. When the application
also needs WebSocket, find the full package first. Both 1.2.0 and 1.2.1
support this configuration.

```cmake
find_package(kurlyk 1.2.1 EXACT CONFIG REQUIRED)
find_package(rateweaver 0.2.0 EXACT CONFIG REQUIRED COMPONENTS service)
target_link_libraries(my_application PRIVATE rateweaver::service)
target_compile_definitions(my_application PRIVATE KURLYK_AUTO_INIT=0)
rateweaver_copy_runtime_dlls(my_application)
```

For HTTP only, replace the first line with
`find_package(RateWeaverKurlykHttp 1.2.1 EXACT CONFIG REQUIRED)`. That
target already disables auto-init, WebSocket, authentication and OAuth.
Apply the same Kurlyk settings to every translation unit in the process.
With either selection the host calls `kurlyk::init` and `kurlyk::deinit`.

Install to a **clean prefix** when upgrading a previous bundled HTTP SDK.
Old releases left `include/kurlyk.hpp` and `include/kurlyk/` at the common
root. Those files may also belong to a full Kurlyk installation, so the
installer leaves them in place. Configure consumers in a fresh build tree
and remove the old prefix from the search path. The current HTTP package
uses its own directory. A full client keeps its generated WebSocket bridge.
To install the application-facing component alone, use
`cmake --install build --component RateWeaver --prefix /path/to/sdk` and
provide Time Shield and all selected optional dependencies separately.

### One client for several libraries

A later `find_package(kurlyk)` cannot change a choice already made by
`rateweaver::service`. Loading the HTTP-only component first and linking a
second library with the full client can mix AUTH and OAuth definitions and
disable WebSocket. A host that needs all features can reject this combination
at configure time. For example, with the optional ProxyQ transport and both
libraries' JSON providers installed, use the common parent scope.

```cmake
find_package(kurlyk 1.2.1 EXACT CONFIG REQUIRED)
find_package(rateweaver 0.2.0 EXACT CONFIG REQUIRED COMPONENTS service providers)
find_package(proxyq 0.1.0 EXACT CONFIG REQUIRED COMPONENTS kurlyk providers)
get_target_property(selected rateweaver_deps::kurlyk INTERFACE_LINK_LIBRARIES)
if(NOT selected STREQUAL "kurlyk::kurlyk")
    message(FATAL_ERROR "Select the full Kurlyk client before loading RateWeaver")
endif()
target_link_libraries(my_application PRIVATE rateweaver::service rateweaver::providers
                                             proxyq::kurlyk proxyq::providers)
target_compile_definitions(my_application PRIVATE KURLYK_AUTO_INIT=0)
rateweaver_copy_runtime_dlls(my_application)
```

With `add_subdirectory`, provide the same full `kurlyk::kurlyk` target before
either library and set `RATEWEAVER_DEPENDENCY_MODE=EXISTING`. Supply the
common Time Shield and JSON targets in that parent. Check the selection
after both subdirectories. Keep a single set of Kurlyk feature flags on
all host targets, including the ones built from separate translation units.
Verify compiler dependencies for both header orders. The application owns
the common runtime and shuts it down after the last client has stopped.

### Shared curl deployment and TLS trust

The MinGW binary fallback uses `libcurl-x64.dll` and its matching import
library and headers. Standalone RateWeaver HTTP tests and examples copy the
imported runtime DLL beside their executables automatically. Consumers own
their executable directory and opt in to the exported CMake helper:

```cmake
find_package(rateweaver 0.2.0 CONFIG REQUIRED COMPONENTS kurlyk)
add_executable(my_application main.cpp)
target_link_libraries(my_application PRIVATE rateweaver::kurlyk)
rateweaver_copy_runtime_dlls(my_application)
```

The helper uses CMake's `TARGET_RUNTIME_DLLS`; on non-Windows platforms it does
nothing. It copies DLLs described by imported shared targets, not arbitrary
toolchain runtime dependencies. The host still owns its compiler runtime
deployment and final application installation. Embedded builds do not
automatically deploy host dependencies.

Installing the owned prebuilt dependency includes its DLL, import library,
headers, licenses and a relocatable `CURLConfig.cmake`. The `RateWeaver`
component contains only RateWeaver; `RateWeaverDependencies` contains the owned
HTTP shim and prebuilt curl. Separate relocated prefixes work through
`CMAKE_PREFIX_PATH`, without build-machine DLL paths in the installed package.

The prebuilt backend is LibreSSL. Direct curl probes used native Windows
ROOT/CA trust stores successfully. On Windows, Kurlyk v1.2.1 sets `CURLOPT_CAINFO`
to the client's configured CA file or to adjacent `curl-ca-bundle.crt` when the
setting is empty. The pinned package omits that bundle. For kurlyk HTTPS,
configure a trusted bundle with `HttpClient::set_ca_file()` or deploy
`curl-ca-bundle.crt` beside the executable; direct curl's native-store success
does not establish kurlyk's default HTTPS trust. RateWeaver does not disable
certificate verification or replace the host's TLS settings. For the opt-in
live example, set `RATEWEAVER_LIVE_CA_FILE=/path/to/cacert.pem`.

## Host lifecycle

For a full native host, provide `CURL::libcurl`, genuine `kurlyk::kurlyk` and
`time_shield::time_shield` before adding RateWeaver. Verify that the Time Shield
target actually represents v2 and that curl headers, import/static library and
loaded runtime belong to the same qualified build. Target-name precedence does
not perform an ABI audit or upgrade an older host dependency.

```cmake
# The host has already configured compatible shared dependencies and targets.
foreach(dependency CURL::libcurl kurlyk::kurlyk time_shield::time_shield)
    if(NOT TARGET ${dependency})
        message(FATAL_ERROR "Configure the shared host dependency first: ${dependency}")
    endif()
endforeach()
set(RATEWEAVER_DEPENDENCY_MODE EXISTING CACHE STRING "" FORCE)
set(RATEWEAVER_ENABLE_KURLYK ON CACHE BOOL "" FORCE)
set(RATEWEAVER_BUILD_PROVIDERS ON CACHE BOOL "" FORCE)
# The host also supplies nlohmann_json::nlohmann_json or its installed package.
add_subdirectory(external/rateweaver-cpp)
target_link_libraries(engine_host PRIVATE rateweaver::kurlyk rateweaver::providers)
rateweaver_copy_runtime_dlls(engine_executable)
```

Here `engine_host` and `engine_executable` denote the embedding application's
existing targets. Keep native HTTP/WebSocket/Auth/OAuth, Asio backend and startup
macros coherent across all translation units. Reuse an existing network-runtime
owner. If the host adopts explicit startup, consistently select
`KURLYK_AUTO_INIT=0` for every native consumer rather than mixing startup policies.

### Low-level refresh

For direct `KurlykRefresh` use, the host owns one process-wide Kurlyk runtime
and one persistent, dedicated `HttpClient` per provider identity. Configure headers, TLS, native
timeouts/retries and rate-limit handles once. Construct `KurlykRefresh`, submit
with `start()` and call `poll()` from the host event loop. Parsing/publication
happen on that host thread. `KurlykRefresh` creates no worker or scheduler.

`min_interval_ms` uses monotonic time; quote timestamps use UTC milliseconds.
Those clocks are separate from native HTTP limits. Busy starts cannot overlap
one provider's request. A successful poll publishes one complete validated
source snapshot. Failure preserves the previous snapshot.

`cancel()` blocks publication of the current attempt and asks Kurlyk to
cancel its request by ID. `stop()` also disables subsequent starts. Both
return without waiting for the transport. The host can keep using its
event loop and consume the terminal result with `poll()`. Keep clock captures
alive through callback completion. In manual mode, pump `kurlyk::process()`
until pending work drains. Destroy clients on the owning thread before
`kurlyk::deinit()`. A host that needs a native completion barrier can use
`wait_requests_for()` outside callbacks while a worker is running.

For a loopback service that must bypass proxy settings, explicitly call
`client.set_direct_connection(true)`. External providers inherit the
application's proxy policy. See the [provider guide](providers.md) and
[Kurlyk integration notes](kurlyk-limitations.md).

## Conversion input and output

Capture one `QuoteBook::Snapshot` and construct an immutable `QuoteGraph` for a
consistent valuation. A router borrowing a named graph must stop using it
before it is destroyed or reassigned. Constructing a router directly from
`QuoteGraph(book.snapshot())` retains the temporary. Passing `std::move(graph)`
transfers the graph into shared storage. Copies of the router share the
retained graph. Supply a finite amount, source and target codes, and valuation
time. Choose explicit maximum age, future-skew,
source/quorum and fallback policies before converting financial values.

`ConversionResult::status` describes the outcome. `amount` is present only on
success; valid zero and negative amounts are supported. Never replace an
unavailable result with the original number under a target-currency label.
Identity conversion accepts equal valid normalized codes without graph
membership. A one-element explicit route has the same behavior. Verify
membership with `graph.has_currency(normalize_currency_code(code))` if required.
A missing source code is invalid. The host must identify the original currency
before calling the router.

The ordered route owns each contributing quote, source ID, direction,
timestamps, `QuoteOrigin` and `QuoteUsage`. `Observed` identifies a source
observation, not accuracy or freshness. `Synthetic` identifies an explicit
assumption. `LastKnownFallback` records bounded reuse of an older observation
without changing its origin. The library never invents a parity. Distinct source
IDs prevent duplicate votes but do not prove independent upstream data.

`NoRoute` means the bounded search found no route. `PolicyRejected` covers
rejected quote candidates, invalid policy and exhausted search-work budget.
Any rejected candidate can set that coarse failure flag, including a dead end
unrelated to the destination. It is not a complete route-failure explanation.
Other statuses distinguish invalid input and arithmetic failure. For a direct pair,
`RateRouter::diagnose_pair()` returns the existing `QuotePolicyResult` with
candidate exclusions and aggregation status. It does not search routes or relax
policy when a conversion is unavailable.

The opt-in report reuses `QuotePolicyResult`, keeping `ConversionResult` focused
on the amount and selected route evidence. A full candidate-search tree in every
result would require a separate bounded, route-wide diagnostic contract; this
direct-pair interface does not imply one.

## Time, unavailable data and precision

`published_at` is a known publication instant, `effective_at` is when the rate
starts applying, and `retrieved_at` is successful response completion.
`reference_time` is the valuation instant. Daily adapter calendar dates are
effective-date markers, normalized to UTC midnight when only a day is supplied;
they are not invented publication instants. Future effective rates cannot value
current money, including explicit synthetic assumptions, even with clock-skew
allowance or a disabled age limit. LastKnown only relaxes age. Freshness uses publication,
otherwise effective, otherwise retrieval time. A configured age limit rejects
an observed quote without those timestamps. Leaving `max_age_ms` unset disables
the age limit; it is not a financial preset.

`effective_at` is an appended optional `Quote` constructor argument, preserving
the meaning of existing calls while separating applicability from publication.
Keeping it on the attributed observation avoids a parallel time hierarchy and
translation between parser, graph and route metadata. It does not invent finer
precision than the provider supplies.

Convert known `(amount, currency, valuation time)` components before adding them.
A mixed-currency total cannot be converted unless its components remain known.
Choose valuation time from the monetary event, for example settlement/booking
time or the balance snapshot's `as_of`. `reference_time` checks supplied quotes;
it does not look up history. Without appropriate historical observations, return
unavailable.

Rates/amounts use binary `double`. RateWeaver checks nonfinite results and
overflow/underflow but does not implement decimal money, minor units, rounding
modes or accounting policy. The host owns precision and rounding at its
financial boundary. See [conversion](../examples/convert.cpp) for the domain
model and [persistent refresh](../examples/provider_refresh.cpp) for lifecycle;
the live provider smoke remains a separate opt-in diagnostic.

## RateService facade

Use [`<rateweaver/service.hpp>`](../include/rateweaver/service.hpp) for
periodic refresh and read-only access to the latest rates. Enable
`RATEWEAVER_ENABLE_KURLYK`. For the CDN and CBR factories also enable
`RATEWEAVER_BUILD_PROVIDERS`. A custom `Provider` needs no JSON or XML target.

```cmake
find_package(rateweaver 0.2.0 CONFIG REQUIRED COMPONENTS service providers)
target_link_libraries(my_app PRIVATE rateweaver::service rateweaver::providers)
rateweaver_copy_runtime_dlls(my_app)
```

### Host loop and worker

Choose the Kurlyk mode **before registering the first provider**. Constructing
a native client can initialize Kurlyk if the application has not done so.
Use `KURLYK_AUTO_INIT=0` consistently across the host for explicit startup.
RateService never calls `kurlyk::init()`, `kurlyk::process()` or `kurlyk::deinit()`.
Choose the service mode separately. All four combinations are supported.

| Kurlyk mode | Manual RateService | Background RateService |
| --- | --- | --- |
| `kurlyk::init(false)` | Host calls both `kurlyk::process()` and `service.process()` | Host pumps Kurlyk, service worker polls providers |
| `kurlyk::init(true)` | Native worker drives HTTP, host calls `service.process()` | Native worker drives HTTP, service worker polls providers |

The following snippets use `<rateweaver/service.hpp>`,
`<rateweaver/providers.hpp>` and `<iostream>`. The host supplies its event loop and TLS
configuration. The [manual example](../examples/rate_service_manual.cpp)
includes a deadline and handles an unavailable rate.

```cpp
kurlyk::init(false);
{
    rateweaver::RateService service;
    service.add_provider(rateweaver::cdn_provider("USD"));
    while (running) {
        kurlyk::process();
        service.process();
        // Handle application work and wait for the next host tick.
    }
    service.stop();
}
kurlyk::deinit();
```

For [background operation](../examples/rate_service_background.cpp), keep
the owner alive while serving requests. This handler runs on the service
worker. Transfer results to the application thread when needed.

```cpp
kurlyk::init(true);
{
    rateweaver::RateService service;
    service.add_provider(rateweaver::cbr_provider());
    service.add_provider(rateweaver::cdn_provider("USD"));
    service.set_on_updated([&](const rateweaver::RatesUpdatedEvent&) {
        if (const auto result = service.convert(1000.0, "USD", "RUB")) {
            std::cout << *result.amount << " RUB\n";
        }
    });
    if (service.start()) {
        // Run the application here.
    }
    service.stop();
}
kurlyk::deinit();
```

### Public contract

`RateService` is noncopyable. Its explicit constructor takes
`RateServiceOptions options = {}`. The options contain `RouterOptions routing`
and `std::chrono::milliseconds process_interval{100}`. A nonpositive worker
interval throws `std::invalid_argument`. The worker performs an immediate
pass and then waits interruptibly **after each pass**. Slow parsers or
handlers delay all providers on that service. The host determines the manual
tick frequency. Each provider has its own [refresh settings](providers.md#rateservice-configuration).

| Operation | Effect |
| --- | --- |
| `void add_provider(Provider, ProviderOptions = {})` | Registers a unique source while idle. Invalid or duplicate input throws `std::invalid_argument`. Closed registration throws `std::logic_error`. |
| `bool process()` | Selects manual mode on first use and attempts due requests immediately. Returns true for an accepted pass, even if no rate changed. Returns false during another pass, from a nested call, in background mode or after stop. Call outside Kurlyk callbacks. |
| `bool start()` | Starts one worker from idle. Returns false after any mode selection or stop. Thread creation errors propagate and leave the service idle. |
| `bool is_running() const noexcept` | True only in background mode until stop is requested. Manual mode always reports false. |
| `void stop() noexcept` | Terminal and repeatable. Closes registration, wakes the worker and requests cancellation of this service's requests by ID. Recreate the service to change providers or restart. |
| `bool is_ready() const noexcept` | True once a nonempty graph has been published, even with other providers pending or failing. It says nothing about a particular route or freshness. |
| `std::shared_ptr<const QuoteGraph> snapshot() const noexcept` | Empty before the first publication. A retained graph survives updates, stop and service destruction. |
| `ConversionResult convert(double, std::string_view, std::string_view) const` | Converts an amount from source to target against one snapshot. Before publication the result is `NoRoute`, including for equal codes. |
| `std::optional<double> get_rate(std::string_view, std::string_view) const` | Converts one unit. Returns an empty optional if the route or policy fails. |

An external `stop()` waits for the current pass, including its handlers,
and joins the worker if present. From a parser or handler, `stop()` requests
shutdown and returns without waiting on itself. The owner calls `stop()`
again or destroys the service after the handler returns. Keep captured
objects alive until that barrier. Avoid making a handler wait on the thread
joining it. A native cancellation is asynchronous. Let the host continue
driving Kurlyk and destroy the service before global teardown. A stopped
service retains its last published rates.

### Events and snapshots

Register a handler with `set_on_provider_result(std::function<void(const ProviderResultEvent&)>)`
or `set_on_updated(std::function<void(const RatesUpdatedEvent&)>)`. Pass `{}`
to clear it. A dispatch already holding a handler can finish. Callbacks run
on the manual caller or service worker, outside service locks and outside
Kurlyk's native callbacks. They may call `convert()`, `get_rate()`, `snapshot()`,
replace handlers or request stop. Each handler exception is caught separately.
Parser exceptions yield `ParseError`. Copy event data needed after return.
Other processing exceptions propagate to a manual caller. The background
worker waits until its next tick and continues with the last published graph.

1. Each pass polls providers in registration order. Only `Updated` changes the
   book. A pass with several successful source replacements publishes one graph
   with the final book revision. Conversions never rebuild it. A 304 or error
   alone leaves the pointer and revision unchanged.
2. After publication the service delivers `ProviderResultEvent` with
   `std::string source_id` and `RefreshResult result` for each completed
   refresh, including errors and validated 304s.
3. At most one `RatesUpdatedEvent` follows, with `std::uint64_t revision`
   equal to `graph->revision()` and `std::shared_ptr<const QuoteGraph> graph`.
   A stop request suppresses remaining deliveries. Stop does not guarantee
   a final cancellation event for every provider.

Independent conversions can see different publications. For a group of
valuations retain the snapshot while the router borrows it. Use the same
`RouterOptions` and fix `aggregation.reference_time` if both conversions
must use the same valuation instant.

```cpp
if (const auto graph = service.snapshot()) {
    const auto revision = graph->revision();
    const rateweaver::RateRouter router(*graph, options);
    const auto usd = router.convert(1000.0, "RUB", "USD");
    const auto eur = router.convert(1000.0, "RUB", "EUR");
    // Check usd and eur separately. Both used revision.
}
```

## Qualification for an existing engine host

Configure a single compatible Time Shield 2, JSON/XML, CURL and native kurlyk
target graph before adding RateWeaver. Reuse `kurlyk::kurlyk` with its existing
features. Link `rateweaver::service` or `rateweaver::kurlyk` into the capability
that owns refresh. The host owns global runtime startup and shutdown.
The independent full-client test verifies the included C++17 HTTP/WebSocket
scenario; a downstream application's exact feature/ABI graph still needs its
own integration check.

Resolve one application-owned trusted CA bundle location and pass it to each
native HTTP client through `set_ca_file()` before constructing refresh. With
`RateService`, use `ProviderOptions::configure_client` for this step. Deploy
the chosen curl DLL beside the executable with the explicit runtime helper.
Use the common qualified 8.24.0 pin for fallback resolution; an already provided
host target wins, so updating a library's fallback does not silently replace a
host's existing curl. Review that host pin separately before deployment.

Keep the previous QuoteBook snapshot on provider failure and apply explicit
freshness and availability rules at valuation. The host sets the engine-wide
receive budget before starting HTTP work. A per-attempt limit is optional.
These budgets cover receive staging only. Include retained responses, parser
allocations and snapshots in your own process sizing. A limit failure is
terminal and requires no group cancellation. See the [budget and lifecycle
contract](kurlyk-limitations.md) for precise scope.
