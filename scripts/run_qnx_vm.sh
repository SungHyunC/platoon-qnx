#!/usr/bin/env bash
# Start, stop and find the QNX 8.0 guest (QEMU/KVM x86_64).
#
# The guest image is the QNX SDP 8.0 "Quick Start Target Image for QEMU" (QNX
# Software Center package com.qnx.qnx800.quickstart.qemu), unpacked with its
# unpack_qemu_image.sh into $QNX_IMAGE_DIR ("scripts/qnx_sdp_install.sh image" does
# both). No QNX file is part of this repository.
#
# "start" runs QEMU with the arguments that the SDP's own launcher uses for this image
# (mkqnximage --run, see $QNX_SDP/host/common/mkqnximage/qemu/runimage), with three
# differences:
#   - The guest gets no display device (Platoon needs none; the image default is an SDL
#     window with OpenGL).
#   - The number of virtual CPUs is PLATOON_GUEST_CPUS (default 4; the image default is 8).
#   - The CPU model is "host,+invtsc" (PLATOON_GUEST_CPU; the launcher uses "host"). With
#     an invariant TSC, QEMU tells the guest the frequency of the time stamp counter,
#     which is what the guest's clock counts. Without it the guest measures that
#     frequency at boot against an emulated timer that follows the host's steered
#     clock, and its clock is then off by as much as the host's clock was being
#     steered at that moment. "pidin info" shows the frequency the guest uses. On a
#     host without the feature QEMU prints a warning and starts anyway.
#   - The MAC address is PLATOON_GUEST_MAC if set (default: the image's own), so that a
#     copy of the image can run next to another guest on the same bridge.
#   - With PLATOON_NET=user the guest is not on the bridge but on QEMU's user-mode
#     network (its own DHCP server, no root needed on the host), and the guest's SSH
#     port is forwarded to 127.0.0.1:PLATOON_GUEST_SSH_PORT (default 2223). The platoon
#     itself talks only over the guest's loopback, so this changes nothing in a run.
# (Reused from SpotOn's scripts/run_qnx_vm.sh, same author.)
# The guest's serial console is written to $QNX_IMAGE_DIR/output/qemu.out.
# "start --desktop" calls "mkqnximage --run" unchanged instead.
#
# Usage: scripts/run_qnx_vm.sh start [--desktop] | stop | ip | status | console [lines]
#        scripts/run_qnx_vm.sh ssh [command line]      as the image's normal user
#        scripts/run_qnx_vm.sh root [command line]     as root (sudo)
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/qnx_env.sh"

BRIDGE="${PLATOON_BRIDGE:-virbr0}"
GUEST_CPUS="${PLATOON_GUEST_CPUS:-4}"
GUEST_CPU="${PLATOON_GUEST_CPU:-host,+invtsc}"

die() { echo "run_qnx_vm: $*" >&2; exit 1; }

need_image() {
  [ -f "$QNX_IMAGE_DIR/output/ifs.bin" ] && [ -f "$QNX_IMAGE_DIR/local/options" ] ||
    die "no guest image in $QNX_IMAGE_DIR (run: scripts/qnx_sdp_install.sh image)"
  cd "$QNX_IMAGE_DIR"
  # The image's own settings; we use OPT_MACADDR and OPT_RAM.
  # shellcheck disable=SC1091
  . local/options
  MAC="${PLATOON_GUEST_MAC:-$OPT_MACADDR}"
}

need_sdp() {
  [ -f "$QNX_SDP/qnxsdp-env.sh" ] || die "QNX SDP 8.0 not found in $QNX_SDP"
  # shellcheck disable=SC1091
  set +u; . "$QNX_SDP/qnxsdp-env.sh" >/dev/null; set -u
}

running() { [ -f output/qemu.pid ] && kill -0 "$(cat output/qemu.pid)" 2>/dev/null; }

