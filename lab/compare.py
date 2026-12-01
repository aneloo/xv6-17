"""Compare deterministic interventions on the same binary."""
import csv, hashlib, pathlib, sys
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parent))
from layout import SPAN
root=pathlib.Path(sys.argv[1])
def row(m):
    with (root/f"mode-{m}"/"samples.csv").open() as f:
        return {k:int(v) for k,v in next(csv.DictReader(f)).items()}
a=row(0)
for m in (2,3,4,5):
    b=row(m)
    assert b["code"]-a["code"]==((SPAN[0]-1)*4096 if m in (2,3) else 0)
    assert b["stack_slot"]-a["stack_slot"]==(SPAN[2]-1 if m in (2,4) else 0)
    assert b["heap_slot"]-a["heap_slot"]==(SPAN[1]-1 if m in (2,5) else 0)
    assert b["local"]-a["local"]==(-(SPAN[2]-1)*4096 if m in (2,4) else 0)
    assert b["brk"]-a["brk"]==((SPAN[1]-1)*4096 if m in (2,5) else 0)
print("Сдвиги образа стека и кучи проверены")
