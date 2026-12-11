
# Week 11 Day 4 — Gateway Lab

## 1. Overview

This project extends the supplied Week 10 C++ gateway with
a data-driven merchant permission policy.

The implementation validates merchant transaction permissions
using SQLite without modifying the ISO 8583 protocol or
changing existing gateway functionality.

All data used in this lab is synthetic.

## 2. Implementation

The existing transaction decision function was extended
to enforce the following business requirements:

- Validate merchant registration before transaction permissions.
- Apply permission validation only to MTI `0100` and `0200`.
- Identify the merchant using DE42.
- Identify the transaction type using MTI + DE3 first two characters.
- Use SQLite as the source of truth.
- Use parameterized SQL queries.
- Avoid hardcoded merchant permissions in the gateway.
- Apply permission changes without restarting the gateway.
- Preserve existing validation and persistence behavior.
- Reject transactions locally when permission is denied.
- Fail closed when a database error occurs.

### Transaction Types

| Transaction Type | Description |
| --- | --- |
| 020000 | Purchase |
| 02004F | Purchase with additional data |
| 020020 | Refund |
| 010060 | Preauthorization |
| 010031 | Balance inquiry |

### Permission Query

```sql
SELECT 1
FROM merchant_permissions
WHERE merchant_ref = :merchant
AND transaction_type = :t_type
LIMIT 1;
```

### Response Codes

| DE39 | Description |
| --- | --- |
| 00 | Approved by authorizer |
| 03 | Merchant not registered |
| 14 | Invalid card number |
| 30 | Format error |
| 58 | Transaction not permitted |
| 61 | Amount limit exceeded |
| 96 | Technical error |

Allowed transactions are forwarded to the authorizer.
Locally rejected transactions are not forwarded.

Advice, reversal, and network management messages
retain their existing processing behavior.

## 3. Build and Dependencies

Requirements: Linux, C++17, CMake, Boost, SQLite and Python 3.

```sh
sudo apt-get install cmake g++ libboost-dev libsqlite3-dev python3 sqlite3
```

When running as root inside Docker, `sudo` is not required.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j2
ctest --test-dir build --output-on-failure
python3 tools/init_database.py --db payments.sqlite
```

Gateway executable: `./build/gateway`

## 4. Manual Integration Environment

Open three terminals in the project directory.

### Terminal 1 — Authorizer

```sh
python3 tools/lab_peer.py authorizer --port 8501
```

### Terminal 2 — Gateway

```sh
ISO8583_DB_PATH="$PWD/payments.sqlite" ./build/gateway 127.0.0.1:8500 127.0.0.1:8501
```

### Terminal 3 — Client

```sh
python3 tools/lab_peer.py client --mti 0200 --de3 000000 --merchant MERCHANT0000001
```

Use `python3 tools/lab_peer.py client --help` to view
the available options.

The synthetic peer is not a complete NIBSS simulator.
Use unique STAN and RRN values for independent requests.

Permission changes must only be performed in the
disposable lab database, not through the gateway.

## 5. Automated Testing

The automated integration test suite is located at:

[tests/test_integration_model.py](tests/test_integration_model.py)

The suite starts the real gateway, a synthetic authorizer,
and an isolated SQLite database.

It validates response codes, message correlation, transaction
forwarding, payload preservation, merchant permissions,
database errors, and transaction persistence.

### Test Architecture

```mermaid
flowchart LR
    A[Python Test Client] <-->|TCP / ISO 8583| B[C++ Gateway]
    B <-->|SQL| C[(SQLite)]
    B <-->|TCP / ISO 8583| D[Synthetic Authorizer]
```

### Baseline Execution

The original gateway corresponds to commit `f8f5e04`.

Ensure current changes are committed before switching commits.

```sh
git switch --detach f8f5e04
cmake -S . -B build_baseline -DCMAKE_BUILD_TYPE=Debug
cmake --build build_baseline -j2
git switch w11_dy04
```

```sh
python3 tests/test_integration_model.py \
    --gateway ./build_baseline/gateway \
    --mode baseline
```

### Modified Gateway Execution

```sh
python3 tests/test_integration_model.py \
    --gateway ./build/gateway \
    --mode full
```

### Test Results

| Test Group | Passed | Failed |
| --- | ---: | ---: |
| Baseline Regression | 10/10 | 0 |
| Modified Regression | 10/10 | 0 |
| Functional Permissions | 10/10 | 0 |
| Dynamic Permissions | 5/5 | 0 |
| Technical Errors | 5/5 | 0 |
| Permission Matrix | 50/50 | 0 |
| Historical Persistence | 2/2 | 0 |
| Database Integrity | 1/1 | 0 |
| **Total Executions** | **93/93** | **0** |

**Pass rate: 100%**

- Original gateway: 10/10 PASS.
- Modified gateway: 83/83 PASS.
- Parser unit tests (CTest): PASS, reported separately.
- Detected regressions: 0.

The complete permission matrix covers 14 allowed and
36 denied merchant and transaction type combinations.

Technical error tests verify the difference between
business declines (`58`) and database failures (`96`).

Database integrity tests verify permission restoration,
historical record preservation, and foreign key integrity.

The inherited `tests/test_gateway_integration.py` and
`tests/public/test_persistence.py` are historical exercises,
not the acceptance suite for this assignment.

## 6. Technical Evidence

All technical evidence is stored in the `evidence/`
directory of this repository.

| Evidence | Baseline | Modified |
| --- | --- | --- |
| Gateway logs | [View](evidence/baseline/gateway.log) | [View](evidence/full/gateway.log) |
| Authorizer logs | [View](evidence/baseline/authorizer.log) | [View](evidence/full/authorizer.log) |
| Detailed test results | [View](evidence/baseline/results.json) | [View](evidence/full/results.json) |
| Database query results | [View](evidence/baseline/database_results.json) | [View](evidence/full/database_results.json) |
| Test summary | [View](evidence/baseline/summary.txt) | [View](evidence/full/summary.txt) |
| Parser unit tests | N/A | [View](evidence/full/ctest.log) |

Gateway logs provide evidence of transaction processing
and local declines.

Authorizer logs identify transactions that were forwarded.

Database results include initial and final permissions,
persisted transactions, status, and outcome codes.

STAN and RRN values provide traceability between test
results, authorizer logs, and database records.

### Database Evidence Queries

```sql
SELECT merchant_ref, transaction_type
FROM merchant_permissions
ORDER BY merchant_ref, transaction_type;

SELECT stan, rrn, merchant_ref, operation, status, outcome_code
FROM transactions;

PRAGMA integrity_check;
PRAGMA foreign_key_check;
```

### Log Inspection

```sh
# Business declines
awk '/code=58/' evidence/full/gateway.log

# Technical errors
awk '/code=96/' evidence/full/gateway.log
```

## 7. Defect Report and Conclusion

| Classification | Detected Defects |
| --- | ---: |
| Pre-existing defects | 0 |
| Introduced regressions | 0 |
| New functionality defects | 0 |

No defects or regressions were identified within the
executed test scenarios.

The original and modified gateway passed the same
10 regression tests.

The new merchant permission policy passed all functional,
dynamic permission, technical error, and database
integrity tests.

The implementation satisfies the business requirements
covered by the executed tests.

Performance, stress testing, high-concurrency processing,
and complete ISO 8583 protocol coverage remain outside
the scope of this test suite.

Build artifacts and temporary databases are excluded
from the repository. Source code, build configuration,
test scripts, logs, and technical evidence are included.
