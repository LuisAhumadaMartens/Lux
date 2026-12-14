#!/usr/bin/env bash
set -euo pipefail

LIVESIM2_MODULE=github.com/Dash-Industry-Forum/livesim2
LIVESIM2_VERSION=v1.15.3
LIVESIM2_SUM=h1:s7Es7Ie3zHNQqcgwq21XkFZOFb7+2g4citOm3RFQKv0=
MEDIAMTX_MODULE=github.com/bluenviron/mediamtx
MEDIAMTX_VERSION=v1.22.1
MEDIAMTX_SUM=h1:tCxikyWpg74fp6JWo+A4OYfelbtkpQ8qy2IZF8aVnig=

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <directory>" >&2
  exit 2
fi

destination=$(mkdir -p "$1" && cd "$1" && pwd)
work=$(mktemp -d)
trap 'chmod -R u+w "$work"; rm -rf "$work"' EXIT

export GOTOOLCHAIN=auto
export GOFLAGS=-mod=mod
export GOPATH="$work/gopath"
export GOMODCACHE="$work/gopath/pkg/mod"
export CGO_ENABLED=0

download() {
  local module=$1 version=$2 expected=$3 info sum dir
  info=$(go mod download -json "$module@$version")
  sum=$(jq -r .Sum <<<"$info")
  dir=$(jq -r .Dir <<<"$info")
  if [ "$sum" != "$expected" ]; then
    echo "$module@$version has checksum $sum, expected $expected" >&2
    exit 1
  fi
  printf '%s\n' "$dir"
}

livesim2=$(download "$LIVESIM2_MODULE" "$LIVESIM2_VERSION" "$LIVESIM2_SUM")
cp -R "$livesim2" "$work/livesim2"
chmod -R u+w "$work/livesim2"
(cd "$work/livesim2" && go build -trimpath -o "$destination/livesim2" ./cmd/livesim2)
cp -R "$livesim2/cmd/livesim2/app/testdata/assets" "$destination/livesim2-assets"
chmod -R u+w "$destination/livesim2-assets"

mediamtx=$(download "$MEDIAMTX_MODULE" "$MEDIAMTX_VERSION" "$MEDIAMTX_SUM")
cp -R "$mediamtx" "$work/mediamtx"
chmod -R u+w "$work/mediamtx"
printf '%s\n' "$MEDIAMTX_VERSION" > "$work/mediamtx/internal/core/VERSION"
: > "$work/mediamtx/internal/servers/hls/hls.min.js"
(cd "$work/mediamtx" && go build -trimpath -o "$destination/mediamtx" .)

"$destination/livesim2" --help > /dev/null 2>&1
"$destination/mediamtx" --help | grep -F "MediaMTX $MEDIAMTX_VERSION"
