# Dependency registry and build ownership

Source dependencies are Git submodules pinned to published releases. Initialize
only those required by the chosen features at the recorded superproject commit.
Use the recorded gitlinks. Avoid `--remote` when reproducing this build.
The HTTP-only library does not require kurlyk's WebSocket dependencies. Native
validation additionally initializes its pinned Asio and Simple-WebSocket-Server
submodules to exercise a genuine full-client host; other nested submodules are
not required. Windows native tests provision the pinned OpenSSL package during
configure, not during CTest.

| Submodule | Release | Exact commit | Used by |
| --- | --- | --- | --- |
| `external/time-shield-cpp` | v2.0.0 | `d5f1203f24341e4146af35d5bb36e762056d181f` | Required Core types, UTC/monotonic clocks, calendar conversion |
| `external/kurlyk` | v1.2.1 | `8998ca6f167f7bfc6e34742149cbeafc2900eb7c` | Optional native async refresh and RateService |
| `external/json` | v3.12.0 | `55f93686c01528224f448c19128836e7df245f72` | Optional CDN/CBR JSON parsers |
| `external/pugixml` | v1.16 | `c8033ce9d039e7f9d134877c363397b3cfe20816` | Optional ECB XML parser |
| `external/curl` | curl-8_24_0 | `e84766b621302deca6061aa5687a24e73bfaabbe` | Optional `SOURCE` libcurl build; not needed for MinGW `PREBUILT` |

The pinned curl release tag's source header reports `8.24.0-DEV`. Validation
records that observed version string alongside the exact gitlink; it does not
substitute a different revision to alter the display string.

Time Shield 1.x is not supported. Core uses canonical v2 domain headers and
links `time_shield::time_shield` transitively. Installed Core consumers discover
`TimeShield >= 2.0` unless the host already supplies that target. No header-path
probing or alternate clock/calendar implementation chooses a different major.

