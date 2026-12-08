#!/usr/bin/env bash
# Build the QNX programs and copy them and the SLM file to the guest.
#
# Usage: scripts/deploy_qnx.sh [guest_ip]      (default: the IP found by run_qnx_vm.sh)
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/qnx_env.sh"
[ $# -ge 1 ] && export PLATOON_GUEST_IP="$1"
IP="$(guest_ip)"
OUT="$ROOT/qnx/build"

[ -f "$QNX_SDP/qnxsdp-env.sh" ] || { echo "QNX SDP 8.0 not found in $QNX_SDP" >&2; exit 1; }
# shellcheck disable=SC1091
(set +u; . "$QNX_SDP/qnxsdp-env.sh" >/dev/null; make -C "$ROOT/qnx")

gput "$GUEST_DIR/bin" "$OUT/world" "$OUT/truck" "$OUT/v2vlink" "$OUT/predictor" \
     "$OUT/platoonctl" "$OUT/cpuhog" "$OUT/replytimeout"
gput "$GUEST_DIR" "$ROOT/qnx/slm/platoon-slm.xml"
# runs/: written by the processes of group 810 (pdev.h), new files keep the group
groot "chmod 755 $GUEST_DIR/bin/*; chmod 644 $GUEST_DIR/platoon-slm.xml
       mkdir -p $GUEST_DIR/runs && chown 0:810 $GUEST_DIR/runs && chmod 2775 $GUEST_DIR/runs
       sync; ls -l $GUEST_DIR $GUEST_DIR/bin"
echo "deployed to $IP:$GUEST_DIR"
