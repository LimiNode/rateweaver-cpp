# Providers and native asynchronous refresh

## RateService facade

The optional `RateService` facade owns one dedicated `kurlyk::HttpClient` and
one `KurlykRefresh` for every registered `Provider`. It applies a sequential
Kurlyk rate limit with `max_in_flight == 0`, so a later refresh is queued by the
native limiter instead of being rejected by a per-client admission cap.

`ProviderOptions` contains refresh cadence, retry and timeout settings. The
`configure_client` callback is the escape hatch for provider-specific native
settings. It runs before `KurlykRefresh` is constructed. RateService does not
duplicate the `HttpClient` API.

Only a terminal `RefreshStatus::Updated` rebuilds and publishes the immutable
graph snapshot. Errors leave the previous source batch and previous graph
available. `RatesUpdatedEvent` reports the snapshot revision and a
`ProviderResultEvent` reports each terminal result.

The service owns neither global Kurlyk initialization nor teardown. Destroy
the service, its clients and refreshers before calling `kurlyk::deinit()`.

A `Provider` holds a source ID, URL and parsing function. Parsing owns normalized
quotes and distinguishes complete, partial, empty and malformed data. It has no
HTTP lifecycle dependency. JSON adapters require `rateweaver::providers`; ECB
independently requires `rateweaver::ecb`. Native refresh requires
`rateweaver::kurlyk`. Core requires Time Shield 2.0 but no HTTP/JSON/XML runtime.

| Factory | Endpoint/data | Effective timestamp |
| --- | --- | --- |
| `cdn_provider("USD")` | Fawaz Ahmed Currency API, `https://cdn.jsdelivr.net/npm/@fawazahmed0/currency-api@latest/v1/currencies/usd.json` | Feed `date`, day precision |
| `cbr_provider()` | `https://www.cbr-xml-daily.ru/daily_json.js`, third-party redistribution of Bank of Russia rates | Feed `Date`, normalized from its explicit UTC offset |
| `ecb_provider()` | Official ECB `https://www.ecb.europa.eu/stats/eurofxref/eurofxref-daily.xml` | Daily `Cube time`, day precision |

CDN quotes units per base. CBR quotes foreign currency to RUB using
`Value / Nominal`; ECB quotes EUR to foreign currency. Core derives reciprocals
unless the same source supplies an explicit reverse observation.

Daily adapters set `effective_at`, leaving `published_at` absent: a source rate
date does not establish an exact publication instant. CDN/ECB dates map to UTC
midnight as day-resolution effective markers. CBR's timestamp is normalized to
UTC. `retrieved_at` records successful final-response completion. Retrieval never
replaces known source time merely to make old data fresh.

## Persistent client and host polling

The [bundled HTTP target](dependencies.md) uses Kurlyk v1.2.0 with explicit
runtime startup. Applications with a full Kurlyk client can reuse their
existing target, including WebSocket, authentication and TLS settings. Use
one set of feature and startup macros across translation units.

```cmake
find_package(rateweaver 0.2.0 CONFIG REQUIRED COMPONENTS providers kurlyk)
target_link_libraries(my_app PRIVATE rateweaver::providers rateweaver::kurlyk)
```

Keep one persistent client and one refresh object per source identity.
Configure TLS, headers, timeout, retry and rate-limit handles once. The
constructor sets the provider URL, streaming, decoded body limit, optional
receive budget and valid 304 status. These settings persist on the client.
Use `set_direct_connection(true)` for a local endpoint that must bypass
proxies. The default honors the client's environment and proxy policy.

```cpp
#include <rateweaver/providers.hpp>
#include <rateweaver/runtime.hpp>

// The application owns the running Kurlyk processor.
struct DailyFeed {
    rateweaver::QuoteBook book;
    kurlyk::HttpClient client;
    rateweaver::KurlykRefresh refresh;

    DailyFeed()
        : refresh(book, configure(), rateweaver::cdn_provider("USD"), options()) {}

    void tick() {
        if (const auto result = refresh.poll()) {
            // Inspect result->status, native_error and diagnostic here.
            // Updated has already replaced this source in the book.
        }
        if (!refresh.busy()) {
            const auto start = refresh.start();
            // Started requires polling. NotDue leaves the book unchanged.
            (void)start;
        }
    }

private:
    kurlyk::HttpClient& configure() {
        client.set_timeout(5);
        client.set_connect_timeout(3);
        client.set_retry_attempts(2, 250);
        client.set_rate_limit(2, 1000);
        client.set_headers({{"Accept", "application/json"}});
        return client;
    }

    static rateweaver::RefreshOptions options() {
        rateweaver::RefreshOptions limits;
        limits.min_interval_ms = 60000;
        limits.max_body_bytes = 1024 * 1024;
        limits.max_receive_memory_bytes = 4 * 1024 * 1024;
        return limits;
    }
};
```

