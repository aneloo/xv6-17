#!/usr/bin/env bash

set -euo pipefail
if [[ $# != 1 || ! -f "$1" ]]; then
  echo "Укажи путь к архиву исходной xv6" >&2
  exit 2
fi
archive=$(realpath "$1")
cd "$(dirname "$0")/.."
mkdir -p results
logdir=$(mktemp -d "$PWD/results/baseline-XXXXXX")
res=$(mktemp -d)
trap 'rm -rf -- "$res"' EXIT
tar -xzf "$archive" -C "$res"
cp user/aslrprobe.c "$res/user/"
python3 - "$res/Makefile" <<'PY'
import sys,pathlib
p=pathlib.Path(sys.argv[1]);s=p.read_text()
p.write_text(s.replace('$U/_cat\\', '$U/_aslrprobe\\\n\t$U/_cat\\'))
PY
(cd "$res" && make -j"$(nproc)" TOOLPREFIX=riscv64-linux-gnu- kernel/kernel fs.img)
python3 - "$res" "$logdir" <<'PY'
import subprocess,sys,pathlib,time,os,selectors,re
root=pathlib.Path(sys.argv[1])
cmd="qemu-system-riscv64 -machine virt -bios none -kernel kernel/kernel -m 128M -smp 3 -nographic -snapshot -global virtio-mmio.force-legacy=false -drive file=fs.img,if=none,format=raw,id=x0 -device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0".split()
q=subprocess.Popen(cmd,cwd=root,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
sel=selectors.DefaultSelector();sel.register(q.stdout,selectors.EVENT_READ)
def prompt(log):
    data=bytearray();deadline=time.monotonic()+90
    while not data.endswith(b"$ "):
        if time.monotonic()>deadline:raise TimeoutError("baseline prompt")
        if not sel.select(1):continue
        b=os.read(q.stdout.fileno(),65536)
        if not b:raise RuntimeError("QEMU exited")
        data.extend(b);log.write(b);log.flush()
    return bytes(data)
try:
    with (pathlib.Path(sys.argv[2])/"console.log").open("wb") as log:
        prompt(log); samples=[]
        for i in range(16):
            q.stdin.write(b"aslrprobe\n");q.stdin.flush()
            samples.append(re.search(rb"SAMPLE [^\r\n]+",prompt(log)).group())
        assert len(set(samples))==1
        print("Контрольные адреса совпали", sys.argv[2])
finally:q.terminate();q.wait()
PY
