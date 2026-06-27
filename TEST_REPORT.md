# KTP Protocol Stack Test Report

Date: 2026-06-23

## Build

Command:

```bash
make clean
make all
```

Result: passed. Middleware, FTP, and SMTP binaries compiled successfully with `-Wall -Wextra`.

## Tests run

### 1. Missing daemon behavior

Command shape:

```bash
ktp_middleware/bin/test_sender 127.0.0.1 21001 127.0.0.1 21002 1
```

Result: passed. The client now exits with a clear message telling the user to start `./bin/initksocket`; it no longer silently creates empty IPC objects and blocks forever.

### 2. Middleware ordered delivery and EOF

Command shape:

```bash
KTP_LOSS_PROB=0.02 ktp_middleware/bin/initksocket
ktp_middleware/bin/test_receiver 127.0.0.1 24700 127.0.0.1 24699 60
ktp_middleware/bin/test_sender   127.0.0.1 24699 127.0.0.1 24700 40
```

Result: passed. Receiver got 40 ordered messages plus EOF under 2% simulated loss.

Observed tail:

```text
Received data (size 11): Message 39
Received data (size 11): Message 40
Received EOF marker after 40 data messages. Exiting...
Connection closed.
```

A no-loss 50-message run was also checked and passed, covering wraparound beyond the 32-slot send buffer.

### 3. FTP binary transfer

Command shape:

```bash
KTP_LOSS_PROB=0.02 ktp_middleware/bin/initksocket
ktp_ftp/ftp_receiver 127.0.0.1 24722 127.0.0.1 24721 /tmp/out.bin
ktp_ftp/ftp_sender   127.0.0.1 24721 127.0.0.1 24722 /tmp/in.bin
cmp /tmp/in.bin /tmp/out.bin
```

Result: passed. A 4096-byte random binary file transferred successfully under 2% simulated loss and `cmp` returned success.

Observed tail:

```text
EOF received. File transfer complete (4096 bytes).
FTP receiver closed cleanly.
FTP sender closed cleanly.
```

### 4. SMTP send, retrieve, quit

Command shape:

```bash
KTP_LOSS_PROB=0 ktp_middleware/bin/initksocket
ktp_smtp/smtp_server 127.0.0.1 24632 127.0.0.1 24631
ktp_smtp/smtp_client 127.0.0.1 24631 127.0.0.1 24632 < scripted_input.txt
```

Result: passed. The client sent a mail from `alice` to `bob`, retrieved it, and quit cleanly.

Observed output included:

```text
Mail sent successfully!
Hello Bob over KTP.
S: 221 Closing connection
```

## Remaining limitations

- This is not a formal verification of the protocol.
- EOF is represented by the sample applications as a `"#"` payload marker rather than a transport-level FIN flag.
- Process crashes and `SIGKILL` can still leave OS-level UDP behavior outside the protocol's control, although daemon startup removes stale SysV IPC objects.
- The congestion-control behavior is functional for this prototype, but not tuned like a production TCP stack.
