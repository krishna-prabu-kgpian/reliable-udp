# KTP Protocol Stack

This repository implements a userspace **KTP transport middleware** over UDP, plus small FTP and SMTP applications that use the KTP socket API.

## Layout

```text
ktp-protocol-stack/
├── Makefile                 # top-level build/test wrapper
├── ktp_middleware/          # KTP daemon, socket API, and sender/receiver tests
├── ktp_ftp/                 # binary file transfer over KTP
├── ktp_smtp/                # simple SMTP-like client/server over KTP
└── tests/                   # smoke-test script
```

## Build

```bash
make clean
make all
```

This builds:

- `ktp_middleware/bin/initksocket`
- `ktp_middleware/bin/test_sender`
- `ktp_middleware/bin/test_receiver`
- `ktp_ftp/ftp_sender`
- `ktp_ftp/ftp_receiver`
- `ktp_smtp/smtp_client`
- `ktp_smtp/smtp_server`

## Running the middleware tests

Start the daemon first:

```bash
cd ktp_middleware
./bin/initksocket
```

Then, in another terminal:

```bash
cd ktp_middleware
./bin/test_receiver 127.0.0.1 5002 127.0.0.1 5001
```

Then, in a third terminal:

```bash
cd ktp_middleware
./bin/test_sender 127.0.0.1 5001 127.0.0.1 5002 50
```

The sender queues 50 messages and an EOF marker. `k_close()` now drains queued/unacknowledged data before closing, so the receiver should get all 50 ordered messages plus EOF.

## FTP example

```bash
# terminal 1
cd ktp_middleware
./bin/initksocket

# terminal 2
cd ktp_ftp
./ftp_receiver 127.0.0.1 6002 127.0.0.1 6001 output.bin

# terminal 3
cd ktp_ftp
./ftp_sender 127.0.0.1 6001 127.0.0.1 6002 input.bin
```

Use `cmp input.bin output.bin` to verify the binary transfer.

## SMTP example

```bash
# terminal 1
cd ktp_middleware
./bin/initksocket

# terminal 2
cd ktp_smtp
./smtp_server 127.0.0.1 7002 127.0.0.1 7001

# terminal 3
cd ktp_smtp
./smtp_client 127.0.0.1 7001 127.0.0.1 7002
```

## Smoke tests

```bash
make test
```

By default the smoke test uses no artificial loss so it completes deterministically. To exercise retransmission under simulated loss:

```bash
KTP_SMOKE_LOSS_PROB=0.02 make test
```

The daemon also accepts these environment variables:

```bash
KTP_LOSS_PROB=0.02 ./ktp_middleware/bin/initksocket
KTP_RANDOM_SEED=123 KTP_LOSS_PROB=0.02 ./ktp_middleware/bin/initksocket
```

## Reliability fixes in this version

- Client programs now fail clearly if `initksocket` is not running instead of creating stale IPC objects and hanging silently.
- `k_close()` drains pending `S_TO_SEND` and `S_UNACKED` data before asking the daemon to destroy the socket.
- The daemon keeps receiver sockets alive briefly during close to tolerate final ACK loss.
- Send sequence numbers are assigned when data is queued, avoiding buffer-wrap ambiguity around the 32-slot send buffer.
- Sender-only sockets no longer spam periodic ACK-only packets that can starve data packets on localhost UDP queues.
- ACK handling records peer cumulative ACKs, SACK masks, advertised receive windows, duplicate ACKs, and fast retransmit state.
- The sender respects the advertised receive window for new data and uses a persist probe for zero-window recovery.
- Packet headers are converted with `htonl`/`ntohl`/`htons`/`ntohs`.
- The daemon validates the source IP/port before accepting incoming UDP packets for a KTP socket.
- FTP and SMTP apps now check and report KTP errors more consistently.

## Known limits

This is still a teaching/prototype stack, not a production transport. EOF is still represented as an application-level `"#"` marker in the examples, not a separate FIN packet. The smoke tests and manual tests cover normal operation and simulated loss, but they are not a formal proof that every crash, process kill, or extreme-loss case is impossible.
