# TCP Payment Gateway

Week 10, Day 2 | Technical Analyst Training

A multithreaded TCP gateway developed in C++17 that connects clients to an authorizer and forwards bytes in both directions without modifying them.

## Requirements

- Linux or WSL (Ubuntu)
- C++17 compatible compiler (g++)
- Python 3.9 or newer

Install dependencies if needed:

```bash
sudo apt install build-essential python3
```

## Compilation

```bash
g++ -std=c++17 -pthread gateway.cpp -o gateway
```

## Running the gateway

```bash
./gateway 0.0.0.0:18500 127.0.0.1:8600
```

The first argument is the listening address, and the second is the authorizer address. Both must use IP:port format.

## Automated testing

```bash
python3 test_gateway.py --gateway-cmd './gateway {listen} {authorizer}'
```

The script automatically starts the gateway and mock authorizer. No additional Python libraries or manual connections are required.

## Test results

| Test | Result |
|---|---|
| P1 – Authorization | PASS |
| P2 – Connection reuse | PASS |
| P3 – Concurrent clients | PASS |
| P4 – Reconnection | PASS |
| P5 – Binary byte preservation | PASS |

All five tests passed successfully on Ubuntu WSL.

## Scope

The gateway operates at the TCP transport level without parsing or modifying ISO 8583 messages.
