# RateWeaver validation

## ECB character references

The [provider tests](../tests/provider_tests.cpp) check XML 1.0 character
ranges, numeric overflow, text and attributes, comments, CDATA and escaped
text. Valid and invalid numeric references are exercised in UTF-8, UTF-16
and UTF-32, including both byte orders for the wide encodings.

With `RATEWEAVER_ENABLE_ECB` and `RATEWEAVER_ENABLE_KURLYK` enabled, the
[ECB service test](../tests/ecb_service_tests.cpp) runs without a JSON
dependency. The loopback server tests decimal and hexadecimal references
to U+0000 with both settings of `accept_partial`. The service must reject
the second HTTP 200 as `ParseError` / `Malformed`. That response and the
following 304 preserve the same snapshot at EUR/USD 1.25, revision 1.
The next valid response publishes 1.28 at revision 2. Requests 2 through 4
carry the original ETag, and request 5 carries the new one.

```sh
ctest --test-dir build -C Release -V -R '^rateweaver_(provider_tests|ecb_service)$'
```

## Kurlyk 1.2.1 and the installed SDK (2026-12-29)

On `feff7e8` with both clients at 1.2.0, CMake selected `kurlyk::kurlyk`,
but GCC found the HTTP bundle's raw WebSocket bridge first and failed
to include `client_ws.hpp`. The [installed-client test](../tests/installed_clients.py)
builds a two-translation-unit application linking only `rateweaver::service`.
One unit includes the service first. The other includes Kurlyk first to expose
Windows macros that can also be present in a host application. The test
reads the compiler's dependencies for both units, checks feature macros,
performs local HTTP and (with a full client) WebSocket echo, then checks
a separate HTTP request after service shutdown. It exercises separate,
relocated prefixes and both orders of installation into a clean shared prefix.

