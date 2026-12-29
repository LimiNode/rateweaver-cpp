# Kurlyk v1.2.1 integration contract

The bundled HTTP component pins [Kurlyk v1.2.1](https://github.com/LimiNode/kurlyk/releases/tag/v1.2.1)
at `8998ca6f167f7bfc6e34742149cbeafc2900eb7c`. Full external Kurlyk v1.2.0 remains supported.
This page describes the [RateWeaver adapter](../include/rateweaver/runtime.hpp).
The [previous audit](https://github.com/LimiNode/rateweaver-cpp/blob/v0.1.0/docs/kurlyk-limitations.md)
documents v1.1.1 for users of RateWeaver v0.1.0.

## Request ownership and cancellation

One `KurlykRefresh` drives one provider through a dedicated, host-owned
`HttpClient`. The client keeps its headers, TLS settings, timeouts, retry
policy, group and rate-limit handles. Construction configures the provider URL,
streaming, status 304 and the limits described below. These are persistent
client defaults. Configure a separate client for a different source.

For a dedicated provider client, configure serialization on the client owner
before constructing `KurlykRefresh`:

```cpp
client.set_max_in_flight(0);
client.set_rate_limit(0, 1000, kurlyk::RateLimitType::RL_GENERAL, true);
```

The zero request count disables the frequency quota while `sequential == true`
keeps one request active at a time, including its retries. A request submitted
while the previous final callback is returning is accepted into Kurlyk's
pending queue and starts after the sequential token is released. RateWeaver
does not override a host-owned client's limits in its constructor.

`max_in_flight` has a different purpose. It rejects a submission when the
client admission cap is reached. Keep it disabled for this serialization
pattern. `KurlykRefresh::current` still prevents overlapping logical refresh
operations for one adapter.

`start()` uses the callback overload of
[`HttpClient::request_with_id`](https://github.com/LimiNode/kurlyk/blob/v1.2.1/include/kurlyk/http/HttpClient.hpp).
A zero ID means refusal with no callback. The adapter exposes that failure
through `poll()` as `NetworkError` with a diagnostic. The native API does
not supply a more specific reason through this overload.

`cancel()` prevents the current operation from publishing. `stop()` also
prevents subsequent starts. Both request native cancellation through
[`try_cancel_request_by_id`](https://github.com/LimiNode/kurlyk/blob/v1.2.1/include/kurlyk/http/utils.hpp)
outside the adapter mutex. The destructor calls `stop()`. The adapter never
cancels the client's entire group.

| When cancellation arrives | What happens |
| --- | --- |
| During the host start clock | The call returns `Cancelled` or `Stopped` without submitting a request. |
| During submission | The operation records cancellation. As soon as an active request ID becomes available, the submitting thread registers the cancellation. |
| During transfer | Kurlyk processes the request asynchronously. Continue pumping the processor in manual mode. |
| After completion, before polling | The terminal result is consumed without calling the parser. |
| While parsing | A second check under the state mutex prevents publication if cancellation wins. |
| After publication | The completed batch stays published. |

Cancellation registration is best effort. Completion can win the race or
shutdown can prevent registration. The publication check remains effective
even if registration fails. `cancel()` returning does not establish that the
connection has closed or that callbacks have drained.

Keep calling `poll()` until it consumes the terminal result. With the worker
running, a host that needs to wait for all client callbacks may call
`client.wait_requests_for(...)` on the owning thread. In manual mode use
`kurlyk::process()` to make progress. Keep injected clock captures alive
through that boundary. Client destruction can wait. Avoid waiting on the
processor from a callback that must return for it to make progress.

## Three independent limits

| Limit | Owner and default | What it covers | Terminal failure |
| --- | --- | --- | --- |
| `RefreshOptions::max_body_bytes` | Refresh, 1 MiB | Decoded body bytes per attempt, checked before append | `ResponseTooLarge` |
| `RefreshOptions::max_receive_memory_bytes` | Optional refresh override, zero preserves the client's setting | Native staging for one attempt, including headers and delivery allowance | `ReceiveMemoryLimitExceeded` |
| `kurlyk::set_max_total_receive_memory_bytes` | Application, disabled in Kurlyk by default | Combined staging across active HTTP attempts sharing the engine | `ReceiveMemoryLimitExceeded` |

The refresh constructor calls `set_max_response_body_bytes`. Put the desired
body limit in `RefreshOptions`, including when the client previously used
a smaller value. Zero makes `start()` return `InvalidOptions`. A nonzero
receive override calls `set_max_receive_memory_bytes`. RateWeaver never
sets the shared budget. Applications can configure it before starting
requests and should check the setter's return value.

An HTTP 200 response may still carry a terminal receive error. The adapter
preserves `native_error`, HTTP status and attempt count. Neither a rejected
prefix nor an empty error payload reaches the parser. Kurlyk does not retry
either refusal. The terminal poll clears the busy state. A group cancellation
and a second drain poll are unnecessary.

Staging charges include block metadata, body and retained header bytes,
and allowance for delivery. Fragmentation and headers can exhaust a budget
even when the body fits. Charges are released before terminal delivery.
Retained responses, parser allocations, application snapshots, libcurl, TLS,
socket buffers and process RSS lie outside this accounting. See the upstream
[receive budget specification](https://github.com/LimiNode/kurlyk/blob/v1.2.1/docs/http-receive-memory.md)
and [fragmentation follow-up](https://github.com/LimiNode/kurlyk/issues/63).

## Retry, publication and verification

Streaming remains enabled to retain Kurlyk's retry semantics after a body
chunk has been emitted. The adapter ignores intermediate callbacks and uses
only the terminal response. The completion clock runs on the processor.
The host parses and publishes from `poll()`. A successful replacement updates
the ETag. Failed attempts, cancellation and an expected 304 preserve the
previous quote data and timestamps.

The [loopback tests](../tests/kurlyk_http_tests.cpp) exercise request-ID
isolation, cancellation before manual processing, active peer disconnect,
admission refusal, shared budgets, exact body boundaries and preservation of
the previous book. See [validation](validation.md) for executed configurations.
