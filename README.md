
# Week 11 Day 4: Merchant Transaction Permissions

## 1. Project purpose

The supplied C++ payment gateway has been extended to support merchant-specific transaction permissions. The new business policy is enforced through SQLite while retaining the existing ISO 8583 protocol and gateway behavior.

Only synthetic data is used in this exercise.

## 2. Business rule implementation

The transaction decision function now performs an additional permission check according to the following rules:

- Confirm that the merchant is registered before checking its permissions.
- Restrict the new check to requests with MTI `0100` or `0200`.
- Obtain the merchant reference from DE42.
- Construct the transaction identifier by combining the MTI with the first two characters of DE3.
- Read permissions directly from SQLite.
- Bind query parameters instead of concatenating SQL values.
- Keep merchant-specific permissions outside the application source code.
- Recognize database permission updates while the gateway is running.
- Retain previous validation rules and transaction persistence.
- Return a local decline when the required permission is absent.
- Prevent forwarding if a database failure makes the permission check impossible.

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

Requests that pass all applicable checks continue to the authorizer. Requests declined locally never reach the upstream system. Advice, reversal and network management messages continue to follow their original processing paths.

## 3. Environment setup and compilation

Requirements: Linux, C++17, CMake, Boost, SQLite and Python 3.

```sh
sudo apt-get install cmake g++ libboost-dev libsqlite3-dev python3 sqlite3
```

Omit `sudo` when using a Docker container as root.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j2
ctest --test-dir build --output-on-failure
python3 tools/init_database.py --db payments.sqlite
```

Gateway executable: `./build/gateway`

## 4. Running the integration lab

From the project root, use a separate terminal for each component.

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

Run `python3 tools/lab_peer.py client --help` for additional client arguments.

The lab peer provides synthetic messages rather than a full NIBSS simulation. Assign distinct STAN and RRN values to independent transactions.

Modify permissions externally in the disposable test database only. The gateway must not write permission records.

## 5. Verification and automated tests

Integration tests are provided in:

[tests/test_integration_model.py](tests/test_integration_model.py)

The test harness runs the compiled gateway alongside a synthetic authorizer and a separate SQLite database. It checks response codes, request-response correlation, upstream forwarding, unchanged payloads, permission enforcement, database failure handling and persisted transaction records.

### Test Architecture

```mermaid
flowchart LR
    A[Python Test Client] <-->|TCP / ISO 8583| B[C++ Gateway]
    B <-->|SQL| C[(SQLite)]
    B <-->|TCP / ISO 8583| D[Synthetic Authorizer]
```

### Baseline Execution

Use the original gateway commit from your local Git history as the baseline. Replace `BASELINE_COMMIT` below with its actual commit hash or tag.

Commit your working changes before checking out the baseline.

```sh
git switch --detach BASELINE_COMMIT
cmake -S . -B build_baseline -DCMAKE_BUILD_TYPE=Debug
cmake --build build_baseline -j2
git switch week11-day4-merchant-permissions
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

The permission matrix includes 50 merchant/transaction combinations: 14 permitted and 36 prohibited.

Error scenarios distinguish a missing permission (`58`) from a technical database failure (`96`).

Database checks confirm that permissions are restored, historical records remain intact and foreign key constraints are satisfied.

The inherited scripts `tests/test_gateway_integration.py` and `tests/public/test_persistence.py` belong to earlier exercises and are not the acceptance tests for Day 4.

## 6. Supporting evidence

The `evidence/` directory contains the supporting logs, database results and test summaries.

| Evidence | Baseline | Modified |
| --- | --- | --- |
| Gateway logs | [View](evidence/baseline/gateway.log) | [View](evidence/full/gateway.log) |
| Authorizer logs | [View](evidence/baseline/authorizer.log) | [View](evidence/full/authorizer.log) |
| Detailed test results | [View](evidence/baseline/results.json) | [View](evidence/full/results.json) |
| Database query results | [View](evidence/baseline/database_results.json) | [View](evidence/full/database_results.json) |
| Test summary | [View](evidence/baseline/summary.txt) | [View](evidence/full/summary.txt) |
| Parser unit tests | N/A | [View](evidence/full/ctest.log) |

Gateway logs show processing decisions and local rejections, while authorizer logs show which requests reached the upstream peer. Database results record the permissions before and after testing, stored transactions, statuses and outcome codes. STAN and RRN allow individual transactions to be traced across these sources.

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

## 7. Defect assessment and conclusion

| Classification | Detected Defects |
| --- | ---: |
| Pre-existing defects | 0 |
| Introduced regressions | 0 |
| New functionality defects | 0 |

No defects were observed in the scenarios reported above. Both gateway versions passed the same ten regression checks. The modified version also passed the functional permission, live permission update, technical error and database integrity scenarios. These results support compliance with the business requirements tested.

The test scope does not include performance benchmarks, stress tests, high-concurrency workloads or exhaustive ISO 8583 protocol coverage.

The repository contains source files, build configuration, test scripts and supporting evidence. Generated build files and temporary databases are excluded.
