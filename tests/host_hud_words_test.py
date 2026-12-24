#!/usr/bin/env python3
"""Host test: the Game Boy map HUD word against the list row, and the D1 block pick (B543 + B546 HUD fix round).

Builds tests/host_hud_words_test.c twice (Gen 1 includes the real source/pdna_gbmap.c, Gen 2 the real source/pdna_gbmap2.c), runs
both over the corpus (Red, Yellow, Gold, Crystal; skipped, loudly, when the corpus is absent), then proves the test can fail:
each mutant edits ONE line of the real source in a private copy of the tree and the test must go RED.
  R4 Gen-2 probe reads object 0 | R5 Gen-2 probe with Crystal and Gold swapped | R6 Gen-2 flag test inverted
  D1 gbmk_at / gbmk2_at back to first-wins | D2 the word dropped when it does not fit
  (R1 and R8 are source pins in host_b546_sites_test.py.)
Usage: host_hud_words_test.py [--no-mutants]"""
import os, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import pdna_paths  # noqa: E402

ROMS = str(pdna_paths.roms_dir())
CORE = """fused_gb pdna_romver gb_maplist1 gb_maplist2 gb_mlkeys gb_rel1 gb_flags_rw rom_gbmap rom_gbmap2 rom_gbtown rom_gbjoin gb_shapescan rom_script rom_map rom_trainer
rom_maplist rom_gift obj_group obj_role data_tables gen3_flags gen3_items gb_bag gb_item_names gb_fields gb_flags gb_session gb_edit
gen1_save gen1_write gen2_save gen2_write item_map_g2g3 item_map_g1g2 gen3_to_gb gb_sidecar bank_cell gen3_edit gen3_mon gen3_box
gen3_save gen3_daycare""".split()
LINK = ["-Wl,-undefined,dynamic_lookup"] if sys.platform == "darwin" else ["-Wl,--unresolved-symbols=ignore-all"]

# (name, file, old text, new text, gen it must turn RED)
MUT = [
    ("R4 probe reads object 0", "pdna_gbmap2.c", "rgm2_script_trainer(&st->g, &ev, m->i,", "rgm2_script_trainer(&st->g, &ev, 0,", 2),
    ("R5 probe Crystal/Gold swapped", "pdna_gbmap2.c", "game == GBF_G_CRYSTAL, &f2, &tg, &ti, &story)", "game != GBF_G_CRYSTAL, &f2, &tg, &ti, &story)", 2),
    ("R6 flag test inverted", "pdna_gbmap2.c", "return flag < (uint16_t)GBML2_FLAGS && gbfl_get(s, game, flag);", "return flag < (uint16_t)GBML2_FLAGS && !gbfl_get(s, game, flag);", 2),
    ("D1 Gen 1 first-wins again", "pdna_gbmap.c", "(gbmk_drawn(m) ? 0 : 1);", "0;", 1),
    ("D1 Gen 2 first-wins again", "pdna_gbmap2.c", "(gbmk2_drawn(m) ? 0 : 2)", "0", 2),
    ("D2 word dropped when too long", "pdna_gbmap.c", "if (strlen(a) + 1u + strlen(w) > GBMK_HUD_W) { siprintf(t, \"%u-%u\", (unsigned)m->arg, (unsigned)m->aux); gbmk_cpy(a, t); }",
     "if (strlen(a) + 1u + strlen(w) > GBMK_HUD_W) { w[0] = 0; }", 1),
]


def build(gen, tree, out):
    src = [str(tree / "source" / (c + ".c")) for c in CORE]
    cmd = ["cc", "-std=c11", "-O1", "-w", "-DFUSED_GB_TEST", f"-DHUD_GEN={gen}", '-DPDNA_ROMS="' + ROMS + '"', "-I", str(ROOT / "tests/hudshim"), "-I", str(ROOT / "tests"),
           "-I", str(tree / "source"), "-I", str(tree / "lib"), str(tree / "tests/host_hud_words_test.c")] + src + LINK + ["-o", str(out)]
    r = subprocess.run(cmd, capture_output=True, text=True, cwd=str(tree))
    if r.returncode:
        print(r.stderr[-1500:])
    return r.returncode == 0


def run(exe, tree):
    r = subprocess.run([str(exe)], capture_output=True, text=True, cwd=str(tree))
    return r.returncode, r.stdout


def main():
    fails = 0
    with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp") if (ROOT / "tmp").is_dir() else None) as td:
        td = Path(td)
        for gen in (1, 2):
            if not build(gen, ROOT, td / f"g{gen}"):
                print(f"FAIL: gen {gen} build"); return 1
            rc, out = run(td / f"g{gen}", ROOT)
            print(out.strip().splitlines()[-1] if out.strip() else "(no output)")
            if rc:
                print(out[-2500:]); fails += 1
        if "--no-mutants" not in sys.argv:
            for name, fn, old, new, gen in MUT:
                tree = td / "mt"
                if tree.exists():
                    shutil.rmtree(tree)
                (tree / "source").mkdir(parents=True)
                for p in (ROOT / "source").iterdir():   # files are copied, never linked
                    if p.is_file():
                        shutil.copy2(p, tree / "source" / p.name)
                shutil.copytree(ROOT / "lib", tree / "lib") if (ROOT / "lib").is_dir() else None
                (tree / "tests").mkdir()
                shutil.copy2(ROOT / "tests/host_hud_words_test.c", tree / "tests/host_hud_words_test.c")   # its #include "../source/.." must see the mutant
                f = tree / "source" / fn
                t = f.read_text()
                if t.count(old) != 1:
                    print(f"FAIL mutant {name}: target occurs {t.count(old)} times"); fails += 1; continue
                f.write_text(t.replace(old, new))
                if not build(gen, tree, td / "mut"):
                    print(f"FAIL mutant {name}: does not build"); fails += 1; continue
                rc, _ = run(td / "mut", tree)
                ok = rc != 0
                print(f"  mutant {name} -> {'RED' if ok else 'SURVIVES'}")
                fails += 0 if ok else 1
    print(f"host_hud_words_test: {'FAIL' if fails else 'ok'} ({fails} failed)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
