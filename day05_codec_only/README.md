# Week 10, Day 5: Local Policy Enforcement

## Project Overview

This project extends an ISO 8583 payment gateway with local transaction policy enforcement, SQLite persistence, timeout handling and latency measurement.

The gateway evaluates financial requests before forwarding them to the upstream authorizer. Allowed requests are forwarded unchanged, while rejected requests receive a locally generated ISO 8583 response without sending any request bytes upstream.

## Policy Rules

The gateway evaluates the following rules in order:

| Rule | Condition | Response Code |
|---|---|---|
| Amount | Amount must be below 1,000,000 minor units | 61 |
| PAN | PAN must pass length, digit and Luhn validation | 14 |
| Merchant | Merchant must exist in the authorized merchants table | 03 |

The first failing rule determines the response code. Missing required policy fields are handled with response code 30 when a reliable response can be composed.

## Implemented Features

- ISO 8583 parsing and composition.
- Complete TCP frame processing.
- Local policy enforcement.
- Local decline response generation.
- SQLite transaction persistence.
- Atomic local decline persistence.
- Client write queues and backpressure.
- Configurable database and network timeouts.
- Monotonic latency measurement.
- Malformed message handling.
- Client session isolation.
- Sanitized logging without sensitive cardholder data.

## Technologies

- C++17
- Boost.Asio
- SQLite
- CMake
- Python 3

## Build Instructions

```bash
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build -j2
```

## Configuration

| Environment Variable | Purpose | Default |
|---|---|---|
| ISO8583_DB_PATH | SQLite database location | Configured database path |
| ISO8583_DB_TIMEOUT_MS | Database busy timeout | 400 ms |
| ISO8583_UPSTREAM_TIMEOUT_MS | Upstream timeout | 3000 ms |
| ISO8583_CLIENT_WRITE_TIMEOUT_MS | Client write timeout | 3000 ms |

## Testing

### Policy Unit Tests

```bash
./build/test_policy
```

### Original Test Suite

```bash
ctest --test-dir build --output-on-failure
```

### Day 5 Public Acceptance Tests

```bash
python3 ../public_tests/test_day05_gateway.py --gateway "$(pwd)/build/gateway"
```

### Additional Failure-Handling Tests

```bash
python3 ../public_tests/test_day05_extra.py --gateway "$(pwd)/build/gateway"
```

## Test Results

| Test Suite | Result |
|---|---|
| Policy unit tests | All passed |
| Day 5 public acceptance tests | 8/8 passed |
| Additional failure-handling tests | 4/4 passed |
| Original CTest suite | 14/16 passed |

The additional tests verify malformed frames, upstream timeouts, client isolation, SQL lookup failures and locked database handling.

## Known Limitations

Two legacy tests fail:

- proxy_tcp_integration
- persistence_network

These tests expect malformed heartbeat messages to be forwarded unchanged. Day 5 requires malformed ISO 8583 requests to be rejected instead.

The original tests have been preserved without modification.

Reserved grading tests, exhaustive latency verification and production-level load testing have not been performed.

## Written Questions

The answers to the five theory questions are available in `theory_answers.md`.
