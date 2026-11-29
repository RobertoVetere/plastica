#!/usr/bin/env bash
# Builds a QNX OS 8.0 x86_64 QEMU image with Plastica started at boot.
# Requires the QNX SDP 8.0 environment (source <sdp>/qnxsdp-env.sh), `make -C qnx` and tools/make_assets.py done.
# usage: tools/qnx-image.sh [workdir]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
WORK="${1:-$ROOT/qnx/vm}"
BIN="$ROOT/qnx/build/x86_64"
ASSETS="$ROOT/build/assets"
for f in plastica-superd plastica-plantd plastica-inferd plastica-learnd plastica-guardiand plastica-ctl; do
  [ -x "$BIN/$f" ] || { echo "missing $BIN/$f: run make -C qnx" >&2; exit 1; }
done
for f in factory.model memory.cases stream.pack; do
  [ -f "$ASSETS/$f" ] || { echo "missing $ASSETS/$f: run python3 tools/make_assets.py" >&2; exit 1; }
done
mkdir -p "$WORK" && cd "$WORK"
[ -d local/snippets ] || mkqnximage --type=qemu --arch=x86_64 --noprompt --hostname=plastica --ssh-ident=none --build >/dev/null
{
  echo "# Plastica processes"
  for f in plastica-superd plastica-plantd plastica-inferd plastica-learnd plastica-guardiand plastica-ctl; do
    echo "[perms=0755] bin/$f=$BIN/$f"
  done
} > local/snippets/system_files.custom
cat > local/snippets/data_files.custom <<EOF2
[uid=0 gid=0 perms=0755 type=dir] plastica
[perms=0644] plastica/factory.model=$ASSETS/factory.model
[perms=0644] plastica/memory.cases=$ASSETS/memory.cases
[perms=0644] plastica/stream.pack=$ASSETS/stream.pack
EOF2
cat > local/snippets/post_start.custom <<'EOF2'
echo "---> Starting Plastica"
plastica-superd /system/bin &
EOF2
mkqnximage --type=qemu --arch=x86_64 --noprompt --hostname=plastica --ssh-ident=none --data-size=256 --build >/dev/null
echo "image ready in $WORK/output"