# The guest gets its address from the DHCP server of the bridge (libvirt's dnsmasq).
# Look it up by MAC address, in the DHCP leases and in the neighbour table, and return
# it once it answers a ping.
find_ip() {
  local mac="${1,,}" tries="$2" ip
  if [ "$PLATOON_NET" = user ]; then
    # user-mode network: the guest is reachable only through the forwarded SSH port
    while [ "$tries" -gt 0 ]; do
      if PLATOON_GUEST_IP=127.0.0.1 gssh true >/dev/null 2>&1; then
        echo 127.0.0.1
        return 0
      fi
      sleep 1
      tries=$((tries - 1))
    done
    return 1
  fi
  while [ "$tries" -gt 0 ]; do
    ip="$(virsh -c qemu:///system net-dhcp-leases default --mac "$mac" 2>/dev/null |
          awk '$4 == "ipv4" { sub(/\/.*/, "", $5); print $5; exit }')" || true
    [ -n "$ip" ] ||
      ip="$(ip -4 neigh show dev "$BRIDGE" | awk -v m="$mac" 'tolower($3) == m { print $1; exit }')"
    if [ -n "$ip" ] && ping -c 1 -W 1 "$ip" >/dev/null 2>&1; then
      echo "$ip"
      return 0
    fi
    sleep 1
    tries=$((tries - 1))
  done
  return 1
}

case "${1:-}" in
  start)
    need_image
    [ -w /dev/kvm ] || die "/dev/kvm is missing or not writable: KVM is required (kvm group)"
    if [ "$PLATOON_NET" = user ]; then
      NETDEV="user,id=net0,hostfwd=tcp:127.0.0.1:$GUEST_SSH_PORT-:22"
    else
      ip link show "$BRIDGE" >/dev/null 2>&1 ||
        die "no bridge $BRIDGE (with libvirt: virsh -c qemu:///system net-start default)"
      grep -qs "^allow $BRIDGE" /etc/qemu/bridge.conf ||
        die "/etc/qemu/bridge.conf has no 'allow $BRIDGE' line (needed by qemu-bridge-helper)"
      NETDEV="bridge,br=$BRIDGE,id=net0"
    fi
    if running; then
      echo "guest already running (QEMU pid $(cat output/qemu.pid))"
    elif [ "${2:-}" = "--desktop" ]; then
      need_sdp
      mkqnximage --run=-h
    else
      rm -f output/qemu.out
      qemu-system-x86_64 \
        -smp "$GUEST_CPUS" --enable-kvm --cpu "$GUEST_CPU" -m "${PLATOON_GUEST_RAM:-$OPT_RAM}" \
        -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 \
        -netdev "$NETDEV" \
        -device "virtio-net-pci,netdev=net0,mac=$MAC" \
        -kernel output/ifs.bin \
        -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 \
        -vga none -display none -monitor none -serial file:output/qemu.out \
        -pidfile output/qemu.pid -daemonize
    fi
    if ! ip="$(find_ip "$MAC" "${PLATOON_BOOT_WAIT_S:-120}")"; then
      echo "the guest did not get an address; last lines of its console:" >&2
      tail -n 20 output/qemu.out >&2 || true
      exit 1
    fi
    echo "$ip" > "$ROOT/.guest_ip"
    echo "QNX guest running at $ip (QEMU pid $(cat output/qemu.pid), $GUEST_CPUS CPUs, MAC $MAC)"
    ;;
  stop)
    need_image
    if running; then
      groot sync 2>/dev/null || true       # the SDP launcher also just ends QEMU
      kill "$(cat output/qemu.pid)"
      echo "guest stopped"
    else
      echo "guest not running"
    fi
    rm -f output/qemu.pid
    ;;
  ip)
    need_image
    running || die "guest not running"
    ip="$(find_ip "$MAC" 30)" || die "guest address not found"
    echo "$ip" | tee "$ROOT/.guest_ip"
    ;;
  status)
    need_image
    if running; then echo "QEMU pid $(cat output/qemu.pid)"; else echo "guest not running"; exit 1; fi
    groot 'uname -a; pidin info'
    ;;
  console)
    need_image
    tail -n "${2:-40}" output/qemu.out
    ;;
  ssh)
    shift
    gssh "$@"
    ;;
  root)
    shift
    groot "$@"
    ;;
  *)
    echo "usage: $0 start [--desktop] | stop | ip | status | console [lines] | ssh|root [command line]" >&2
    exit 1
    ;;
esac