This example illustrates the host event loop. Configure a trusted CA file as
described in the [TLS guide](integration.md#shared-curl-deployment-and-tls-trust).
Choose the refresh cadence and budgets for your feed. A one-minute minimum
interval is independent of Kurlyk's request rate limits.

The host calls `tick()` periodically. Do not mutate the client concurrently
or independently publish the same source. Different clients may publish to
one `QuoteBook`. A shared `HttpRateLimitHandlePtr` can coordinate clients.
RateWeaver adds no network queue, retry engine, rate counter or worker.

| Operation | Contract |
| --- | --- |
| `start()` | `Started` means there will be a result to poll. A zero native ID produces `NetworkError` on the next poll. `Busy` and `NotDue` start no new work. |
| `poll()` | Returns an empty optional while idle or waiting, then one terminal result. Parsing and publication run on this thread. |
| `cancel()` | Blocks publication immediately and requests cancellation of this ID. Poll to completion before restarting. |
| `stop()` | Also disables future starts. Calling it repeatedly is safe. |
| `busy()` | Includes an unconsumed result, cancellation in progress and host-side parsing. |

With `kurlyk::init(false)`, continue calling `kurlyk::process()` until native
requests drain. With a worker, continue polling or wait for completion on
the owning host thread. Destroy the client before global shutdown. The
[complete example](../examples/provider_refresh.cpp) runs two updates.
Pass a loopback URL and `--direct` to use a local test feed without a proxy.

## Two clock domains and lifetime

`start()` and `poll()` are host-serialized; `cancel()`/`stop()` may run concurrently.
The fifth constructor argument is the UTC clock sampled only at final native
completion. The optional sixth is a monotonic clock sampled only by host/start.
Defaults use Time Shield `ts_ms()` and `monotonic_ms()`. UTC jumps do not affect
cadence. Failures consume the interval; a backward injected monotonic clock
returns NotDue until the interval can again be measured.

Clocks/parser run outside the state mutex and may re-enter cancel/stop. Injected
clock captures must be thread-safe and survive callback drain, including after
refresh destruction. They must not destroy/wait on the native client from its
callback. The default clocks own no host state. Parsing/publication occur on
the host thread; the fence is checked again before publication.

The native callback captures shared operation state. It never uses the book,
client or refresh object directly. The book and client must outlive host calls
that use them. Destroying the refresh calls `stop()`. Keep clock captures alive
until callbacks drain, even when the refresh has been destroyed. Do not wait
for the client or destroy it from a processor callback.

A cancellation already observed by `poll()` skips parsing. A cancellation
during parsing is checked again before publication. Kurlyk processes an
accepted cancellation asynchronously. If the operation is already complete
or shutdown prevents registration, the publication decision still holds.
A completed publication cannot be undone by a later cancellation.

## Accepted data, publication and freshness

Only a complete, nonempty validated batch publishes by default. HTTP/network
failure, timeout, cancellation, oversized/malformed/empty data preserve the
previous quotes and revision. Partial results do too unless `accept_partial`
explicitly permits replacing the source snapshot with its valid subset.
QuoteBook independently validates source ownership and the complete batch.

Successful publication saves the ETag. An expected 304 returns NotModified
without changing revision or publication/effective/retrieval timestamps.
Unsolicited 304 is an error. UTC retrieval time is captured in the final native
callback; delayed host polling does not change it. Retry notifications never
publish. Final content already contains all streamed chunks and is not appended
again; native retries stop once a streaming chunk has been emitted.

Kurlyk checks `max_body_bytes` before appending each decoded body fragment.
The default is 1 MiB and a zero body limit is invalid. The independent
`max_receive_memory_bytes` option defaults to zero, which leaves the client's
setting unchanged. A nonzero value sets the per-attempt limit. The application
sets any shared engine limit. A refusal returns `ResponseTooLarge` or
`ReceiveMemoryLimitExceeded` with the native error, even with HTTP 200.
No accepted prefix reaches the parser. Neither result requires an additional
cancel or drain poll. See [budget accounting](kurlyk-limitations.md).

Freshness uses `published_at`, then `effective_at`, then `retrieved_at`. Future
effective rates are rejected, including explicit synthetic assumptions, even
with publication-clock skew allowance or a disabled age limit. LastKnown only
relaxes age.
Observed quotes without timestamps are rejected when an age limit is set;
leaving `max_age_ms` unset disables that limit. Distinct source IDs prevent
duplicate votes but do not prove independent upstream observations. Parser
success does not override quorum, NoConsensus, age/skew or LastKnown policy.

These are current daily snapshots, not historical storage. `reference_time`
does not select historical quotes, and the host owns decimal/accounting rounding.
The compact [provider_refresh example](../examples/provider_refresh.cpp) shows
two updates through one client. The opt-in [live smoke](../examples/live_providers.cpp)
diagnoses real feeds, including future-effective data; its separate feed-date
routing check does not authorize current valuation. External unavailability
returns 77 (SKIP). Mandatory tests use loopback HTTP and deterministic fixtures.
