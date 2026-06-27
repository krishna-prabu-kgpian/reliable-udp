#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
OUT="test_output"
LOSS="${KTP_SMOKE_LOSS_PROB:-0}"
rm -rf "$OUT"
mkdir -p "$OUT"

daemon=""
cleanup_daemon() 
{
  local pid="${1:-}"
  if [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null; then
    kill -TERM "$pid" 2>/dev/null || true
    for _ in {1..30}; do
      kill -0 "$pid" 2>/dev/null || break
      sleep 0.1
    done
    kill -KILL "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
  fi
}
start_daemon() 
{
  local log="$1" loss="${2:-$LOSS}"
  KTP_LOSS_PROB="$loss" ktp_middleware/bin/initksocket > "$log" 2>&1 & daemon=$!
  wait_for_log "$log" "KTP middleware daemon started"
}
wait_for_log() 
{
  local file="$1" needle="$2" timeout_s="${3:-10}"
  local end=$((SECONDS + timeout_s))
  while (( SECONDS < end )); do
    if [[ -f "$file" ]] && grep -q "$needle" "$file"; then return 0; fi
    sleep 0.1
  done
  echo "Timed out waiting for '$needle' in $file" >&2
  [[ -f "$file" ]] && tail -50 "$file" >&2 || true
  return 1
}
wait_pid() 
{
  local pid="$1" timeout_s="$2"
  local end=$((SECONDS + timeout_s))
  while kill -0 "$pid" 2>/dev/null; do
    if (( SECONDS >= end )); then
      kill -KILL "$pid" 2>/dev/null || true
      wait "$pid" 2>/dev/null || true
      return 124
    fi
    sleep 0.2
  done
  wait "$pid" || return $?
}
trap 'cleanup_daemon "$daemon"' EXIT

# 1. Missing daemon should fail clearly.
set +e
timeout 5 ktp_middleware/bin/test_sender 127.0.0.1 21001 127.0.0.1 21002 1 > "$OUT/no_daemon.log" 2>&1
code=$?
set -e
if [[ "$code" -eq 0 ]] || ! grep -q "KTP middleware" "$OUT/no_daemon.log"; then
  echo "[FAIL] missing daemon check" >&2
  cat "$OUT/no_daemon.log" >&2
  exit 1
fi
echo "[PASS] missing daemon fails clearly"

# 2. Middleware >BUFFER_SIZE messages plus EOF.
start_daemon "$OUT/middleware_daemon.log" "$LOSS"
ktp_middleware/bin/test_receiver 127.0.0.1 21012 127.0.0.1 21011 60 > "$OUT/middleware_receiver.log" 2>&1 & recv=$!
wait_for_log "$OUT/middleware_receiver.log" "Receiver bound"
timeout 120 ktp_middleware/bin/test_sender 127.0.0.1 21011 127.0.0.1 21012 40 > "$OUT/middleware_sender.log" 2>&1
wait_pid "$recv" 90
cleanup_daemon "$daemon"; daemon=""
if [[ "$(grep -c 'Received data' "$OUT/middleware_receiver.log")" -ne 40 ]] || ! grep -q "Received EOF marker" "$OUT/middleware_receiver.log"; then
  echo "[FAIL] middleware delivery" >&2
  tail -80 "$OUT/middleware_receiver.log" >&2
  exit 1
fi
echo "[PASS] middleware delivered 40 ordered messages plus EOF"

# 3. FTP binary transfer checksum.
python3 - <<'PY'
from pathlib import Path
import os
Path('test_output/ftp_input.bin').write_bytes(os.urandom(4096))
PY
start_daemon "$OUT/ftp_daemon.log" "$LOSS"
(cd ktp_ftp && ./ftp_receiver 127.0.0.1 21022 127.0.0.1 21021 ../test_output/ftp_output.bin > ../"$OUT/ftp_receiver.log" 2>&1) & recv=$!
wait_for_log "$OUT/ftp_receiver.log" "FTP Receiver started"
(cd ktp_ftp && timeout 120 ./ftp_sender 127.0.0.1 21021 127.0.0.1 21022 ../test_output/ftp_input.bin > ../"$OUT/ftp_sender.log" 2>&1)
wait_pid "$recv" 90
cleanup_daemon "$daemon"; daemon=""
cmp -s "$OUT/ftp_input.bin" "$OUT/ftp_output.bin"
echo "[PASS] FTP binary transfer checksum matched"

# 4. SMTP scripted send/retrieve/quit.
rm -f ktp_smtp/mailbox_*.txt
start_daemon "$OUT/smtp_daemon.log" 0
(cd ktp_smtp && ./smtp_server 127.0.0.1 21032 127.0.0.1 21031 > ../"$OUT/smtp_server.log" 2>&1) & server=$!
wait_for_log "$OUT/smtp_server.log" "SMTP Server listening"
cat > "$OUT/smtp_input.txt" <<'INPUT_EOF'
1
alice
bob
Test Subject
Hello Bob over KTP.
Second line.
.
2
bob
3
INPUT_EOF
(cd ktp_smtp && timeout 120 ./smtp_client 127.0.0.1 21031 127.0.0.1 21032 < ../"$OUT/smtp_input.txt" > ../"$OUT/smtp_client.log" 2>&1)
wait_pid "$server" 90
cleanup_daemon "$daemon"; daemon=""
if ! grep -q "Mail sent successfully" "$OUT/smtp_client.log" || \
   ! grep -q "Hello Bob over KTP" "$OUT/smtp_client.log" || \
   ! grep -q "221 Closing connection" "$OUT/smtp_client.log"; then
  echo "[FAIL] SMTP flow" >&2
  tail -100 "$OUT/smtp_client.log" >&2
  tail -100 "$OUT/smtp_server.log" >&2
  exit 1
fi
echo "[PASS] SMTP send, retrieve, and quit flow passed"

echo "All smoke tests passed. Logs are in $OUT/. Loss for middleware/FTP: $LOSS"
