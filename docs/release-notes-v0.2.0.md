# RateWeaver v0.2.0 candidate

The [draft pull request](https://github.com/LimiNode/rateweaver-cpp/pull/4)
is open for independent review. This version has no release tag.

## Periodic rates and conversion

Enable `RATEWEAVER_ENABLE_KURLYK`, link `rateweaver::service` and include
`<rateweaver/service.hpp>`. Use an existing [application loop](../examples/rate_service_manual.cpp)
or start a [background worker](../examples/rate_service_background.cpp).
Register providers while idle. Each gets its own persistent client, sequential
native limit and independent [refresh settings](providers.md#rateservice-configuration).

- `process()` returns true for an accepted manual pass. Recursive, overlapping,
  background and post-stop calls return false. `start()` accepts only an idle
  service. `stop()` is terminal. A handler can request stop, then the owner
  waits for completion by calling `stop()` outside the handler.
- `snapshot()` retains one immutable graph with its own `revision()`.
  `is_ready()` indicates a nonempty graph. Check `convert()` or `get_rate()`
  for each requested pair. Errors and validated 304s preserve prior quotes.
- Provider results precede a single graph notification for each updating
  pass. Handlers run on the processing thread. Each exception is contained
  independently. See the [API and shutdown contract](integration.md#rateservice-facade).

## Compatibility

The C++17 core, provider and `KurlykRefresh` APIs are unchanged from v0.1.1.
The bundled parsers now reject [malformed response bodies](providers.md#accepted-data-publication-and-freshness)
that previously allowed a prefix to publish rates. This includes raw NUL
bytes in JSON, zero code units in XML and truncated UTF-16 or UTF-32 units.
ECB also rejects invalid numeric character references before expansion.
The service retains the previous graph and ETag even with `accept_partial` enabled.
Only the Kurlyk pin advances to 1.2.1. Full external 1.2.0 remains supported.
The bundled HTTP headers have their own include root so they cannot replace
the full client's generated WebSocket bridge. Upgrade an older bundled SDK
in a [clean prefix](integration.md#installed-http-client).
The aggregation header accepts a pre-existing Windows `max` macro.
For [shared hosts](integration.md#one-client-for-several-libraries), select the
full client before importing either consumer.

Core remains independent of HTTP, JSON and XML.
The service imports the HTTP component and can use custom parsers without
JSON or XML. The application owns the global Kurlyk runtime. Initialize it
before provider registration and destroy the service before global shutdown.
