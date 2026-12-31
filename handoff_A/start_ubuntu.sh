#!/usr/bin/env bash
set -euo pipefail
BASE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
IP="${1:?Usage: bash start_ubuntu.sh SERVER_IPV4 [SIP_PORT] [RTP_PORT]}"
SIP_PORT="${2:-5060}"
RTP_PORT="${3:-4000}"
RUN="$BASE/logs/session-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$RUN"
printf 'Endpoint sip:ubuntu@%s:%s ; UDP SIP=%s RTP=%s RTCP=%s\nLogs: %s\n' "$IP" "$SIP_PORT" "$SIP_PORT" "$RTP_PORT" "$((RTP_PORT+1))" "$RUN"
exec "$BASE/build/voip_cli" "sip:ubuntu@$IP:$SIP_PORT" "$IP" "$IP" "$SIP_PORT" "$RTP_PORT" "$BASE/audio/tone-440.wav" "$RUN/received.wav" "$RUN/sip.log"
