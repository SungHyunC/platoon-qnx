#!/usr/bin/env bash
# Shared settings for the QNX guest scripts. Source it, do not run it.
# (Reused from SpotOn's scripts/qnx_env.sh, same author, with Platoon's names.)
#
# Local overrides go in .platoon.env at the repository root (not committed), e.g.
#   QNX_IMAGE_DIR=$HOME/qnx-platoon/qemu     a copy of the image, for a second guest
#   PLATOON_GUEST_MAC=52:54:00:9c:70:01      ... which then needs a MAC of its own
#   PLATOON_GUEST_IP=192.168.122.57
#   PLATOON_NET=user                         QEMU user-mode network instead of the bridge
#   PLATOON_GUEST_SSH_PORT=2223              ... with the guest's SSH on this local port
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[ -f "$ROOT/.platoon.env" ] && . "$ROOT/.platoon.env"

QNX_SDP="${QNX_SDP:-$HOME/qnx800}"
QNX_IMAGE_DIR="${QNX_IMAGE_DIR:-$QNX_SDP/images/qemu/qemu}"
# The quick start image does not allow root logins over SSH. Its normal user (qnxuser,
# password qnxuser) may use sudo without a password, so the scripts log in as that user
# and run the root steps (starting the Platoon processes, which attach their path names
# as root and then drop to their own IDs) with sudo. The image itself is not changed.
GUEST_USER="${PLATOON_GUEST_USER:-qnxuser}"
GUEST_PASS="${PLATOON_GUEST_PASS:-$GUEST_USER}"      # QNX images: password = user name
GUEST_DIR="${PLATOON_GUEST_DIR:-/data/platoon}"
PLATOON_NET="${PLATOON_NET:-bridge}"
GUEST_SSH_PORT="${PLATOON_GUEST_SSH_PORT:-$([ "$PLATOON_NET" = user ] && echo 2223 || echo 22)}"
SSH_OPTS=(-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR
          -o ConnectTimeout=5 -p "$GUEST_SSH_PORT")

guest_ip() {
  if [ -n "${PLATOON_GUEST_IP:-}" ]; then echo "$PLATOON_GUEST_IP"
  elif [ -f "$ROOT/.guest_ip" ]; then cat "$ROOT/.guest_ip"
  else echo "guest IP unknown: run scripts/run_qnx_vm.sh ip, or set PLATOON_GUEST_IP" >&2; return 1
  fi
}

# gssh <command line>: run a command on the guest as $GUEST_USER. Uses sshpass when it
# is installed, otherwise plain ssh (your own key in the user's authorized_keys, or a
# prompt).
gssh() {
  local ip; ip="$(guest_ip)" || return 1
  if command -v sshpass >/dev/null; then
    sshpass -p "$GUEST_PASS" ssh "${SSH_OPTS[@]}" "$GUEST_USER@$ip" "$@"
  else
    ssh "${SSH_OPTS[@]}" "$GUEST_USER@$ip" "$@"
  fi
}

# groot <command line>: run a shell command line on the guest as root. Standard input
# is passed through, so "tar ... | groot 'tar -xf - -C DIR'" works.
groot() { gssh "sudo -n sh -c $(printf '%q' "$*")"; }

# gput <guest_dir> <local_file...>: copy files into a directory on the guest, owned by
# root.
gput() {
  local dest="$1" f args=()
  shift
  for f in "$@"; do args+=(-C "$(dirname "$f")" "$(basename "$f")"); done
  tar -cf - --format=ustar --owner=0 --group=0 --mode=u+rw,go-w "${args[@]}" |
    groot "mkdir -p $dest && tar -xmf - -C $dest"
}
