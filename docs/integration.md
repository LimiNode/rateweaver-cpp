# Embedding and conversion contract

RateWeaver supplies attributed currency valuation rates. Daily reference feeds
are not broker tick streams, execution prices or a historical rate database.

## Build and dependency ownership

Link `rateweaver::rateweaver` for Core, Aggregation and Routing. Core requires
Time Shield 2.0 and platform thread support, but no HTTP, JSON or XML library.
Optional components are `rateweaver::providers` (CDN/CBR JSON),
`rateweaver::ecb` (ECB XML) and `rateweaver::kurlyk` (native async refresh).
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
ROOT/CA trust stores successfully. On Windows, Kurlyk v1.2.0 sets `CURLOPT_CAINFO`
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

The host owns one process-wide kurlyk runtime and one persistent, dedicated
`HttpClient` per provider identity. Configure headers, TLS, native
timeouts/retries and rate-limit handles once. Construct `KurlykRefresh`, submit
with `start()` and call `poll()` from the host event loop. Parsing/publication
happen on that host thread. RateWeaver creates no worker or scheduler.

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

## Qualification for an existing engine host

## RateService facade

`RateService` is an optional composition layer over `QuoteBook`, `QuoteGraph`,
`RateRouter`, `HttpClient` and `KurlykRefresh`. Enable
`RATEWEAVER_ENABLE_KURLYK` and link `rateweaver::service` when it is needed.
The core target remains independent of HTTP dependencies.

The application owns the global Kurlyk runtime. The service never calls
`kurlyk::init`, `kurlyk::process` or `kurlyk::deinit`.

Manual integration uses the application's existing loop:

```cpp
kurlyk::init(false);
rateweaver::RateService service;
service.add_provider(rateweaver::cdn_provider("USD"));
while (running) {
    kurlyk::process();
    service.process();
}
service.stop();
kurlyk::deinit();
```

Background integration is intended for small programs:

```cpp
kurlyk::init(true);
rateweaver::RateService service;
service.add_provider(rateweaver::cdn_provider("USD"));
service.start();
// application work
service.stop();
kurlyk::deinit();
```

The first refresh is attempted on the first `process()` iteration. Providers
must be registered before processing starts. `process()` and the service worker
share one serialized implementation. `stop()` is terminal and idempotent. A
second `start()` after `stop()` is rejected. User callbacks run on the manual
caller thread or the service worker after service locks have been released.
They may call conversion methods and `stop()`.

Configure a single compatible Time Shield 2, JSON/XML, CURL and native kurlyk
target graph before adding RateWeaver. Reuse `kurlyk::kurlyk` with its existing
features; link `rateweaver::kurlyk` only into the engine capability that owns
refresh. Keep HTTP clients, scheduling and runtime startup/shutdown in the host.
The independent full-client test verifies the included C++17 HTTP/WebSocket
scenario; a downstream application's exact feature/ABI graph still needs its
own integration check.

Resolve one application-owned trusted CA bundle location and pass it to each
native HTTP client through `set_ca_file()` before constructing refresh. Deploy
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
