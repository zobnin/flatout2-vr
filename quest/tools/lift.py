#!/usr/bin/env python3
"""Build the locally generated guest sources using the port's original lift scripts."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[2]
work = root / "work"
scripts = root / "scripts"
pc = work / "lifter"
gen = work / "gen"
game = work / "gamedata"
exe = game / "FlatOut2.exe"
dll = game / "d3dx9_30.dll"
os.environ["PCRECOMP"] = str(pc)


def run(script, *args, **kwargs):
    return subprocess.run([sys.executable, "-I", "-u", scripts / script, *args],
                          check=True, **kwargs)


def generate(module):
    is_dll = module == dll
    folder = work / ("d3dx" if is_dll else "flatout")
    folder.mkdir(exist_ok=True)
    source = folder / dll.name if is_dll else exe
    if is_dll:
        run("prepare_module.py", dll, "0x00A00000", source, folder / "reloc_seeds.json")
    else:
        for tool, name in [("vtable_scan", "vtable"), ("rtti", "rtti")]:
            run(pc / "tools/cpp" / (tool + ".py"), exe, "--seeds", folder / (name + "_seeds.json"))
        run("reloc_seeds.py", exe, folder / "reloc_seeds.json")
    cat = folder / "catalog.json"
    previous = None
    for _ in range(4):
        run("merge_seeds.py", folder)
        seeds = folder / "seeds_all.json"
        if previous == seeds.read_bytes():
            break
        previous = seeds.read_bytes()
        run("run_lift.py", "catalog", source, seeds, cat, *(["--module"] if is_dll else []))
        run("jump_table_seeds.py", source, cat, folder / "jumptable_seeds.json")
    prefix = "d3dx_" if is_dll else ""
    if is_dll:
        filtered = folder / "reachable.json"
        run("reachable_filter.py", exe, source, cat, filtered)
        cat = filtered
    else:
        run("sled_seeds.py", exe, cat)
        run("data_pointer_rescue.py", exe, cat)
    hooks = [] if is_dll else ["--extra-hooks", root / "quest/tools/hooks.txt"]
    run("run_lift.py", "lift", source, cat, gen, "--prefix", prefix, "--split", "200", *hooks)
    stats = json.loads((gen / (prefix + "lift_stats.json")).read_text())
    if stats["lift_failures"]:
        raise RuntimeError(f"{module.name}: {stats['failures'][:3]}")


if __name__ == "__main__":
    for path, accepted in [(exe, {"40078c35de1366488d7c3dc761008cd4", "1f8cae2b47276ca134750ba438aa35ca"}),
                           (dll, {"e415862612e65f10d7d888443ecd7594"})]:
        if hashlib.md5(path.read_bytes()).hexdigest() not in accepted:
            sys.exit(f"Unsupported build of {path.name}. Check quest/README.md.")
    gen.mkdir(exist_ok=True)
    run("make_exe_profile.py", exe, gen / "fo2_exe_profile.h")
    with ThreadPoolExecutor(2) as pool:
        list(pool.map(generate, [dll, exe]))
    run("make_text_tables.py", exe, gen, gen / "fo2_text_tables.h")
    info = gen / "nfs_lw_info.json"
    run("lw/annotate.py", "strip", gen)
    run("lw/analyze.py", gen, info)
    run("lw/annotate.py", "apply", gen, info)
    run("lw/annotate.py", "header", gen, info, gen / "nfs_lw.h")
    run("x87float.py", gen, info, root / "config/x87_float.txt")
