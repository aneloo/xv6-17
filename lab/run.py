"""Run in the Ubuntu guest, from the repository root, after building fs.img."""
import argparse, csv, os, pathlib, re, selectors, subprocess, sys, time
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parent))
from layout import FLOOR, HEAP_FLOOR, SPAN, TRAPFRAME
p=argparse.ArgumentParser()
p.add_argument("out",type=pathlib.Path)
p.add_argument("--count",default=256,type=int)
p.add_argument("--mode",type=int,required=True,choices=range(6))
p.add_argument("--regression",action="store_true")
a=p.parse_args()
a.out.mkdir(parents=True,exist_ok=False)
cmd=["qemu-system-riscv64","-machine","virt","-bios","none","-kernel","kernel/kernel",
     "-m","128M","-smp","3","-nographic","-no-reboot","-snapshot",
     "-global","virtio-mmio.force-legacy=false","-drive","file=fs.img,if=none,format=raw,id=x0",
     "-device","virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0"]
q=subprocess.Popen(cmd,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
sel=selectors.DefaultSelector()
sel.register(q.stdout,selectors.EVENT_READ)
def prompt(timeout):
    buf=bytearray()
    until=time.monotonic()+timeout
    while time.monotonic()<until:
        if not sel.select(1): continue
        data=os.read(q.stdout.fileno(),65536)
        if not data: raise RuntimeError("QEMU exited")
        log.write(data);log.flush();buf.extend(data)
        if b"panic:" in buf[-1500:]: raise RuntimeError("kernel panic")
        if buf.endswith(b"$ "): return buf.decode(errors="replace").replace("\r","")
    raise TimeoutError("shell prompt missing; see console.log")
def send(s):
    q.stdin.write((s+"\n").encode());q.stdin.flush()
try:
    with (a.out/"console.log").open("wb") as log:
        prompt(90)
        send("aslrtest "+str(a.count))
        output=prompt(max(180,a.count*3))
        if "Проверки ASLR пройдены" not in output.splitlines() or "Ошибка ASLR" in output:
            print(output, end="", flush=True)
            raise AssertionError(f"Проверка ASLR не прошла смотри {a.out / 'console.log'}")
        for specimen,block,linkbase in (("probehi",output.split("SERIES\n")[0],0x10000),
                                        ("aslrprobe",output.split("SERIES\n")[1],0)):
            syms=subprocess.check_output(["riscv64-linux-gnu-nm","-n","user/_"+specimen],text=True)
            def sym(name):
                return int(re.search(r"^([0-9a-fA-F]+) . "+name+r"$",syms,re.M)[1],16)
            matches=re.findall(r"^SAMPLE (.+)$",block,re.M)
            assert matches
            for sample in matches:
                code,data,end,local,brk=map(lambda x:int(x,16),sample.split())
                bias=code-sym("plus")
                assert data==bias+sym("marker") and end==bias+sym("end")
                base=linkbase+bias
                assert base%4096==0 and FLOOR+1<=base//4096<=FLOOR+SPAN[0]
                if a.mode!=1: assert base//4096==(FLOOR+SPAN[0] if a.mode in (2,3) else FLOOR+1)
        fsyms=subprocess.check_output(["riscv64-linux-gnu-nm","-n","user/_fixedprobe"],text=True)
        def fsym(name):
            return int(re.search(r"^([0-9a-fA-F]+) . "+name+r"$",fsyms,re.M)[1],16)
        fixed=re.findall(r"^FIXED (.+)$",output.split("SERIES\n")[0],re.M)
        assert len(fixed)==2,"fixedprobe runs"
        for line in fixed:
            code,data,end,local,brk=map(lambda x:int(x,16),line.split())
            assert (code,data,end)==(fsym("plus"),fsym("marker"),fsym("end")),"ET_EXEC moved"
            assert 1<=(TRAPFRAME-(local&-4096)-4096)//4096<=SPAN[2]
            assert 1<=brk//4096-1-HEAP_FLOOR<=SPAN[1]
        series=output.split("SERIES\n",1)[1]
        rows=[]
        for m in re.finditer(r"^SAMPLE (.+)$",series,re.M):
            code,data,end,local,brk=map(lambda x:int(x,16),m[1].split())

            stack_lo=local & -4096
            rows.append((code,data,end,local,brk,(TRAPFRAME-stack_lo-4096)//4096,
                         brk//4096-1-HEAP_FLOOR))
        assert len(rows)==a.count,"sample count"
        with (a.out/"samples.csv").open("w",newline="") as f:
            w=csv.writer(f);w.writerow("code data image_end local brk stack_slot heap_slot".split())
            w.writerows(rows)
        for col,top in ((5,SPAN[2]),(6,SPAN[1])): assert all(1<=r[col]<=top for r in rows)
        assert len({r[1]-r[0] for r in rows})==1
        if a.mode!=1:
            assert len(set(rows))==1
            assert rows[0][5:7]==(SPAN[2] if a.mode in (2,4) else 1,SPAN[1] if a.mode in (2,5) else 1)
        elif a.count>=32:
            assert all(len({r[c] for r in rows})>1 for c in (0,5,6))
        print("Запусков", len(rows), "разных позиций код стек куча",
              *(len({r[c] for r in rows}) for c in (0,5,6)))
        if a.regression:
            send("usertests")
            regression_output = prompt(3600)
            if "ALL TESTS PASSED" not in regression_output:
                print(regression_output, flush=True)
                raise AssertionError(f"usertests failed; see {a.out / 'console.log'}")
finally:
    q.terminate()
    try: q.wait(5)
    except subprocess.TimeoutExpired: q.kill();q.wait()
