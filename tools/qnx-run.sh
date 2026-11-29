#!/usr/bin/env bash
# Boots the Plastica QNX image in QEMU, headless. Uses KVM when available (needed for credible timing).
# TCP 7777 (telemetry + commands) is forwarded from the host to QNX.
# usage: tools/qnx-run.sh [workdir]   console: <workdir>/output/console.log   stop: kill $(cat <workdir>/output/qemu.pid)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
WORK="${1:-$ROOT/qnx/vm}"
cd "$WORK"
ACCEL=(-cpu max)
if [ -w /dev/kvm ]; then ACCEL=(-enable-kvm -cpu host); fi
rm -f output/console.log
qemu-system-x86_64 "${ACCEL[@]}" -smp "${QNX_CPUS:-2}" -m 1G \
  -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 \
  -netdev user,id=net0,hostfwd=tcp::${PLASTICA_PORT:-7777}-:7777 \
  -device virtio-net-pci,netdev=net0 \
  -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 \
  -kernel output/ifs.bin -serial file:output/console.log -display none \
  -pidfile output/qemu.pid -daemonize
echo "QNX booting (accel: ${ACCEL[*]}); console: $WORK/output/console.log"
