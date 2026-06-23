# KTP Protocol Stack

This repository implements the **KGP Transport Protocol (KTP)**, a reliable, in-order transport layer built on top of UDP, and features several application-layer protocols (FTP and SMTP) utilizing this middleware.

## Directory Structure

```
ktp-protocol-stack/
├── ktp_middleware/      # The core Reliable UDP middleware
│   ├── include/         # Header definitions (ksocket.h)
│   ├── lib/             # KTP library wrapper mapping shared memory calls
│   ├── src/             # Background daemon process (initksocket)
│   ├── test/            # Simple test programs indicating packet transmissions
│   └── Makefile         # Builds the middleware library and test binaries
├── ktp_ftp/             # Application-layer File Transfer Protocol
│   ├── ftp_sender.c     # Sends designated files over KTP
│   ├── ftp_receiver.c   # Pulls and rebuilds identical binaries
│   └── Makefile         # Builds FTP overlay binaries
└── ktp_smtp/            # Application-layer SMTP Client/Server Overlay
    ├── smtp_client.c    # Interactive interface to compose and read server-mails
    ├── smtp_server.c    # Server responding via SMTP RFC commands resolving mailboxes
    └── Makefile         # Builds SMTP overlay binaries
```

## Features

### 1. KTP Middleware
Built strictly in C running in userspace as a dynamic shared-memory library:
- **TCP Tahoe/Reno Congestion Control**: Implements Slow Start (`ssthresh`), Congestion Avoidance (`cwnd`), and Fast Retransmittals/Recovery driven by Triplicate Duplicate ACKs.
- **Selective ACKs (SACKs)**: Replaces cumulative acknowledgements natively with robust bitwise masking ensuring optimal retries.
- **Garbage Collection**: Contains a persistent background thread constantly scanning socket bounds safely recycling process spaces.
- **Byte-Packed Routing**: Utilizes specific compiled structural mappings avoiding archaic, CPU-heavy ASCII-encoding schemes.

### 2. KTP FTP (File Transfer Protocol)
- Reliable binary sending algorithms chunking sequences utilizing overlay-specified offsets.
- Transparent end-of-file marking logic that safely writes payloads back to disk sequentially.

### 3. KTP SMTP (Simple Mail Transfer Protocol)
- Full Finite State Machine (FSM) implementation honoring sequence-specific procedures like `HELO`, `MAIL FROM:`, `RCPT TO:`, `DATA`, and `QUIT`.
- Multiplexed Inbox Reading: Features custom POP3 elements directly bound (`RETR`), querying targeted inboxes predictably without complex multi-server dependencies overhead.

## Building the Project

Ensure you have a C compiler (`gcc`) and `make` installed.

1. **Build the Middleware:**
   ```bash
   cd ktp_middleware
   make all
   ```
   *This compiles `libktp.a` inside `ktp_middleware/lib/` and the executable `initksocket` under `ktp_middleware/bin/`.*

2. **Build the Applications:**
   ```bash
   cd ../ktp_ftp
   make all

   cd ../ktp_smtp
   make all
   ```

## Running the Components

> **Note:** The `initksocket` daemon process MUST be running before testing any of the libraries as it coordinates the UDP transmission and shared IPC blocks.

1. **Start the Middleware Daemon**:
   ```bash
   cd ktp_middleware
   ./bin/initksocket
   ```
   Leave this terminal running.

### Testing FTP
Open two additional terminal windows:
* **Receiver**:
  ```bash
  cd ktp_ftp
  ./ftp_receiver <local_recv_ip> <local_recv_port> <expected_sender_ip> <expected_sender_port> output_file.bin
  ```

* **Sender**:
  ```bash
  cd ktp_ftp
  ./ftp_sender <local_send_ip> <local_send_port> <recv_ip> <recv_port> local_target_file.png
  ```

### Testing SMTP
Open two additional terminal windows:
* **Server**:
  ```bash
  cd ktp_smtp
  ./smtp_server <local_server_ip> <local_server_port> <bind_client_ip> <bind_client_port>
  ```

* **Client**:
  ```bash
  cd ktp_smtp
  ./smtp_client <local_client_ip> <local_client_port> <running_server_ip> <running_server_port>
  ```
  Follow the on-screen CLI menus to compose emails!

## Cleanup
You can automatically clean the directories by running:
```bash
make clean
```
inside each respective sub-directory.
