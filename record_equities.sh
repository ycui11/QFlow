#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
recorder="$root/build/qflow_equities_record"
credentials="$HOME/.config/qflow/alpaca.env"

if [[ $# -ne 2 ]]; then
  exec "$recorder" "$@"
fi

if [[ -z ${APCA_API_KEY_ID:-} || -z ${APCA_API_SECRET_KEY:-} ]]; then
  if [[ ! -e "$credentials" ]]; then
    umask 077
    mkdir -p "$(dirname "$credentials")"
    read -r -p 'Alpaca Paper Key ID: ' APCA_API_KEY_ID
    read -rs -p 'Alpaca Paper Secret: ' APCA_API_SECRET_KEY
    echo
    if [[ -z "$APCA_API_KEY_ID" || -z "$APCA_API_SECRET_KEY" ]]; then
      echo "Both credentials are required." >&2
      exit 1
    fi
    temporary="$(mktemp "$credentials.XXXXXX")"
    trap 'rm -f "$temporary"' EXIT
    printf '%s\n%s\n' "$APCA_API_KEY_ID" "$APCA_API_SECRET_KEY" > "$temporary"
    mv "$temporary" "$credentials"
    trap - EXIT
  fi
  if [[ -L "$credentials" || ! -f "$credentials" || ! -O "$credentials" ||
        "$(stat -c %a "$credentials")" != 600 ]]; then
    echo "Expected a private, user-owned credential file (chmod 600): $credentials" >&2
    exit 1
  fi
  {
    read -r APCA_API_KEY_ID
    read -r APCA_API_SECRET_KEY
  } < "$credentials" || { echo "Invalid credential file: $credentials" >&2; exit 1; }
  export APCA_API_KEY_ID APCA_API_SECRET_KEY
fi

exec "$recorder" "$@"
