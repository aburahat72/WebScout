#!/usr/bin/env bash
set -euo pipefail

INDEX_DIR="${DATA_DIR:-/app/data}/${DEFAULT_COLLECTION:-index}"
mkdir -p "$INDEX_DIR"

if [ ! -f "$INDEX_DIR/lexicon.bin" ] && [ -n "${INDEX_BUNDLE_URL:-}" ]; then
  echo "[entrypoint] Local index not found at $INDEX_DIR. Downloading snapshot from INDEX_BUNDLE_URL..."
  TMP_ARCHIVE="/tmp/index-bundle.tar.gz"
  if curl -fsSL --retry 3 --retry-delay 2 "$INDEX_BUNDLE_URL" -o "$TMP_ARCHIVE"; then
    tar -xzf "$TMP_ARCHIVE" -C "$INDEX_DIR"
    rm -f "$TMP_ARCHIVE"
    echo "[entrypoint] Index snapshot extracted to $INDEX_DIR."
  else
    echo "[entrypoint] WARNING: Failed to download INDEX_BUNDLE_URL; starting in fallback/empty state."
    rm -f "$TMP_ARCHIVE"
  fi
fi

exec node /app/server/src/server.js
