# RateWeaver v0.1.1 release candidate notes

This document describes the open candidate after the v0.1.0 release. It does
not announce a tag or GitHub Release.

## Kurlyk v1.2.0 migration

- Updates the pinned Kurlyk submodule to v1.2.0.
- Uses Kurlyk request IDs for nonblocking, addressable cancellation.
- Keeps cancellation scoped to one refresh request. Other requests sharing a
  client continue.
- Adds `RefreshOptions::max_receive_memory_bytes` and reports
  `ReceiveMemoryLimitExceeded` as a terminal result.
- Preserves the existing decoded body limit, retry, ETag/304 and host-thread
  publication contracts.
- Keeps the application-owned shared receive budget outside RateWeaver.

## API and architecture review

- Keeps named `QuoteGraph` borrowing explicit.
- Retains rvalue graphs in `RateRouter`, including copies of the router.
- Makes public leaf headers independently compilable with canonical includes.
- Compiles component header probes against only their own optional dependencies.
- Documents native ownership, cancellation, receive budgets, time domains and
  TLS deployment.

## Tests

The candidate qualification covers MinGW PREBUILT and SOURCE, MinGW Debug,
MSVC Release, Linux SOURCE, installed relocated consumers, full Kurlyk host
integration and loopback HTTP. See [validation](validation.md) and
[architecture review](architecture-review.md).

Allocation-fault injection, separate memory-safety research and repeated
sanitizer qualification are outside the agreed scope. They do not block
acceptance of this candidate.
