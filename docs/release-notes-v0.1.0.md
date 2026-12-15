# RateWeaver v0.1.0 release notes

Status: prepared for owner approval; no tag or GitHub release has been published.
Prepared: 2026-12-15. Qualified functional revision:
`e0ad27f87cbe67ecf954994ea0382a0cb5327bad` in
[PR #1](https://github.com/LimiNode/rateweaver-cpp/pull/1).

## First consumer-ready foundation

- Portable C++17 header-only Core, atomic source snapshots, immutable reciprocal
  quote graphs, aggregation, quote policy and bounded conversion routing.
- Attributed conversion results retain source, direction, origin, usage and
  publication/effective/retrieval times. Unavailable or rejected conversions
  have no converted amount; zero and negative finite inputs remain valid.
- Explicit freshness, future-time, quorum/outlier, synthetic and LastKnown
  policies. Daily feed dates describe applicability rather than an invented
  publication instant. Direct-pair diagnostics reuse the existing policy report.
- Optional CDN/CBR JSON and ECB XML providers, plus native asynchronous
  `KurlykRefresh`: persistent configured clients, monotonic cadence, ETag/304,
  host-thread publication and cancellation/stop publication fences.
- Standalone, embedded and relocatable installed CMake packages. A supplied
  host CURL/kurlyk/Time Shield target retains dependency and lifecycle ownership.
- Qualified common MinGW curl 8.24.0 / LibreSSL 4.4.1 binary and upstream SOURCE
  release pin. Explicit runtime-DLL deployment and deterministic native HTTPS
  tests cover trusted/untrusted CA, hostname and CA-file failures.

## Requirements and installation

CMake 3.21+ and C++17 are required. Core depends on Time Shield 2.0 and platform
threads; optional parsers and native refresh add their own dependencies. Exact
source, binary and full-client test pins are recorded in the
[dependency registry](dependencies.md). Do not initialize submodules with
`--remote` or replace a pin with an arbitrary newer checkout.

Supported qualification profiles are MinGW x64 PREBUILT/SOURCE and MSVC/Linux
SOURCE, in Debug and Release. Build commands, installed components and explicit
options are in the [README](../README.md) and [integration guide](integration.md).
Updating RateWeaver's fallback does not replace a CURL target already supplied
by an embedding application; its owner must qualify and update that host pin.

## Qualification evidence

At the functional revision above, both GitHub Actions runs completed all
12 jobs successfully: [push](https://github.com/LimiNode/rateweaver-cpp/actions/runs/49285220083)
and [PR](https://github.com/LimiNode/rateweaver-cpp/actions/runs/49285228699).
The jobs exercise actual builds/tests, individual public headers, multiple
translation units, genuine full kurlyk integration, HTTP/HTTPS lifecycle,
embedded targets and independently relocated installed consumers.

The coordinated [kurlyk PR #57](https://github.com/LimiNode/kurlyk/pull/57)
passed [10/10 CI jobs](https://github.com/LimiNode/kurlyk/actions/runs/49282089073)
at `81a31a9a83099917ca7adbf06f96bb6a8626eb7f`, including 15/15 MinGW integration
tests. Two local cancellation-test failures also reproduced with the previous
curl binary; that investigation is tracked in [issue #58](https://github.com/LimiNode/kurlyk/issues/58)
and is separate from the qualified curl update.
See [validation](validation.md) for precise evidence and reproducibility scope.

## Operational boundaries

Daily reference rates are valuation inputs, not executable broker prices or a
historical-rate service. The host chooses valuation time, freshness/unavailable
policy and financial rounding; binary `double` is not decimal accounting money.
Rebuild consumers against a coherent header/dependency set: the appended
`Quote::effective_at` member changes layout even though existing constructor
argument positions retain their meaning. No stable binary ABI is promised.

The host owns one native network runtime, persistent clients, scheduling,
trusted CA bundle and final DLL/compiler-runtime deployment. Configure
`HttpClient::set_ca_file()` explicitly when using a managed CA bundle. The
binary package does not include that bundle or configure application trust.

The pinned kurlyk v1.1.1 buffers responses and its native cancellation barrier
may wait. RateWeaver's accepted-body limit is not a hard retained-memory cap.
Current upstream kurlyk already has `max_response_body_bytes`; strengthening
memory bounds and adding nonblocking targeted cancellation remain separate
upstream work. See the [version-specific audit](kurlyk-limitations.md).

## Owner publication step

Merge/release approval remains with the repository owner. After selecting the
final release commit, verify its relationship to the qualified functional
revision, merge through the repository workflow and publish `v0.1.0` only after
explicit approval. These notes prepare that decision; they do not publish it.