Run the [native build](dependencies.md#bundled-standalone) with
`-DRATEWEAVER_TEST_PUBLICATIONS=2000` for the long sequence check.
Set `RATEWEAVER_TEST_KURLYK_120_SOURCE_DIR` to an independent checkout of
`509a5fc25139d98e19ccfc8024dfaa8e6cfdcf3d` with its Asio and
Simple-WebSocket-Server submodules to repeat the oldest full-client test.
The Linux and MSVC Release jobs set both options. The sequence check fails if
eight seconds pass without a publication, or if any event or revision is missing.
The process timeout scales with the requested count because Windows can round
short sleeps up to a full scheduler tick. The local sequence endpoint ends each
HTTP response by closing its side first. This limits client port pressure when
running thousands of connections in parallel test processes. CTest only uses
local fixtures by default.

```sh
ctest --test-dir build -C Release -V -R '^rateweaver_(installed_clients|service_manual|service_background)$'
```

The service suite checks matched source events and consecutive graph revisions
in all four processing combinations. A validated 304, invalid JSON, an oversized
body and a truncated transfer preserve the snapshot and observation times.
The loopback feed also sends a valid JSON prefix, a raw NUL and a second
document. The service reports a parse error and retains the graph and ETag
until the next valid response. Parser tests cover both byte orders of
UTF-16 and UTF-32, zero code units and incomplete trailing units.
Two external stop callers wait for an active handler. The core suite prices
a mixed USD, RUB and USDT batch at the inclusive age limit and one millisecond
later on the same graph. It covers negative and zero amounts, unknown currency,
future applicability and withdrawal of the USDT quote.

## v0.2.0 candidate qualification (2026-12-20)

The [draft PR](https://github.com/LimiNode/rateweaver-cpp/pull/4) started
from v0.1.1 at `f7dd25d50ca5ba3577558146873b2bc495aa3622`. The results
in this section use the original gitlinks at `feff7e8`, including Kurlyk 1.2.0.
The initial candidate `25021ee` ran both named
service tests through manual processing. Its successful results did not
exercise service worker behavior in those tests. The revised suite selects
the **Kurlyk** mode explicitly and exercises both **RateService** modes in
each run. Both example executables also run against loopback feeds.

### Local results

MinGW GCC 15.2, CMake 4.2.3, C++17 Release on Windows x64. The HTTP profiles
use the pinned PREBUILT curl 8.24.0. All listed tests ran without public feeds.

| Profile | CTest | Public headers compiled individually |
| --- | --- | --- |
| Core only | 6/6 | 12 |
| HTTP and service, JSON and XML disabled | 10/10 | 15 |
| HTTP, service, JSON, ECB and examples | 17/17 | 20 |

The installed consumer resolves `service` before requesting any parsers.
Core discovery also runs with all optional dependencies disabled. The
embedded tests include a C++17 application using the full Kurlyk target
with HTTP, WebSocket, authentication and OAuth enabled. RateService and the
low-level refresh share the application's runtime. The two C++ snippets in
both READMEs compile against the relocated installation.

The [service tests](../tests/service_tests.cpp) cover the following cases.

- A first pass submits immediately. Invalid lifecycle transitions, nested
  and concurrent passes are rejected. Stop from a parser or handler does
  not wait on itself. External stop waits for a blocked handler and suppresses
  later delivery. Destruction with an active request produces peer disconnect
  and leaves the shared runtime usable.
- Processing thread identity is checked for both event types. Handlers read
  rates, replace themselves, throw exceptions and request stop. Two completed
  providers in one pass yield two ordered results and one graph notification.
- Concurrent readers use alternating source batches whose cross-rate must
  remain constant. Old graphs survive later publications and service
  destruction. Conversions and validated 304s preserve the snapshot pointer.
- Independent provider intervals, native retries, sequential execution,
  a blocked provider, HTTP 503 after success, an unavailable provider and
  policy-rejected rates exercise readiness and preservation of old data.
  The [native tests](../tests/kurlyk_http_tests.cpp) also verify that a
  zero-frequency sequential limit queues the second request behind a gate.

### Reproduction

Use the [standalone build commands](dependencies.md#bundled-standalone).
To repeat the two service suites and both examples with a fresh loopback
server for each invocation, run the following command.

```sh
ctest --test-dir build-mingw -C Release -R "^rateweaver_service_" --repeat until-fail:10 -V
```

All 40 invocations passed with HTTP, HTTPS and ALL proxy settings pointing
to an unavailable local proxy and no localhost exception. The loopback
clients explicitly selected direct connections. Public feeds retain the
application's proxy policy.

An independent Windows idle check ran one loopback feed with the default
100 ms service interval and a one-hour provider interval. After the first
graph, the host stopped pumping its manual Kurlyk runtime during measurement.
`GetProcessTimes` recorded 15.625 ms of process CPU in 10.003 s with the
service running (about 0.16% of one core), and 0 ms in 10.011 s after stop.
There was one refresh and one revision. The observed difference was one
timer increment. This is a local observation for the idle case, with no
portable timing threshold or throughput claim.

The [PR checks](https://github.com/LimiNode/rateweaver-cpp/pull/4/checks)
identify the exact revisions and conclusions of the GitHub Actions matrix.
Previously excluded qualification areas remain out of scope. The historical
results below apply to their own revisions.

## v0.1.1 qualification (2026-12-18)

This section records the qualification of RateWeaver v0.1.1 with Kurlyk
v1.2.0.

| Profile | Result |
| --- | --- |
| MinGW Release, PREBUILT curl 8.24.0, proxy variables set | 13/13 |
| MinGW Release, SOURCE curl 8.24.0 | 13/13 |
| MinGW Debug, PREBUILT curl 8.24.0 | 13/13 |
| MSVC Release, SOURCE curl with Schannel | 13/13 |
| Core-only MinGW Release | 6/6 |
| Linux Release, SOURCE curl with OpenSSL | 13/13 |
| HTTP integration repeat | 5/5 native and 5/5 manual |
| Installed relocated consumers | Core plus all enabled components passed |
| Full Kurlyk host probe | HTTP and WebSocket shared one runtime |
| Public header probes | Core 12, providers 4, ECB 1, Kurlyk 2 |

The native series covered request-ID cancellation, cancellation reasons,
active peer disconnect, same-client request isolation, admission refusal,
exact decoded body limits, per-attempt and shared receive budgets, retry,
ETag/304, manual processing, shutdown fencing, previous-book preservation,
and the persistent-client example. No network endpoint was required.

The CMake-only resolver probes also cover host-target precedence, SYSTEM,
PREBUILT and SOURCE selection, old Windows curl rejection, stale Kurlyk
1.1.1 package rejection and compatible Kurlyk 1.2.0 selection. The MSVC
resolver completed in 17 seconds after removing repeated compiler detection
from non-compiling policy fixtures.

Architecture and API findings are recorded in [the review](architecture-review.md).
The Russian localization is [README-RU.md](../README-RU.md).

The agreed qualification excludes allocation-fault injection, additional
memory-safety research, and repeated ASan/UBSan/LSan qualification. Existing
standard sanitizer jobs remain accepted as their actual CI coverage. TSan,
functional receive-budget checks, normal concurrency and shutdown, native
HTTP compatibility, performance follow-up and v1.1.1 behavioral compatibility
remain ordinary engineering checks. Merge, tag and release require separate
acceptance.

## Standalone foundation validation

## Release qualification handoff (2026-12-15)

Qualified functional revision: `e0ad27f87cbe67ecf954994ea0382a0cb5327bad`.
The earlier queued-CI report is superseded by these observed completed results:

| Repository / event | Qualified revision | Result | Executed run |
| --- | --- | --- | --- |
| RateWeaver push | `e0ad27f87cbe67ecf954994ea0382a0cb5327bad` | 12/12 jobs successful | [49285220083](https://github.com/LimiNode/rateweaver-cpp/actions/runs/49285220083) |
| RateWeaver PR | `e0ad27f87cbe67ecf954994ea0382a0cb5327bad` | 12/12 jobs successful | [49285228699](https://github.com/LimiNode/rateweaver-cpp/actions/runs/49285228699) |
| kurlyk PR #57 | `81a31a9a83099917ca7adbf06f96bb6a8626eb7f` | 10/10 jobs successful | [49282089073](https://github.com/LimiNode/kurlyk/actions/runs/49282089073) |

Run SHA, completion/conclusion, job count and successful test steps were checked
against GitHub. kurlyk's MinGW integration job
[151627255677](https://github.com/LimiNode/kurlyk/actions/runs/49282089073/job/151627255677)
executed 15/15 passing tests, including `request_group_cancel_test` and
`sequential_rate_limit_test`. Their earlier local expected-status-499 failures
also reproduced with the old binary. The original tests depended on the
state of loopback port 80, so the passing CI run could coexist with local
failures.

Seven local native profiles also passed 13/13, including the opt-in live smoke:
MinGW PREBUILT Debug/Release, MinGW SOURCE Debug/Release, MSVC SOURCE
Debug/Release and Linux SOURCE Release. Core-only Debug passed 6/6. Mandatory
native CI excludes live endpoints and runs 12 tests per configuration.

The [#58 investigation](https://github.com/LimiNode/kurlyk/issues/58)
reproduced a connection failure before cancellation when no server was
listening on loopback port 80. [kurlyk PR #59](https://github.com/LimiNode/kurlyk/pull/59)
controls request completion using a local test server. Its [CI run](https://github.com/LimiNode/kurlyk/actions/runs/49665902649)
passed all ten jobs at `db390b0d107abf58a5ed4980dffc8a583050e695`.

### Clean dependency acquisition

On 2026-12-15, separate HTTPS checkouts were created for the qualified RateWeaver
and kurlyk revisions, without local references, alternates or recovered objects.
All five direct RateWeaver gitlinks were fetched, followed by kurlyk's pinned
Asio and Simple-WebSocket-Server used in the full-client consumer test. The
separate kurlyk checkout fetched all five of its direct submodules, including
Simple-Web-Server, JSON and documentation CSS. SWS commit
`de7cb7c39edd6b4178adcc3f5f17d219720b3cdb` was obtained from its public remote
in both checkouts. The earlier acquisition failure was not reproduced; no pin
change or cache-based object recovery was needed. This observation establishes
availability at the check date, not permanent remote availability.

RateWeaver's production/test dependency closure is deliberately narrower than
an arbitrary recursive initialization of every vendor's benchmarks/docs. Its
required source and binary pins remain in the [dependency registry](dependencies.md).
Optional vendor development submodules outside that closure were not all fetched.

Reproduce source acquisition in a new empty workspace, using the recorded SHA
rather than a moving branch or `submodule update --remote`:

```sh
git clone --no-checkout https://github.com/LimiNode/rateweaver-cpp.git tmp/agent-work/rateweaver-clean
git -C tmp/agent-work/rateweaver-clean checkout --detach e0ad27f87cbe67ecf954994ea0382a0cb5327bad
git -C tmp/agent-work/rateweaver-clean submodule update --init --depth 1 --jobs 8
git -C tmp/agent-work/rateweaver-clean/external/kurlyk submodule update --init --depth 1 --jobs 8 -- external/asio external/Simple-WebSocket-Server
cmake -S tmp/agent-work/rateweaver-clean -B tmp/agent-work/rateweaver-build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DRATEWEAVER_DEPENDENCY_MODE=BUNDLED -DRATEWEAVER_CURL_MODE=PREBUILT -DRATEWEAVER_BUILD_EXAMPLES=ON -DRATEWEAVER_BUILD_PROVIDERS=ON -DRATEWEAVER_ENABLE_ECB=ON -DRATEWEAVER_ENABLE_KURLYK=ON
cmake --build tmp/agent-work/rateweaver-build --parallel 8
ctest --test-dir tmp/agent-work/rateweaver-build --output-on-failure
```

The local qualification used the host's recorded parallelism of 36; choose the
appropriate value for another machine. Configure provisions the pinned curl and
Windows full-client-test OpenSSL packages before CTest. No live provider endpoint
is needed by this command sequence.

The [release notes](release-notes-v0.1.0.md) describe the prepared v0.1.0 scope.
Functional qualification belongs to the revision above; later report-only
commits must not be presented as if those same runs tested a different SHA.

## Final dependency qualification (2026-12-14)

This pass follows reviewed HEAD `27980e483c95be94ff7a9213bb86deff6f3eb49d`.
The dependency registry records the new common curl 8.24.0 binary snapshot,
verified upstream archive/signature evidence and peeled SOURCE release commit.
The Core, aggregation, routing, provider parsers and KurlykRefresh headers are
unchanged. [PR #1](https://github.com/LimiNode/rateweaver-cpp/pull/1)
records the final branch commit and its GitHub Actions runs.

New deterministic checks:

- `rateweaver_native_https_tests` uses real `kurlyk::HttpClient` and
  `KurlykRefresh`: explicit trusted CA succeeds; unrelated CA and incorrect
  hostname fail with curl error 60; a missing CA path fails with error 77; a corrupt CA fails with error 77
  (OpenSSL/LibreSSL) or error 60 (Schannel).
  Every failed refresh retains the populated QuoteBook revision and quote;
  its parser is never called. Both PREBUILT and SOURCE run this test, without
  disabling TLS verification or changing system trust.
- `rateweaver_superproject` now also builds an independent consumer using the
  actual upstream kurlyk CMake project, HTTP/WebSocket/Auth/OAuth enabled,
  C++17 and two translation units. It checks unchanged host definitions,
  shared runtime identity, loopback HTTP refresh plus WebSocket echo/close,
  and absence of duplicate curl/HTTP-only targets or dependency acquisition.
  The earlier target-alias probe remains a target-reuse test only.
  The full-client executable uses private `/bigobj` (MSVC) or `-Wa,-mbig-obj`
  (MinGW GCC) options because Debug Asio/WebSocket templates exceed COFF's
  normal section count; these flags do not propagate to library consumers.
- `rateweaver_curl_resolution` checks positive/negative version resolution in
  both the source resolver and generated installed HTTP package, including
  Windows curl 8.10 rejection, 8.11 acceptance, host precedence and the existing
  non-Windows policy. These policy probes use controlled FindCURL metadata;
  separate relocated-consumer tests exercise real installed artifacts.
- The direct curl runtime test now checks 8.24.0 headers/runtime, LibreSSL 4.4.1
  and actual adjacent DLL loading with Windows PATH restricted to System32.
  Installed consumers retain separate relocated prefixes and explicit DLL
  deployment. Dependency installation preserves all upstream licenses and
  snapshot qualification metadata.

The mandatory matrix remains 12 jobs: Debug/Release Linux/MSVC Core and SOURCE,
and MinGW SOURCE/PREBUILT. Native configurations run 12 mandatory tests (the
full-client scenario is included in superproject); the opt-in live test is
additional. Test dependencies are provisioned before CTest: only pinned Asio
and SWS nested submodules, plus the pinned Windows OpenSSL test package. The
HTTP-only production dependency graph remains unchanged.

The dated evidence below belongs to previous revisions and older curl pins;
it is retained as history and is not a new binary or sanitizer qualification.

## Historical correction (2026-11-21)

Validation date: 2026-11-21. The libcurl dependency correction follows reviewed
HEAD `478e22fee1e1de212efd2ea273c5171b26dd07d5` in PR #1. The PR records
the published corrective HEAD and CI runs at that exact revision.

## Curl resolution and DLL deployment correction

The correction preserves the Core, graph, policy, routing, parser and refresh
contracts. `CURL::libcurl` supplied by a host wins in all modes. `AUTO` then
tries an installed package before the pinned MinGW x64 binary fallback, or the
source fallback on MSVC/Linux. Explicit modes are `SYSTEM`, `PREBUILT` and
`SOURCE`; `BUNDLED` remains a deprecated curl-mode alias for `SOURCE`.
The [dependency registry](dependencies.md) records the platform matrix, immutable
pins and provenance for that historical correction.

Observed local full C++17 runs for this correction:

| Toolchain and curl provider | Release full CTest | Debug full CTest |
| --- | --- | --- |
| MinGW GCC 15.2, `PREBUILT` | 12/12, 66.07 s | 12/12, 139.26 s |
| MinGW GCC 15.2, `SOURCE` | 12/12, 107.84 s | Not run locally; required CI profile |
| MSVC 19.44, `SOURCE` | 12/12, 97.99 s | 12/12, 69.65 s |
| Linux GCC 15.2, `SOURCE` | 12/12, 241.55 s | 12/12, 308.81 s |

The standalone Core-only Debug profile passed 6/6 in 20.16 s, including the
resolver guard/reuse probes and independent installed Core consumer. Mandatory
CI has twelve jobs: Debug/Release Core on Linux/MSVC, full native SOURCE on
Linux/MSVC, and full native PREBUILT and SOURCE on MinGW. PREBUILT jobs do not
initialize `external/curl`; they assert the resolved provider, exact binary
checkout SHA, absence of source curl configuration and matching adjacent DLLs.

The full suite adds `rateweaver_curl_resolution` and
`rateweaver_curl_runtime_tests` to the earlier ten-test configuration. Live
public endpoints remain opt-in and outside mandatory CI. Offline configurations
run eleven tests. The runtime test exercises local HTTPS success, rejection of
an untrusted certificate, and hostname mismatch rejection; the prebuilt path
also checks curl 8.22.0 headers against the loaded runtime, LibreSSL/4.3.2 and
the actual adjacent DLL path. It runs with Windows PATH restricted to System32
and a statically linked test compiler runtime, so a PATH copy cannot hide a
missing curl DLL.

The installed optional consumer similarly runs with a restricted Windows PATH
after moving dependencies and RateWeaver to separate prefixes. It proves DLL
deployment and native lifecycle, rather than public HTTPS trust. Resolver
regressions cover host reuse in every mode, absent `SYSTEM` dependencies and
unsupported `PREBUILT` platforms. Separate configuration checks confirm real
`AUTO` binary acquisition with system discovery disabled, `SYSTEM` discovery
after prefix relocation, rejection of the installed binary package on an
unsupported platform, and deprecated `BUNDLED` cache migration to `SOURCE`.
Existing native/manual HTTP, ETag/304,
persistent-client, headers, multi-TU, embedded and installed Core checks remain.

Binary inspection confirmed x86-64 DLL/import objects, matching 8.22.0 headers,
Windows system/UCRT imports and no separate OpenSSL/LibreSSL DLL requirement.
All fifteen package development files match the original curl-for-win archive.
Direct curl probes under restricted PATH returned HTTPS 200 from curl.se and
cbr.ru using Windows native ROOT/CA trust stores. That probe does not establish
kurlyk's default CA handling: kurlyk v1.1.1 sets a CA file even when the client's
setting is empty, and the pinned package omits its expected adjacent bundle.
The full prebuilt live run therefore supplies `RATEWEAVER_LIVE_CA_FILE`.
See [deployment and trust](integration.md#shared-curl-deployment-and-tls-trust).

No newer verified LimiNode binary was substituted. Curl 8.22.0 has twenty-one
published upstream advisories fixed in 8.23.0; the registry records that limit
and recommends a separately verified package update.

## Previous corrective-pass evidence

The following results belong to reviewed HEAD `478e22f`, whose MinGW HTTP
profile compiled curl from source. They remain historical evidence for the
unchanged runtime paths; they are not a validation of the new binary fallback.

### Toolchains and package checks

The full C++17 configuration enables JSON, XML, native HTTP, examples and the
opt-in live smoke. Debug and Release use active checks, independent of NDEBUG.

| Toolchain | Release full CTest | Debug full CTest |
| --- | --- | --- |
| MinGW GCC 15.2 | 10/10, 131.40 s | 10/10, 107.24 s |
| MSVC 19.44 | 10/10, 77.45 s | 10/10, 66.11 s |
| Linux GCC 15.2, Ubuntu/WSL | 10/10, 292.01 s | 10/10, 192.03 s |

Each full suite contains ten tests: live providers, Core, multi-TU linkage,
embedded host, parser fixtures, native HTTP, manual HTTP processing, persistent
refresh example, installed Core, and installed optional components. Live HTTPS
is opt-in; mandatory CI runs the other nine. All 19 public headers also compile
individually as the first and only include of their translation units.

Builds use RateWeaver's pinned submodules, including source-built curl, without
consumer-repository include/library paths. Separate executable checks cover:

- Embedded host: real TimeShield, JSON, pugixml and HTTP targets exist before
  RateWeaver is added. Discovery is then disabled; target reuse and absence of
  new duplicate targets are checked. JSON/XML parsing and native client lifecycle
  code are linked and run.
- Installed package: RateWeaver and dependencies occupy separate, relocated
  prefixes. Registries are disabled and source paths in exports are rejected.
  Core runs with JSON/XML/kurlyk/CURL discovery disabled. Missing mandatory
  TimeShield fails configuration. The optional consumer parses feeds and links
  native HTTP using installed packages.
- Fresh first configuration: a new core-only MinGW Debug tree passed 5/5,
  including separate-prefix Core, missing-TimeShield rejection and host reuse.
  Dependency build directories are captured without relying on install scripts
  that do not exist until generation.

Core has 217 active checks and the full parser fixture executable has 111.
They cover atomic snapshots, canonical reciprocals and explicit reverse quotes,
source/quorum/outlier policy, final NoConsensus refusal, bounded LastKnown,
arithmetic limits, identifier grammar, direct-pair diagnostics and time semantics.

An initial Linux Debug host fixture exceeded its former 120-second budget while
installing dependencies and compiling the independent consumer on a WSL-mounted
drive alongside sanitizer builds. The three package/build fixtures now allow
300 seconds; native HTTP/manual liveness timeouts are unchanged. Its interrupted
link left an invalid scratch executable, which was removed and linked again.
The matrix reports completed runs rather than counting the timeout as passing.

## Dependency graph and reproduction

CMake 3.21+ and C++17 are required. Exact tags and gitlinks are in the
[dependency registry](dependencies.md). Core requires Time Shield 2.0 and
platform Threads; JSON, XML and native HTTP remain optional. Time Shield 1.x
is unsupported; old header paths are not probed as a fallback.

Standalone defaults to `RATEWEAVER_DEPENDENCY_MODE=BUNDLED`; embedded builds
default to `EXISTING`. Compatible existing targets take precedence in both.
The separately named `RateWeaverKurlykHttp::client` owns HTTP-only kurlyk,
CURL and Threads. It does not replace upstream's full `kurlyk::kurlyk` target
or configure unused WebSocket dependencies.

```sh
git submodule update --init external/time-shield-cpp external/kurlyk external/json external/pugixml
cmake -S . -B tmp/agent-work/release -DCMAKE_BUILD_TYPE=Release \
  -DRATEWEAVER_DEPENDENCY_MODE=BUNDLED -DRATEWEAVER_CURL_MODE=PREBUILT \
  -DRATEWEAVER_BUILD_EXAMPLES=ON -DRATEWEAVER_BUILD_PROVIDERS=ON \
  -DRATEWEAVER_ENABLE_ECB=ON -DRATEWEAVER_ENABLE_KURLYK=ON
cmake --build tmp/agent-work/release
ctest --test-dir tmp/agent-work/release -C Release --output-on-failure
```

Windows routine validation adds `-G "MinGW Makefiles"`; the MSVC profile uses
`-G "Visual Studio 17 2022" -A x64` and `--config Debug` or `Release`.
For MSVC/Linux source validation, also initialize `external/curl` and select
`RATEWEAVER_CURL_MODE=SOURCE`. Linux uses Unix Makefiles and system OpenSSL
development packages. Windows
source-built curl uses Schannel. The pinned `curl-8_23_0` source header reports
`8.23.0-DEV`; this is the upstream string at the documented gitlink, not an
alternative dependency revision. Vendor files are unchanged.

## Time and API corrections

`ts_ms_t` aliases Time Shield's type. UTC samples use `time_shield::ts_ms()`;
refresh intervals use `time_shield::monotonic_ms()`. Tests jump UTC forward and
backward while cadence remains controlled by monotonic time. Final callbacks
sample UTC, so delayed polling does not change retrieval time. Missing/throwing
clocks, cancellation and reentry from both injected clocks are covered.

`Quote::effective_at` is an optional eighth constructor argument; existing
positions retain their meaning. Daily CDN/ECB dates and CBR applicability
populate it instead of inventing publication instants. Future applicability is
rejected for observed, synthetic and LastKnown rates even without an age limit
or with publication skew allowed. Freshness selects publication, then effective,
then retrieval time. Calendar conversion delegates to Time Shield 2.0 while
preserving feed syntax. Fixtures include pre-epoch dates, leap years, offsets,
milliseconds and malformed/signed-year input.

`RateRouter::diagnose_pair()` returns the existing policy report on demand;
ordinary conversion does not build a route-wide failure tree. Currency identifiers
follow the documented ASCII grammar and length bound. Stricter identifiers and
corrected daily timestamp meaning can change caller behavior. Adding a Quote
member changes its layout: rebuild consumers rather than mixing header revisions.
The fifth refresh clock remains UTC; deterministic cadence tests also inject the
new sixth clock. Binary double and accounting rounding limits remain explicit in
the [integration contract](integration.md).

## Native HTTP and lifecycle

Tests use kurlyk v1.1.1, actual libcurl and an ephemeral Python loopback server:

- JSON/XML, chunked body parsed once, ETag/304 metadata retention;
- final HTTP errors, native retries, timeout, malformed/empty/partial feeds,
  streamed overflow and preservation of the previous book on failure;
- Busy, cancel followed by late completion, terminal stop, reentrant parsing and
  clocks, and publication fences;
- client/book/parser/controller lifetimes, completion timestamps, manual
  processing, host deinit and peer EOF after native abort;
- persistent owned/shared native limits, immediate admission counts, timed waits,
  gated outstanding counts and final callbacks before cancellation returns;
- two refreshes through the example's single persistent client, including 304.

Group regressions agree with v1.1.1's continuous outstanding counter; the old
pending-to-active diagnosis is superseded. Buffering before the void streaming
callback and waiting client cancellation remain source-confirmed constraints.
Accepted-body rejection is not a receive-memory ceiling. Worker-callback
cancellation recursion is unsupported here, not a newly reproduced deadlock.
See the [kurlyk audit and separate upstream proposal](kurlyk-limitations.md).

## Sanitizers and live HTTPS

At reviewed HEAD `478e22f`, ASan+UBSan passed 4/4 focused tests in 5.09 s;
TSan passed 4/4 in 4.83 s,
with no findings. Both runs cover Core, full parser fixtures, native HTTP and
manual processing, with leak detection/halt-on-error where applicable.
Instrumentation uses `-O1 -g -DNDEBUG`, frame pointers and sanitizer flags for C
and C++, covering bundled curl/pugixml and selected test executables. System
OpenSSL and installed-consumer subprocess builds are outside instrumentation.
Clean executed paths do not prove general race freedom, arbitrary concurrent
teardown or peak-memory bounds.

The opt-in live executable reports HTTP/refresh status, attempts, effective and
retrieval times, revision, amount and provenance for CDN, CBR and ECB. Numeric
market rates are not asserted. Current valuation rejects future-effective CBR
data; separately labelled feed-time arithmetic is not historical lookup or
permission to use future data for current money.

The Windows live run returned HTTP 200 and Updated for all three feeds, each
at revision 1, with Observed/Normal direct and reciprocal contributors:

| Feed | Quotes | Effective time, Unix ms | Publication time |
| --- | --- | --- | --- |
| CDN USD | 339 | 1795132800000 | Not supplied |
| CBR redistribution | 54 | 1795163400000 | Not supplied |
| ECB | 29 | 1795046400000 | Not supplied |

Configure `RATEWEAVER_BUILD_LIVE_SMOKE=ON` and, where needed,
`RATEWEAVER_LIVE_CA_FILE=/path/to/cacert.pem`. Exit 77 reports endpoint/network
unavailability as SKIP; TLS trust/verification errors fail. Live endpoints are
excluded from mandatory CI.

## Documentation boundary and remaining limits

Public docs now describe generic dependency ownership, installation, host
lifecycle, API and provider limitations. The internal integration plan was
removed from the current tree and preserved in a private local handoff. Deletion
does not erase published Git history. No consumer repository or vendor source
was modified by this pass.

Core and parsers are independently consumable. Native HTTP remains a foundation
for integration evaluation; upstream body-cap and nonwaiting targeted cancellation
work stays separate. There is no production resource-bound guarantee, historical
store, decimal money type or accounting rounding policy.
