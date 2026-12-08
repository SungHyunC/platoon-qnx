#!/usr/bin/env bash
# Start, stop and inspect the Platoon processes on the QNX guest.
#
# Usage: scripts/qnx_ctl.sh start | stop | status | threads | log [lines]
#
#   start    the QNX System Launch and Monitor with qnx/slm/platoon-slm.xml, as a second
#            slm instance with its own name (the image's own slm is left alone)
#   status   the world's status, the processes and their users, slm's view
#   threads  every thread with its policy and priority
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/qnx_env.sh"

BIN="$GUEST_DIR/bin"
LOG="$GUEST_DIR/platoon.log"
SLM_NAME=/dev/slm-platoon
PROCS="world truck v2vlink predictor"

# pidin for our processes (it takes one -p per call), with a single header line
pidin_all() {
  groot "for p in $PROCS; do pidin -p \$p -F '$1' 2>/dev/null; done |
         awk 'NR == 1 || \$1 != \"pid\"'"
}

stop_all() {
  # slm first (it would restart what we stop), then the trucks and helpers with SIGTERM
  # (they finish their logs), the world last
  groot "slay -f -Q slm-platoon 2>/dev/null; slay -f -Q truck v2vlink predictor 2>/dev/null
         sleep 1; slay -f -Q world 2>/dev/null; sleep 0.5
         slay -f -Q -s SIGKILL truck v2vlink predictor world 2>/dev/null; true"
}

start_all() {
  stop_all
  groot "cd $GUEST_DIR && cp \$(command -v slm) $BIN/slm-platoon || exit 1
         nohup $BIN/slm-platoon -V -n $SLM_NAME -R 30/min $GUEST_DIR/platoon-slm.xml \
           > $LOG 2>&1 < /dev/null &"
}

case "${1:-}" in
  start)   start_all; sleep 2; pidin_all '%a %N %U %V %T' ;;
  stop)    stop_all ;;
  status)
    groot "$BIN/platoonctl status; ls -l /dev/platoon /dev/platoon/1"
    pidin_all '%a %N %U %V %T'
    groot "[ -e $SLM_NAME ] && slmctl -n $SLM_NAME 'listall -v'; true"
    ;;
  threads) pidin_all '%a %b %N %h %p %J %B' ;;
  log)     groot "tail -n ${2:-40} $LOG" ;;
  *) echo "usage: $0 start | stop | status | threads | log [lines]" >&2; exit 1 ;;
esac
