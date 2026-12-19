# RateWeaver architecture and API review

## Scope

This review covers the v0.1.1 release after the Kurlyk v1.2.0 migration.
It inspects ownership boundaries, public API use, file names, include contracts
and documentation. It does not add a broker, execution, historical database or
decimal-accounting layer.

## Findings and decisions

### Domain boundaries

The data path remains:

`QuoteBook -> QuoteGraph -> RateAggregator/QuotePolicy -> RateRouter`.

`QuoteBook` owns complete source batches and revisions. `QuoteGraph` owns an
immutable snapshot and derived reciprocal edges. Aggregation selects rates while
retaining exclusions and contributors. Routing searches bounded simple paths.
Providers parse schemas without depending on transport. `KurlykRefresh` owns
one in-flight attempt and publishes only on the host thread.

The root header now describes its real dependency on Time Shield 2. Core does
not include JSON, XML, Kurlyk or a worker. Optional CMake targets make those
boundaries explicit.

### Lifetime and API ergonomics

`RateRouter(const QuoteGraph&)` still borrows named graphs and documents that
lifetime. Construction from an rvalue stores a shared immutable graph, so
`RateRouter(QuoteGraph(snapshot), options)` is safe and copies share ownership.
An explicit one-element route and equal valid currency codes remain identity
operations. Unknown equal codes are accepted for compatibility. Applications
requiring membership can call `QuoteGraph::has_currency()`.

`KurlykRefresh` accepts a persistent client by reference. It stores no client
copy and never runs application parsing in a native callback. `cancel()` uses
the request ID, so another request on the same client continues. `stop()` is a
terminal fence. The client and injected clock captures outlive callback drain.

### Header and file conventions

The public file set uses lower-case snake_case names for multi-contract and
utility headers. Umbrellas use the domain name. Public include paths remain
stable. Implementation headers use canonical `<rateweaver/...>` paths and include
their direct standard and domain dependencies. Doxygen comments document public
types, lifetimes, and limits.

The routing and runtime domains each have one cohesive implementation. Their
implementations live directly in `routing.hpp` and `runtime.hpp`, while the
historical `routing/router.hpp` and `runtime/kurlyk_refresh.hpp` paths remain
small forwarding headers for source compatibility. Core, aggregation and
provider implementations remain split because those domains contain several
independent contracts.

The test build compiles each header as the only include in a component-specific
translation unit. Core headers do not see optional JSON/XML/HTTP include paths.
The providers, ECB and Kurlyk groups each receive only their own target.

### Dependency and CMake review

The project remains a C++17 header-only interface. The Kurlyk submodule is
pinned to v1.2.0. Installed and embedded discovery requires Kurlyk 1.2.0.
Existing host targets retain their feature definitions and runtime ownership.
A package policy test rejects a stale 1.1.1 package and accepts a 1.2.0 full
client. Curl resolution probes no longer redetect a compiler for each CMake-only
policy case, so MSVC completes within the CTest timeout.

The HTTP-only target does not initialize Kurlyk's Asio/WebSocket dependencies.
The full-client check still compiles separate HTTP and WebSocket translation
units against one runtime.

### Tests and limits

Loopback tests cover decoded body boundaries, admission refusal, cancellation
races, request-ID isolation, active peer disconnect, shared receive budgets,
repeated manual processing, ETag/304, retry and publication preservation.
MinGW and MSVC compile all public headers. Linux uses system OpenSSL for source
curl. The independent installed consumer is built from relocated prefixes.

Receive budgets bound Kurlyk staging charges as specified upstream. They do not
bound every allocation in a C++ process or process RSS. Allocation-fault
injection, separate memory-safety research and repeat sanitizer jobs remain
outside the agreed v0.1.1 qualification scope. Standard CI sanitizer jobs,
when present, are accepted as their existing coverage.

### Recommendations

- Keep decimal money and rounding in the host.
- Keep historical rate lookup in a separate component.
- Keep package ABI and Kurlyk feature compatibility checks in CI.
- Revisit fragmentation overhead after Kurlyk issue #63.
- Add a route-wide diagnostic contract only as a separate API proposal.

## v0.2.0 facade decision

The new facade is deliberately a thin composition layer. Existing quote
storage, graph construction, routing and provider parsers remain the normative
low-level contracts. `RateService` adds lifecycle, provider registration,
periodic polling and immutable graph publication in one place.

The core target does not depend on Kurlyk. The service target depends on
`rateweaver::kurlyk`, which keeps HTTP opt-in at the CMake boundary. Each
provider has a distinct client and refresh object, while all clients still use
the application's shared Kurlyk engine.

The service worker is an adapter over `process()`, not a second implementation.
There is no `run()` method because a blocking wrapper adds no contract needed by
the current consumers. Callback invocation is outside internal locks, and the
worker keeps shared state alive while a reentrant `stop()` is being handled.
