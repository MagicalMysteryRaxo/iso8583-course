# Theoretical questions
## 1. TCP connections (10 points)
A client successfully establishes a TCP connection to a remote server but never receives a response to its request. Does the successful connection prove that the remote application is functioning correctly? Explain your answer and identify three possible causes of this behavior.
 No, a successful TCP connection proves only that the TCP handshake completed. The remote application still needs to read, understand and process the request before sending a response.
Three possible causes are:
1.	Incorrect framing. The length header promises more bytes than were sent, so the server keeps waiting.
2.	A blocked application thread. The thread handling the connection may be stuck waiting for a lock or another operation.
3.	An upstream service fails to respond. The server may be waiting for an authorizer or another dependency.

## 2. Socket inspection (10 points)
Consider the simplified output from ss -tnp below. Explain what ESTAB, Recv-Q and Send-Q represent. What might explain the presence of 4096 bytes in the receive queue?
State  Recv-Q  Send-Q  Local Address     Peer Address
ESTAB  4096    0       127.0.0.1:5000    127.0.0.1:42130
ESTAB means the TCP connection is established. Recv-Q shows received bytes the local application has not read. Send-Q shows sent bytes the peer has not acknowledged. The 4096 bytes may mean the application is busy, blocked or not reading this socket. Repeated checks can show whether the buildup persists.


## 3. System call tracing (10 points)
A process appears to be unresponsive. Running strace reveals that one of its threads remains blocked inside a poll() system call. What does this observation tell you about the thread's execution? Is it sufficient evidence to conclude that the application contains a defect? Justify your answer.
The thread is waiting for a monitored socket to become ready, a timeout or an interruption. This alone does not prove a defect because idle threads normally wait in poll(). Check which socket it monitors, how long it waits and whether data was expected.


## 4. Encrypted communication (10 points)
Two payment systems communicate over TLS. A TCP connection is successfully established, but the TLS handshake fails. Explain why a successful TCP connection does not guarantee successful TLS communication. Identify three possible causes of a TLS handshake failure and describe how you would investigate them.
A successful TCP connection establishes byte transport. TLS must then verify identities and agree on security settings before secure communication can begin.
1.	An expired or untrusted certificate. Check its validity dates, certificate chain and verification error.
2.	A hostname mismatch. Compare the requested hostname with the certificate’s Subject Alternative Names.
3.	Incompatible TLS versions or ciphers. Compare both systems’ configurations and inspect handshake errors.


## 5. Investigation methodology (10 points)
A distributed application consists of three independent services. Users report intermittent transaction failures, but all three processes remain running. Describe a systematic investigation strategy to isolate the failing component. Explain how you would use application logs, timestamps, socket inspection and controlled experiments to support your conclusions.
First, capture a failing request and a similar successful request. Follow each through all three services using application logs, STAN or RRN, and aligned timestamps to find where progress stops. Check socket states and receive/send queues with ss, taking repeated readings to identify persistent delays. Test services directly and through the full path, changing one condition at a time. Use the combined evidence to isolate the failing boundary, then repeat the same tests after the fix. Running processes and missing log entries alone do not establish whether processing succeeded.


