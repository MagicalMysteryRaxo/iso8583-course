# Week 11, Day 2: Network Troubleshooting Report

## 1. Incident description

The payment gateway failed to return responses for requests requiring communication with the authorizer. Direct communication with the authorizer worked correctly, and locally rejected transactions continued to receive responses.

The objective was to identify the root cause using network diagnostic tools, correct the defect and verify existing functionality.

## 2. Failure reproduction

I compiled the gateway in Debug mode using:

```bash
cmake -S gateway -B gateway/build -DCMAKE_BUILD_TYPE=Debug
cmake --build gateway/build -j2
ctest --test-dir gateway/build --output-on-failure
```

I initialized the database and executed the public tests:

```bash
python gateway/tools/init_database.py --db gateway/lab.sqlite
python tests/test_public.py gateway/build/gateway
```

![Initial failure](images/01-initial-failure.PNG)

The parser tests passed, but the gateway-mediated exchange failed.

Relevant output:

```text
PASS direct authorizer exchange
[gateway] Upstream response timed out or disconnected
ConnectionError: connection closed before the complete frame arrived
```

The successful direct exchange established a baseline and isolated the problem to the gateway or its communication with the authorizer.

## 3. Diagnostic investigation

I started the authorizer on port 8583 and the gateway on port 8584, using the loopback address 127.0.0.1.

For interactive inspection, I temporarily set `ISO8583_UPSTREAM_TIMEOUT_MS=30000`.

### 3.1 Socket inspection

I used the following commands:

```bash
ss -ltnp | grep -E ':8583|:8584'
pgrep -a -x gateway
watch -n 1 "ss -tanp | grep -E ':8583|:8584'"
```

The socket inspection showed established TCP connections between the client and gateway and between the gateway and authorizer.

Both Recv-Q and Send-Q were zero in the observed snapshot.

This confirmed that TCP connection establishment was successful. However, it did not prove that the application messages were complete or valid.

### 3.2 System call tracing

I attached strace to the gateway process:

```bash
sudo strace -f -yy -tt -T \
-e trace=network,close,poll,ppoll,read,write \
-p 3237
```

The trace showed that:

- The gateway accepted the client connection.
- The gateway received the two-byte frame header.
- The upstream TCP connection was successfully established.
- The gateway transmitted 62 bytes to the authorizer.
- The gateway waited for an upstream response.
- The exchange ended after approximately 30 seconds.

The incoming frame header was `0x003C`, declaring a payload length of 60 bytes.

The outgoing frame header was `0x003E`, declaring a payload length of 62 bytes.

However, the total number of bytes transmitted was 62, including the two-byte header. Therefore, the actual payload contained only 60 bytes.

This indicated a framing mismatch.

![strace analysis](images/03-strace.PNG)

![strace analysis](images/03-stracefail.PNG)

### 3.3 Packet capture

I inspected network traffic using:

```bash
sudo tcpdump -i lo -nn -tttt -vv 'tcp port 8583'
```

The captured traffic showed that the transmitted bytes were acknowledged by the authorizer. The gateway later closed the connection using a FIN packet, and the authorizer responded with its own FIN.

The observed closing packets contained no application payload.

This was consistent with the timeout observed in the system call trace. The captured screenshot showed the closing portion of the exchange, so it was not sufficient on its own to establish the complete application traffic history.

## 4. Root cause analysis

I located the framing functions using:

```bash
grep -RnE 'htons|frame|send_frame' gateway/src gateway/include
sed -n '215,245p' gateway/src/session.cpp
sed -n '310,345p' gateway/src/session.cpp
```

The defect was located in `prepare_upstream_frame()` in `gateway/src/session.cpp`, line 239.

The function correctly removed the original two-byte header but incorrectly used the size of the complete message when calculating the new payload length.

| Component | Size |
|---|---:|
| Original complete frame | 62 bytes |
| Actual ISO 8583 payload | 60 bytes |
| Incorrect declared payload length | 62 bytes |

The authorizer expected two additional bytes before it could process the complete message. Meanwhile, the gateway was waiting for the authorizer's response.

This caused the communication to stall until the upstream timeout expired.

Locally rejected transactions were unaffected because they used a separate framing function that calculated the payload length correctly.

## 5. Correction

File: `gateway/src/session.cpp`

Line: 239

Before:

```cpp
return encode_frame(body,message.size());
```

After:

```cpp
return encode_frame(body,body.size());
```

The correction ensures that the frame header contains the actual payload length, excluding the two-byte header.

No changes were made to the client, authorizer or database schema.

Increasing the upstream timeout was not part of the correction.

## 6. Validation and regression testing

I restored the normal upstream timeout and rebuilt the gateway:

```bash
unset ISO8583_UPSTREAM_TIMEOUT_MS
cmake --build gateway/build -j2
ctest --test-dir gateway/build --output-on-failure
python tests/test_public.py gateway/build/gateway
```

Final public test output:

```text
100% tests passed, 0 tests failed out of 1
PASS direct authorizer exchange
[gateway] forwarded MTI=0800 elapsed_ms=4
PASS gateway-mediated exchange
```
![testing passes](images/05-final-tests.PNG)

### 6.1 Additional financial transaction testing

I performed additional tests using the supplied simulator to verify financial authorization and local rejection behavior.

The simulator's demo merchant was not initially present in the gateway's authorized merchants table. Therefore, the gateway correctly returned response code 03.

To test successful financial forwarding, I temporarily added the synthetic demo merchant to the local test database.

During manual validation, I discovered that the original gateway process was still running under PID 3237. Rebuilding the executable had not updated the running process.

I stopped the old process and verified that the corrected gateway was running under PID 9441.

The financial authorization then completed successfully with response code 00.

Afterward, I removed the temporary merchant authorization and repeated the local rejection tests.

Relevant gateway output:

```text
forwarded MTI=0100 elapsed_ms=146
forwarded MTI=0800 elapsed_ms=71
forwarded MTI=0800 elapsed_ms=3
local decline MTI=0100 code=14 elapsed_ms=15
local decline MTI=0100 code=03 elapsed_ms=3
```

### 6.2 Final results

| Test | Final result |
|---|---|
| Gateway compilation | PASS |
| Parser tests | PASS |
| Direct network sign-on | PASS |
| Gateway-mediated network sign-on | PASS |
| Direct financial authorization | PASS |
| Authorized financial forwarding | PASS, DE39 = 00 |
| Invalid card rejection | PASS, DE39 = 14 |
| Unauthorized merchant rejection | PASS, DE39 = 03 |
| Subsequent heartbeat forwarding | PASS at communication level |

The heartbeat response contained DE39 = 12. This confirmed that a response was received, but not that the heartbeat was approved.

## 7. Conclusion

The root cause was an incorrect payload length in the upstream frame header, rather than a TCP connection failure.

Using socket inspection, system call tracing, packet capture and source code inspection, I identified the defect and corrected it with a one-line change.

The public tests and additional regression checks confirmed successful forwarding and preservation of existing local rejection behavior.

The investigation also demonstrated the importance of verifying that the correct executable is running after rebuilding an application.

All final validation was performed using the normal upstream timeout.

## References

- Week 11, Day 2, Article 1: Investigating a Failure Across Systems.
- Week 11, Day 2, Article 2: How TCP Really Behaves.
- Week 11, Day 2, Article 3: Inspecting Processes, Sockets and System Calls.
- Week 11, Day 2, Article 4: Packet Capture, TLS and Putting It Together.