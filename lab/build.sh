#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mode=${1:-1}
[[ "$mode" =~ ^[0-5]$ ]]
export TOOLPREFIX=riscv64-linux-gnu-
export LC_ALL=C
make clean
make -j"$(nproc)" ASLR_MODE="$mode" kernel/kernel fs.img
for file in user/_*; do
  want=DYN
  [[ "$file" == user/_fixedprobe ]] && want=EXEC
  readelf -h "$file" | grep -q "Type:.*$want" || { echo "Неверный тип ELF $file"; exit 1; }
done
readelf -rW user/_aslrprobe | grep 'R_RISCV_RELATIVE'
readelf -lW user/_probehi | awk '$1=="LOAD" && !n++ {ok=($3 ~ /^0x0*10000$/)} END{exit !ok}'
