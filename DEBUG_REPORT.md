# Week 11, Day 1: Debugging Report

## 1. Defect reproduction

The gateway correctly returned local decline responses to the client. However, the corresponding transactions remained PENDING in the SQLite database, with no outcome code.

I compiled the project in Debug mode using:

```bash
cmake -S gateway -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j2
```

I reproduced the defect using:

```bash
python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario local
```

Initial results:

| STAN | Expected status | Expected code | Actual status | Actual code |
|---|---|---|---|---|
| 005001 | DECLINED | 61 | PENDING | NULL |
| 005002 | DECLINED | 14 | PENDING | NULL |
| 005003 | DECLINED | 03 | PENDING | NULL |

The normal authorization scenario and the CTest suite passed before the correction.

![Failed test](images/01-fail.png)

## 2. GDB investigation

My initial hypothesis was that the database update was either not being executed or was receiving incorrect arguments.

I started the gateway under GDB and created a separate SQLite database for the investigation.

I used the following GDB commands:

| Command | Purpose |
|---|---|
| `info functions record` | Locate the transaction persistence function. |
| `info functions decline` | Locate the local decline function. |
| `break session.cpp:55` | Pause execution inside record_transaction(). |
| `break session.cpp:266` | Pause execution inside make_decline(). |
| `print code` | Verify the decline response code. |
| `backtrace` | Identify the functions that led to the local decline. |
| `frame 1` | Inspect the calling function. |
| `list` | Examine the surrounding source code. |
| `continue` | Resume execution until the next breakpoint. |
| `info args` | Inspect the arguments passed to the persistence function. |

![finding possible functions](images/02-finding-functions.png)

I sent a transaction with STAN 005004 and an amount that exceeded the permitted limit.

GDB confirmed that make_decline() received response code 61.

The call stack showed:

```text
#0 make_decline() at session.cpp:266
#1 Session::start() at session.cpp:299
#2 serve_client() at session.cpp:405
```

I then continued execution and inspected both calls to record_transaction().

The relevant observed argument values were:

```text
First call:
MTI = "0100"
direction = "request"

Second call:
MTI = "0110"
direction = "request"
DE39 = "61"
```

The second call contained a response message, but its direction argument was incorrectly set to "request".

![Evidence](images/03-evidence.PNG)
## 3. Root cause and correction

The root cause was an incorrect argument passed to record_transaction() in the local rejection branch of Session::start().

The function uses the direction argument to distinguish between recording a new request and updating an existing transaction with its response.

Because the local decline response was identified as a request, the response-update logic was bypassed. The transaction therefore remained PENDING.

File: gateway/src/session.cpp

Line: 303

Before:

```cpp
record_transaction(response, "request");
```

After:

```cpp
record_transaction(response, "response");
```

I selected this correction because it directly addresses the root cause without changing the existing transaction validation, database schema, or ISO 8583 protocol.

## 4. Verification and regression testing

After applying the correction, I rebuilt the gateway and executed the following tests:

```bash
cmake --build build -j2

ctest --test-dir build --output-on-failure

python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario normal

python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario local
```

Final results:

```text
100% tests passed, 0 tests failed out of 1

PASS normal: ISO responses, routing and persistence
PASS local: ISO responses, routing and persistence
```

| Test | Before | After |
|---|---|---|
| CTest parser suite | PASS | PASS |
| Normal authorization | PASS | PASS |
| Local rejection | FAIL | PASS |

![Passing test](images/03-evidence2.PNG)

## 5. Conclusion

The defect was successfully reproduced, investigated using GDB, and corrected with a one-line change.

The final acceptance checks confirmed that locally rejected transactions are correctly recorded as DECLINED with the corresponding outcome code, without forwarding the requests upstream.

Normal authorizations continue to behave as expected.

The supplied acceptance tests and database schema were not modified.