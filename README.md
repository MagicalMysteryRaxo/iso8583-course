# Week 10, Day 4: Transaction Persistence

## Overview

Extension of the Day 3 ISO 8583 TCP gateway to support transaction persistence using SQLite.

The gateway records financial requests as PENDING and updates the corresponding records when responses are received. Transactions are correlated using STAN, RRN, transaction date and operation type.

The gateway remains a transparent proxy and does not modify or generate ISO 8583 messages.

## Requirements

- C++17
- CMake
- SQLite3 development libraries
- Python 3
- Linux or WSL

Install SQLite dependencies if needed:

```bash
sudo apt install sqlite3 libsqlite3-dev
```

## Build

```bash
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build -j2
```

## Database initialization

Create an empty database:

```bash
python3 tools/init_database.py --db build/transactions.sqlite --reset
```

The `--reset` option removes existing records. Omit it to preserve existing data.

## Run the gateway

```bash
ISO8583_DB_PATH=build/transactions.sqlite ./build/gateway 127.0.0.1:8500 127.0.0.1:8501
```

An upstream authorizer must be listening on port 8501 for request/response exchanges.

## Testing

```bash
ctest --test-dir build --output-on-failure
python3 tests/test_gateway_integration.py --gateway ./build/gateway
python3 tests/public/test_persistence.py --gateway ./build/gateway
python3 tests/public/test_additional.py --gateway ./build/gateway
```

## Test results

- Parser: 1/1 passed
- Gateway integration: 3/3 passed
- Public persistence scenarios: 6/6 passed
- Additional persistence scenarios: 5/5 passed

## Written assignment

The SQL and relational database questions are included in `sql_theory_answers.md`.