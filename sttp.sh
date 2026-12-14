#!/usr/bin/env bash
# sttp Dec 13 check: request line + header parsing, tested with curl.
#
# Run from the sttp repo root:
#   bash sttp-dec13-check.sh
#
# It builds the server, starts it on port 8080 with a temporary root
# holding hello.txt and index.html and an empty config, runs the checks,
# prints PASS/FAIL for each, then stops the server. It does not change
# your code. Two sections:
#   Baseline: should already pass. A failure here is a regression.
#   Dec 13 targets: fail on the current code, pass once the parser lands.
#     The parser has to read a full request line (method, target, version)
#     and real headers, instead of sscanf on the first two tokens.
#     One thing the targets do not cover: the server reads once into a
#     fixed 4096 byte buffer, so a request longer than that is truncated.
#     Growing that buffer is the chapter 12 malloc/realloc job.
set -u

PORT=8080
ROOT=$(mktemp -d)
CFG=$(mktemp)
printf 'hello sttp\n' > "$ROOT/hello.txt"
printf '<h1>sttp</h1>\n' > "$ROOT/index.html"
: > "$CFG"

cleanup() {
  kill "$SRVPID" 2>/dev/null
  rm -rf "$ROOT" "$CFG"
}

if [ ! -f Makefile ] || [ ! -d src ]; then
  echo "Run this from the sttp repo root."
  exit 1
fi

make -s || { echo "Build failed."; exit 1; }

./sttp -r "$ROOT" -c "$CFG" > "$ROOT/server.log" 2>&1 &
SRVPID=$!
trap cleanup EXIT

UP=0
for _ in $(seq 1 50); do
  if curl -s -o /dev/null "http://127.0.0.1:$PORT/hello.txt"; then UP=1; break; fi
  sleep 0.1
done
if [ "$UP" -eq 0 ]; then
  echo "Server did not come up on port $PORT. Last log lines:"
  tail -5 "$ROOT/server.log"
  exit 1
fi

PASS=0
FAIL=0
check() { # check <name> <expected-code> <actual-code>
  if [ "$2" = "$3" ]; then
    printf 'PASS  %s\n' "$1"; PASS=$((PASS + 1))
  else
    printf 'FAIL  %s (expected %s, got %s)\n' "$1" "$2" "$3"; FAIL=$((FAIL + 1))
  fi
}
code() { curl -s -o /dev/null -w '%{http_code}' "$@"; }

# Send an exact raw request (printf %b interprets \r\n) and print its
# HTTP status code, or "no-status" if the reply has no status line.
raw() {
  printf '%b' "$1" | python3 -c '
import socket, sys
req = sys.stdin.buffer.read()
s = socket.create_connection(("127.0.0.1", 8080), timeout=5)
s.sendall(req)
data = b""
try:
    while b"\r\n\r\n" not in data and len(data) < 8192:
        chunk = s.recv(4096)
        if not chunk:
            break
        data += chunk
except socket.timeout:
    pass
s.close()
if data.startswith(b"HTTP/"):
    print(data.split(b" ", 2)[1].decode(errors="replace"))
else:
    print("no-status")
'
}

echo "== Baseline: should already pass =="
check "GET existing file returns 200" 200 "$(code "http://127.0.0.1:$PORT/hello.txt")"
if [ "$(curl -s "http://127.0.0.1:$PORT/hello.txt")" = "hello sttp" ]; then
  printf 'PASS  GET returns the file body\n'; PASS=$((PASS + 1))
else
  printf 'FAIL  GET returns the file body\n'; FAIL=$((FAIL + 1))
fi
check "HEAD returns 200" 200 "$(curl -s -o /dev/null -w '%{http_code}' -I "http://127.0.0.1:$PORT/hello.txt")"
if [ "$(curl -s -o /dev/null -w '%{size_download}' -X HEAD "http://127.0.0.1:$PORT/hello.txt")" = "0" ]; then
  printf 'PASS  HEAD returns no body\n'; PASS=$((PASS + 1))
else
  printf 'FAIL  HEAD returns no body\n'; FAIL=$((FAIL + 1))
fi
check "GET missing file returns 404" 404 "$(code "http://127.0.0.1:$PORT/nope.txt")"
check "POST returns 405" 405 "$(code -X POST "http://127.0.0.1:$PORT/hello.txt")"
check "GET with extra headers still returns 200" 200 \
  "$(code -H 'X-Test: abc' -H 'Accept: text/html' "http://127.0.0.1:$PORT/hello.txt")"
check "GET with query string returns 200" 200 "$(code "http://127.0.0.1:$PORT/hello.txt?x=1")"
check "HTTP/1.0 GET returns 200" 200 "$(code --http1.0 "http://127.0.0.1:$PORT/hello.txt")"

echo "== Dec 13 targets: fail now, pass when the parser lands =="
check "request line without HTTP version returns 400" 400 \
  "$(raw 'GET /hello.txt\r\nHost: 127.0.0.1\r\n\r\n')"
check "unsupported HTTP version returns 505" 505 \
  "$(raw 'GET /hello.txt HTTP/9.9\r\nHost: 127.0.0.1\r\n\r\n')"
check "header without a colon returns 400" 400 \
  "$(raw 'GET /hello.txt HTTP/1.1\r\nBadHeader\r\n\r\n')"
check "path traversal returns 400" 400 \
  "$(raw 'GET /../hello.txt HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n')"
check "garbage request line returns 400" 400 \
  "$(raw 'GARBAGE\r\n\r\n')"
check "full header block parses, GET returns 200" 200 \
  "$(raw 'GET /hello.txt HTTP/1.1\r\nHost: 127.0.0.1:8080\r\nUser-Agent: curl-test\r\nAccept: */*\r\nX-Custom: hello\r\n\r\n')"

echo
echo "$PASS passed, $FAIL failed."