The only gitlink change for v0.2.0 is Kurlyk 1.2.0 to 1.2.1. The v0.1.1 release
updated only the Kurlyk gitlink from the v0.1.0 release.
The [original acquisition check](validation.md#clean-dependency-acquisition)
records the previous graph. The [current qualification](validation.md)
covers the new Kurlyk client with the same curl, TLS and parser dependencies.

## Bundled standalone

`RATEWEAVER_DEPENDENCY_MODE=BUNDLED` is the standalone default. Required enabled
dependencies are configured from the checked-out submodules. Existing compatible
targets take precedence even in this mode. Configure all provider examples and
offline tests with:

```sh
git submodule update --init external/time-shield-cpp external/kurlyk external/json external/pugixml
git -C external/kurlyk submodule update --init --depth 1 -- external/asio external/Simple-WebSocket-Server
cmake -S . -B build-mingw -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DRATEWEAVER_DEPENDENCY_MODE=BUNDLED -DRATEWEAVER_CURL_MODE=PREBUILT -DRATEWEAVER_BUILD_EXAMPLES=ON -DRATEWEAVER_BUILD_PROVIDERS=ON -DRATEWEAVER_ENABLE_ECB=ON -DRATEWEAVER_ENABLE_KURLYK=ON
cmake --build build-mingw
ctest --test-dir build-mingw -C Release --output-on-failure
```

### CURL resolution modes

An existing `CURL::libcurl` always takes precedence in every mode, including
`PREBUILT` and `SOURCE`. RateWeaver then neither downloads nor configures curl.
Without that host target, `RATEWEAVER_CURL_MODE` selects:

| Mode | Windows MinGW x64 | MSVC and Linux |
| --- | --- | --- |
| `AUTO` | Installed package, then pinned shared binary | Installed package, then pinned source build |
| `SYSTEM` | Installed package only; error if absent | Installed package only; error if absent |
| `PREBUILT` | Pinned shared binary; skips system discovery | Clear unsupported-platform error |
| `SOURCE` | Explicit pinned static build with Schannel | Explicit pinned source build; Schannel on MSVC, system OpenSSL on Linux |

The source build requires initialized `external/curl`; MinGW `PREBUILT` and
its `AUTO` binary fallback do not. Other unsupported prebuilt architectures
also fail configuration. `BUNDLED` is a deprecated alias for curl mode `SOURCE`,
not a synonym for the independently named dependency mode `BUNDLED`.
Windows automatic discovery requires curl 8.11.0 or newer in both standalone
and installed HTTP packages. Other platforms retain the system version policy.
An existing host target bypasses discovery/version requirements in both paths. MSVC never receives the
MinGW `.dll.a` fallback. Python 3 is needed only for local integration tests.

### Pinned MinGW binary

The shared ecosystem snapshot is
[`LimiNode/curl-8.24.0_1-win64-mingw`](https://github.com/LimiNode/curl-8.24.0_1-win64-mingw)
at `6b3207decfb4a7b04b086ab47eb186e6784edf0c`. It preserves all 367 files of
the official archive byte for byte, plus qualification evidence. RateWeaver
uses its `include/curl/`, `lib/libcurl.dll.a` and `bin/libcurl-x64.dll`.
The Kurlyk v1.2.1 full-client test reuses the same host curl target.
An offline configure can provide `FETCHCONTENT_SOURCE_DIR_RW_CURL`.

Official archive:
[`curl-8.24.0_1-win64-mingw.zip`](https://curl.se/windows/dl-8.24.0_1/curl-8.24.0_1-win64-mingw.zip).
SHA256 `12ebcfb9d525207a0857bebbaa06e7d5864cce0c862ea8b26aaa58ee70698d4a`
matches upstream `hashes.txt`; all 123 upstream `BUILD-HASHES.txt` entries also
match. DLL SHA256:
`c4eb7c87fa30fe72a46bebf14a82a4407b1a3794a4cdb6b687c876ef5f9fbeeb`.
GnuPG validates the detached signature against upstream-published key
`EBA078940BD50EFA4E5375F2E4B104AE5C1DC392`; independent signer identity and
web-of-trust certification were not established (`TRUST_UNDEFINED`).

DLL and import objects are x86-64; the runtime reports `LibreSSL/4.4.1`.
The DLL imports Windows system/UCRT libraries, without separate libssl,
libcrypto, libstdc++ or libgcc DLLs. A linked MinGW GCC 15.2 consumer verifies
adjacent DLL loading and explicit-CA HTTPS with a restricted system-only PATH.
This does not qualify arbitrary cross-CRT object exchange, MSVC use of the
MinGW archive, obsolete Windows, or unrelated host libraries.

Installed dependencies preserve COPYING, upstream dependency licenses under
`dep/`, manifest, hashes and qualification evidence. The snapshot contains no
CA bundle; applications explicitly own trust configuration. See
[deployment and trust](integration.md#shared-curl-deployment-and-tls-trust).

### Curl version and security limit

As checked on 2026-12-14,
[upstream reports no published curl vulnerabilities for 8.24.0](https://curl.se/docs/vuln-8.24.0.html).
This is a dated upstream statement, not proof of absence of defects or an
exhaustive independent advisory audit of every bundled third-party component.
The [bounded component advisory pass](curl-qualification.md) records exact
packaged versions, checked upstream sources and known fixed affected ranges.
Monitor future curl and transitive-component advisories before deployment.
The [snapshot qualification](https://github.com/LimiNode/curl-8.24.0_1-win64-mingw/blob/6b3207decfb4a7b04b086ab47eb186e6784edf0c/qualification/README.md)
retains provenance, exact component metadata, license ownership, runtime checks
and verification limits. SOURCE uses the upstream release commit recorded above;
its Windows TLS backend remains Schannel, while Linux uses system OpenSSL.

The standalone dependency shim is explicitly named
`RateWeaverKurlykHttp::client`: native kurlyk headers plus CURL/Threads and
HTTP-only compile definitions (`HTTP=1`, WebSocket/auth/OAuth=0, auto-init=0).
It is not an imitation upstream `kurlyk::kurlyk` target. Upstream kurlyk's full
CMake configuration also configures OpenSSL, Asio and Simple-WebSocket-Server
even when only HTTP is needed. The separate shim avoids acquiring those unused
features; its package can be installed for independent HTTP-only consumers.

## Embedded shared dependencies

`RATEWEAVER_DEPENDENCY_MODE=EXISTING` is the embedded default. Provide compatible
targets before `add_subdirectory`, or installed packages through
`CMAKE_PREFIX_PATH`. RateWeaver neither adds duplicate dependencies nor changes
global native feature/startup macros:

```cmake
# The host has configured Time Shield and its chosen optional dependencies.
set(RATEWEAVER_DEPENDENCY_MODE EXISTING CACHE STRING "" FORCE)
set(RATEWEAVER_BUILD_PROVIDERS ON CACHE BOOL "" FORCE)
set(RATEWEAVER_ENABLE_KURLYK ON CACHE BOOL "" FORCE)
add_subdirectory(external/rateweaver-cpp)
target_link_libraries(my_application PRIVATE rateweaver::providers rateweaver::kurlyk)
```

Accepted existing targets are `time_shield::time_shield`,
`nlohmann_json::nlohmann_json`, `pugixml::pugixml` and native `kurlyk::kurlyk`
(or its upstream build target `kurlyk`). A host's full kurlyk target retains
its OpenSSL/CURL, standalone-Asio or Boost.Asio, Simple-WebSocket-Server and
authentication feature ownership. RateWeaver does not configure a second
runtime. Hosts must ensure a single compatible dependency/version/macro graph;
an existing target name alone cannot validate every ABI/feature combination.

## Installed consumers

Use `find_package(rateweaver CONFIG REQUIRED)` for Core. Select components
`providers`, `ecb`, `kurlyk` and `service` as needed. Requesting `service`
also imports `rateweaver::kurlyk`. Add `providers` or `ecb` only for the
corresponding parsers. The consumer discovers dependencies in their own
prefixes. RateWeaver exports no absolute source include directory.
The bundled `RateWeaverKurlykHttp` version comes from Kurlyk's own CMake
project declaration. Its headers live under `include/rateweaver-kurlyk-http`
and only its client target adds that include root. See the [migration
instructions](integration.md#installed-http-client) before reusing a prefix.

The optional HTTP component accepts an existing native kurlyk target/package or
the separately named `RateWeaverKurlykHttp` package. Both package searches
require version 1.2.0 or a compatible later version. When the application
provides an existing target, it must expose Kurlyk 1.2.0 request IDs,
asynchronous cancellation and receive limits. Installing the complete
bundled build also installs its enabled dependencies; the `RateWeaver` install
component isolates the library so dependencies can occupy separate prefixes.

See [validation](validation.md) for bundled, existing-target and relocated
cross-prefix consumer checks, and the [Kurlyk v1.2.1 contract](kurlyk-limitations.md)
for native cancellation and receive budgets.

Native consumer validation additionally uses kurlyk's own gitlinks for Asio
`03cf5f86a780dd102f1cdd3a59d1244d12143e46` and Simple-WebSocket-Server
`de7cb7c39edd6b4178adcc3f5f17d219720b3cdb`. Windows full-client tests use
[`openssl-win64-v3.5.8`](https://github.com/LimiNode/openssl-win64-v3.5.8)
at `d7528b3ade4da0ab445c8bdb34b65907595d27f5` for WebSocket/OAuth, independently
of libcurl's internally linked LibreSSL (PREBUILT) or Schannel (SOURCE).
`FETCHCONTENT_SOURCE_DIR_RW_SSL` can provide an offline copy. These are test
prerequisites, not new dependencies of RateWeaver's HTTP-only library.
