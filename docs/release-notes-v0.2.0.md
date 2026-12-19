# RateWeaver v0.2.0 release notes

Status: draft PR candidate. Merge and release remain subject to separate
acceptance.

## Added

- Optional `rateweaver::service` CMake component and `<rateweaver/service.hpp>`.
- `RateService` with manual `process()` and optional background `start()`.
- Per-provider `HttpClient` and `KurlykRefresh` ownership with sequential native
  rate limits.
- Immutable graph snapshots, `convert`, `get_rate`, `snapshot` and `is_ready`.
- Provider-result and graph-update callbacks.
- Manual and background examples and loopback service tests.

## Compatibility

The existing core, provider and `KurlykRefresh` APIs remain unchanged. The
service does not own global Kurlyk initialization or teardown. Core-only builds
remain independent of HTTP dependencies.
