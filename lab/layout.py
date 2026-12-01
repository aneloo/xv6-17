import pathlib, re
_src = (pathlib.Path(__file__).resolve().parent.parent / "kernel" / "aslr.c").read_text()
def _table(name):
    return tuple(int(x) for x in re.search(name + r"\[\] = \{([^}]*)\}", _src)[1].split(","))
BITS = _table("reach_bits")
FLOOR, HEAP_FLOOR = _table("floor_pages")
SPAN = tuple(1 << b for b in BITS)
TRAPFRAME = (1 << 38) - 2 * 4096
