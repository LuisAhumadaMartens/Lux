#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 2 ]; then
  echo "usage: $0 <server directory> <log directory>" >&2
  exit 2
fi

servers=$(cd "$1" && pwd)
logs=$(mkdir -p "$2" && cd "$2" && pwd)
config=$(cd "$(dirname "$0")" && pwd)/mediamtx.yml
dash=http://127.0.0.1:8888/livesim2/tsbd_30/utc_direct-head/testpic_2s/Manifest.mpd
hls=http://127.0.0.1:8889/live/main/index.m3u8

mkdir -p "$logs/tls"
cat > "$logs/tls/openssl.cnf" <<'CONFIG'
[req]
distinguished_name = dn
x509_extensions = extensions
prompt = no
[dn]
CN = 127.0.0.1
[extensions]
subjectAltName = IP:127.0.0.1
basicConstraints = critical,CA:TRUE
keyUsage = critical,digitalSignature,keyCertSign
CONFIG
openssl req -x509 -newkey rsa:2048 -nodes -days 1 -config "$logs/tls/openssl.cnf" \
  -keyout "$logs/tls/server.key" -out "$logs/tls/server.crt" 2> "$logs/tls/openssl.log"

nohup "$servers/livesim2" --port 8888 --vodroot "$servers/livesim2-assets" \
  > "$logs/livesim2.log" 2>&1 &
(cd "$logs" && nohup "$servers/mediamtx" "$config" > "$logs/mediamtx.log" 2>&1 &)

for _ in $(seq 1 60); do
  if curl -fsS -o /dev/null "$dash" 2>/dev/null && curl -fsSL "$hls" 2>/dev/null | grep -q '^main_stream' &&
    (exec 3<>/dev/tcp/127.0.0.1/1936) 2>/dev/null; then
    exit 0
  fi
  sleep 1
done
echo "the live origins did not start within 60 s" >&2
cat "$logs/livesim2.log" "$logs/mediamtx.log" >&2
exit 1
