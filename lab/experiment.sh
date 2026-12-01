#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
out="results/$(date -u +%Y%m%dT%H%M%SZ)"
mkdir -p "$out"
{ uname -a; cat /etc/os-release; riscv64-linux-gnu-gcc --version; riscv64-linux-gnu-ld --version; qemu-system-riscv64 --version; } > "$out/environment.txt"
for mode in 0 3 4 5 2 1; do
  bash lab/build.sh "$mode" > "$out/build-$mode.log" 2>&1
  sha256sum fs.img kernel/kernel user/_aslrprobe user/_probehi > "$out/sha-$mode.txt"
  readelf -hlrdW user/_probehi > "$out/elf-$mode.txt"
  if [[ $mode = 1 ]]; then
    for boot in 1 2 3; do
      extra=()
      if [[ $boot = 1 ]]; then extra+=(--regression); fi
      python3 lab/run.py "$out/random-$boot" --mode 1 --count 256 "${extra[@]}"
    done
  else
    python3 lab/run.py "$out/mode-$mode" --mode "$mode" --count 8
  fi
done
python3 lab/compare.py "$out"
echo "$out"
