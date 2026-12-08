#!/usr/bin/env bash
# One run on the QNX guest, from inputs prepared on the host:
#
#   scripts/qnx_run.sh RUN_DIR [-f "GUEST SHELL LINE"]...
#
# RUN_DIR holds platoon.conf (its run.dir is the guest's $GUEST_DIR/runs/latest) and
# scenario.csv. The script stops whatever runs, uploads the inputs, starts the platoon
# with slm, starts each -f line on the guest as root in the background (fault
# injection, for example "bin/platoonctl wait 20 && bin/platoonctl kill 30 \$(bin/platoonctl pid 2)",
# run in $GUEST_DIR), waits for the world to write runs/latest/done, stops everything
# and copies the run directory back into RUN_DIR.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/qnx_env.sh"

RUN_DIR="$1"
shift
FAULTS=()
while [ $# -gt 0 ]; do
  case "$1" in
    -f) FAULTS+=("$2"); shift 2 ;;
    *) echo "unknown argument $1" >&2; exit 1 ;;
  esac
done
GRUN="$GUEST_DIR/runs/latest"
conf_get() { awk -F= -v k="$1" '$1 == k { print $2 }' "$RUN_DIR/platoon.conf"; }
LIMIT=$(awk -v a="$(conf_get run.start_wait_s)" -v b="$(conf_get run.warmup_s)" \
            -v c="$(conf_get run.duration_s)" -v d="$(conf_get run.tail_s)" \
            'BEGIN { printf "%d", a + b + c + d + 30 }')

"$ROOT/scripts/qnx_ctl.sh" stop
groot "rm -rf $GRUN && mkdir -p $GRUN && chown 810:810 $GRUN && chmod 2775 $GRUN"
gput "$GUEST_DIR" "$RUN_DIR/platoon.conf"
gput "$GRUN" "$RUN_DIR/scenario.csv"
groot "chmod 644 $GUEST_DIR/platoon.conf $GRUN/scenario.csv"

"$ROOT/scripts/qnx_ctl.sh" start > /dev/null
n=0
for f in "${FAULTS[@]+"${FAULTS[@]}"}"; do
  n=$((n + 1))
  # Only the fault line goes into the background, with all its output redirected, so
  # the ssh returns at once. ("cd DIR && line &" would put the cd in the background
  # with it, in a shell that keeps the session's output open until the line ends, and
  # the next fault line would start only then.)
  groot "cd $GUEST_DIR || exit 1; nohup sh -c $(printf '%q' "$f") > $GRUN/fault$n.log 2>&1 < /dev/null &"
done

t0=$(date +%s)
until groot "test -f $GRUN/done" 2>/dev/null; do
  if [ $(( $(date +%s) - t0 )) -gt "$LIMIT" ]; then
    echo "qnx_run: no 'done' after $LIMIT s; the guest's status:" >&2
    groot "$GUEST_DIR/bin/platoonctl status; tail -n 20 $GUEST_DIR/platoon.log" >&2 || true
    "$ROOT/scripts/qnx_ctl.sh" stop
    exit 1
  fi
  sleep 3
done
"$ROOT/scripts/qnx_ctl.sh" stop
groot "cp $GUEST_DIR/platoon.log $GRUN/guest.log 2>/dev/null; tar -cf - -C $GRUN ." |
  tar -xf - -C "$RUN_DIR"
echo "qnx_run: $(cat "$RUN_DIR/done" | tr '\n' ' ')"
