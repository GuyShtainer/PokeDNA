#!/usr/bin/env python3
"""P452 lane B VSD scenarios (test-only vehicle: delta-artless + tools/perf_vsd/regsd_vehicle.patch + the P452-B flips).

  d1     the D1 re-offer: prompt shown, B stores icdecl=1, never asked again (second open AND a reboot), Yes extracts,
         the second open keeps the ROM open ("kept open") and shows the same art
  reg    B2 pin: registering a DIFFERENT ROM file for the same game must NOT take the skip ("streaming from SD <new>");
         P452-C D-1: the registration's extract confirm answered B stores NO icdecl line (the stored "no" is the save-open
         offer's alone), the same power-on does not ask a second time (offered), and a reboot shows the re-offer

usage: p452b_vsd.py {d1|reg} --vehicle X.gba --elf X.elf [--out DIR] ; exit 0 only when every check holds.
Every check is a line `CHECK ok|FAIL <what>`; PNGs land in --out with a per-tap trace in trace.txt."""
import argparse, os, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import gb_shots as gs            # noqa: E402
import perf_parity as pp         # noqa: E402
import perf_vsd as pv            # noqa: E402

BIG = gs.BIG_SETTLE
FAILS = []
TRACE = []


def check(ok, what):
    print(("CHECK ok   " if ok else "CHECK FAIL ") + what)
    if not ok:
        FAILS.append(what)


class Env:
    def __init__(self, a):
        self.a = a
        self.out = Path(a.out); self.out.mkdir(parents=True, exist_ok=True)
        self.work = Path(tempfile.mkdtemp(prefix="p452b_"))
        self.core, self.imod, self.lines = pp.load_mgba_capturing(os.environ["PDNA_MGBA_VENDOR"])
        self.vbin = gs._vsd_img_bin()
        self.syms = pv.nm_syms(Path(a.elf), ("perf_sd", "emu_fr", "emu_fb", "emu_fs"))
        roms = Path(os.environ["PDNA_ROMS"])
        self.rom = (roms / "Emerald.gba").read_bytes()
        self.fused = self.work / "f.gba"
        r = subprocess.run([sys.executable, str(ROOT / "tools" / "fuse_sav.py"), a.vehicle, str(roms / "Emerald.sav"),
                            "-o", str(self.fused)], capture_output=True, text=True)
        if r.returncode:
            sys.exit("fuse_sav failed " + r.stderr[-300:])

    def image(self, name, cfg, extra=None):
        files = {"/Emerald.gba": self.rom, "/PokeDNA/config.cfg": cfg}
        files.update(extra or {})
        img = self.work / (name + ".img")
        pv.build_img(self.vbin, img, files)
        return img

    def boot(self, img, tag):
        n0 = len(self.lines)
        rig = pv.Rig(self.core, self.imod, self.lines, self.fused, img, self.syms, tag)
        rig.quiet(idle=300)
        rig.n0 = n0
        return rig

    def loglines(self, rig):
        return [l for l in self.lines[rig.n0:] if not l.startswith(("SWI", "Write to GPIO"))]

    def shot(self, rig, name, caption, claim=None, absent=None):
        rig.s.out_dir = self.out
        rig.s.prefix = rig.s.prefix or ""
        p = rig.s.shot(name, caption, allow_same=True, claim=claim, claim_absent=absent)
        if rig.s.any_claim_failed:
            check(False, f"{name}: claim failed")
        return p

    def tap(self, rig, key, note, settle=BIG):
        TRACE.append(f"{rig.s.prefix}{key:6s} {note}")
        rig.key(key, settle); rig.quiet()

    def cfg_of(self, rig):
        rig.s.vsd_flush()
        return pv.fatget(Path(rig.s.vsd.image_path) if hasattr(rig.s.vsd, "image_path") else rig.img, "POKEDNA/CONFIG.CFG").decode("latin1")


def prompt_up(env, rig):
    return any("Extract art from ROM" in l for l in env.loglines(rig))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("scenario", choices=("d1", "reg"))
    ap.add_argument("--vehicle", required=True); ap.add_argument("--elf", required=True)
    ap.add_argument("--out", default=str(ROOT / "tmp" / "shots-b"))
    a = ap.parse_args()
    env = Env(a)
    (globals()["scn_" + a.scenario])(env)
    (Path(a.out) / f"trace-{a.scenario}.txt").write_text("\n".join(TRACE) + "\n")
    print("RESULT", "FAIL" if FAILS else "OK", f"({len(FAILS)} failed)")
    return 1 if FAILS else 0


def scn_d1(env):
    img = env.image("d1", b"romem=/Emerald.gba\nanim=0\n")
    rig = env.boot(img, "d1a_"); rig.img = img
    env.shot(rig, "d1_01_prompt", "boot: save opens, ROM open, icons.bin absent -> the re-offer prompt",
             claim=["Extract art"])
    env.tap(rig, "B", "answer NO")
    env.shot(rig, "d1_02_no", "answered B: box grid, no extraction")
    rig.s.vsd_flush()
    cfg = pv.fatget(img, "POKEDNA/CONFIG.CFG").decode("latin1")
    check("icdecl=1" in cfg, "D1: the B answer is stored (icdecl=1 in config.cfg)")
    # second save open (B at the box grid re-enters view_save): must not ask again
    n0 = len(env.lines)
    env.tap(rig, "B", "second save open")
    env.shot(rig, "d1_03_second_open", "second save open: no prompt", absent=["Extract art"])
    check(any("kept open" in l for l in env.lines[n0:]), "second open ran (B2 kept the ROM open) and showed no prompt")
    # reboot on the same card
    rig2 = env.boot(img, "d1b_"); rig2.img = img
    env.shot(rig2, "d1_04_reboot", "reboot with icdecl=1: straight to the box grid (no prompt)", absent=["Extract art"])
    # fresh card, answer YES
    img2 = env.image("d1y", b"romem=/Emerald.gba\nanim=0\n")
    rig3 = env.boot(img2, "d1c_"); rig3.img = img2
    env.shot(rig3, "d1_05_prompt_again", "fresh card: the prompt", claim=["Extract art"])
    TRACE.append("A (hold 3 frames, as perf_vsd) answer YES")
    rig3.key("A", BIG)
    rig3.s.core.set_keys(raw=gs.KEY["A"]); rig3.s.run(3); rig3.s.core.set_keys(raw=0)
    rig3.quiet(idle=300, cap=120000)
    env.shot(rig3, "d1_06_yes", "answered YES: extraction result screen")
    env.tap(rig3, "A", "dismiss result")
    env.shot(rig3, "d1_07_art", "after extraction: the box grid with real art")
    n0 = len(env.lines)
    env.tap(rig3, "B", "second save open (same art)")
    env.shot(rig3, "d1_08_second_open_art", "second open: same real art, ROM kept open")
    check(any("kept open" in l for l in env.lines[n0:]), "B2: the second open kept the ROM open")
    rig3.s.vsd_flush()


def scn_reg(env):
    img = env.image("reg", b"romem=/Emerald.gba\nanim=0\nicdecl=1\n", {"/Emerald2.gba": env.rom})
    rig = env.boot(img, "rg_"); rig.img = img
    env.shot(rig, "rg_01_box", "boot with Emerald.gba registered, icdecl=1 (no prompt)", absent=["Extract art"])
    n0 = len(env.lines)
    env.tap(rig, "B", "second save open")
    check(any("kept open" in l for l in env.lines[n0:]), "reg: the second open with an unchanged ROM is skipped (kept open)")
    env.tap(rig, "START", "main menu")
    for i in range(int(os.environ.get("NDOWN", "20"))):
        TRACE.append(f"{rig.s.prefix}DOWN   menu row {i + 1}"); rig.key("DOWN")
    env.shot(rig, "rg_02_menu", "menu at settings row")
    env.tap(rig, "A", "open settings")
    env.shot(rig, "rg_03_settings", "settings")
    for i in range(int(os.environ.get("SDOWN", "3"))):
        TRACE.append(f"{rig.s.prefix}DOWN   settings row {i + 1}"); rig.key("DOWN")
    env.shot(rig, "rg_04_row", "settings row")
    env.tap(rig, "A", "Game ROM row -> menu")
    env.shot(rig, "rg_05_menu", "Game ROM menu")
    env.tap(rig, "A", "Change ROM -> picker")
    env.shot(rig, "rg_06_picker", "ROM picker")
    n1 = len(env.lines)
    env.tap(rig, "DOWN", "picker: Emerald.gba"); env.tap(rig, "DOWN", "picker: Emerald2.gba")
    env.tap(rig, "A", "pick Emerald2.gba -> registered")
    env.shot(rig, "rg_07_registered", "GAME ROM registered message")
    env.tap(rig, "A", "dismiss -> extract-now confirm")
    env.shot(rig, "rg_08_extract_confirm", "auto extract confirm after registering", claim=["Extract art"])
    env.tap(rig, "B", "decline (no forced wait)")
    reg = env.lines[n1:]
    check(any("streaming from SD /Emerald2.gba" in l for l in reg),
          "B2 pin: registering a DIFFERENT ROM file re-opens it (streaming from SD /Emerald2.gba), never 'kept open'")
    check(not any("kept open" in l for l in reg), "B2 pin: no skip was taken during the registration")
    # back out to the box grid and open the save again: the NEW registration is open and now skippable again
    env.tap(rig, "B", "leave settings"); env.tap(rig, "B", "leave menu")
    n2 = len(env.lines)
    env.tap(rig, "B", "second save open after registering")
    env.shot(rig, "rg_09_after", "save re-opened on the newly registered ROM: no second prompt in this power-on (D-1)",
             absent=["Extract art"])
    after = env.lines[n2:]
    check(not any("streaming from SD /Emerald.gba" in l for l in after), "B2 pin: the old path is never reopened")
    # P452-C D-1: the registration decline stored nothing, and the same power-on never asks twice
    rig.s.vsd_flush()
    cfg = pv.fatget(img, "POKEDNA/CONFIG.CFG").decode("latin1")
    check("icdecl" not in cfg, "D-1: a decline at the REGISTRATION confirm stores no icdecl line in config.cfg")
    check("romem=/Emerald2.gba" in cfg, "D-1: the new registration itself is in config.cfg (the card is the one we think)")
    # reboot on the same card
    rig2 = env.boot(img, "d1b_"); rig2.img = img
    env.shot(rig2, "d1_04_reboot", "reboot with icdecl=1: straight to the box grid (no prompt)", absent=["Extract art"])
    # fresh card, answer YES
    img2 = env.image("d1y", b"romem=/Emerald.gba\nanim=0\n")
    rig3 = env.boot(img2, "d1c_"); rig3.img = img2
    env.shot(rig3, "d1_05_prompt_again", "fresh card: the prompt", claim=["Extract art"])
    TRACE.append("A (hold 3 frames, as perf_vsd) answer YES")
    rig3.key("A", BIG)
    rig3.s.core.set_keys(raw=gs.KEY["A"]); rig3.s.run(3); rig3.s.core.set_keys(raw=0)
    rig3.quiet(idle=300, cap=120000)
    env.shot(rig3, "d1_06_yes", "answered YES: extraction result screen")
    env.tap(rig3, "A", "dismiss result")
    env.shot(rig3, "d1_07_art", "after extraction: the box grid with real art")
    n0 = len(env.lines)
    env.tap(rig3, "B", "second save open (same art)")
    env.shot(rig3, "d1_08_second_open_art", "second open: same real art, ROM kept open")
    check(any("kept open" in l for l in env.lines[n0:]), "B2: the second open kept the ROM open")
    rig3.s.vsd_flush()


def scn_reg(env):
    img = env.image("reg", b"romem=/Emerald.gba\nanim=0\nicdecl=1\n", {"/Emerald2.gba": env.rom})
    rig = env.boot(img, "rg_"); rig.img = img
    env.shot(rig, "rg_01_box", "boot with Emerald.gba registered, icdecl=1 (no prompt)", absent=["Extract art"])
    n0 = len(env.lines)
    env.tap(rig, "B", "second save open")
    check(any("kept open" in l for l in env.lines[n0:]), "reg: the second open with an unchanged ROM is skipped (kept open)")
    env.tap(rig, "START", "main menu")
    for i in range(int(os.environ.get("NDOWN", "20"))):
        TRACE.append(f"{rig.s.prefix}DOWN   menu row {i + 1}"); rig.key("DOWN")
    env.shot(rig, "rg_02_menu", "menu at settings row")
    env.tap(rig, "A", "open settings")
    env.shot(rig, "rg_03_settings", "settings")
    for i in range(int(os.environ.get("SDOWN", "3"))):
        TRACE.append(f"{rig.s.prefix}DOWN   settings row {i + 1}"); rig.key("DOWN")
    env.shot(rig, "rg_04_row", "settings row")
    env.tap(rig, "A", "Game ROM row -> menu")
    env.shot(rig, "rg_05_menu", "Game ROM menu")
    env.tap(rig, "A", "Change ROM -> picker")
    env.shot(rig, "rg_06_picker", "ROM picker")
    n1 = len(env.lines)
    env.tap(rig, "DOWN", "picker: Emerald.gba"); env.tap(rig, "DOWN", "picker: Emerald2.gba")
    env.tap(rig, "A", "pick Emerald2.gba -> registered")
    env.shot(rig, "rg_07_registered", "GAME ROM registered message")
    env.tap(rig, "A", "dismiss -> extract-now confirm")
    env.shot(rig, "rg_08_extract_confirm", "auto extract confirm after registering", claim=["Extract art"])
    env.tap(rig, "B", "decline (no forced wait)")
    reg = env.lines[n1:]
    check(any("streaming from SD /Emerald2.gba" in l for l in reg),
          "B2 pin: registering a DIFFERENT ROM file re-opens it (streaming from SD /Emerald2.gba), never 'kept open'")
    check(not any("kept open" in l for l in reg), "B2 pin: no skip was taken during the registration")
    # back out to the box grid and open the save again: the NEW registration is open and now skippable again
    env.tap(rig, "B", "leave settings"); env.tap(rig, "B", "leave menu")
    n2 = len(env.lines)
    env.tap(rig, "B", "second save open after registering")
    env.shot(rig, "rg_09_after", "save re-opened on the newly registered ROM: no second prompt in this power-on (D-1)",
             absent=["Extract art"])
    after = env.lines[n2:]
    check(not any("streaming from SD /Emerald.gba" in l for l in after), "B2 pin: the old path is never reopened")
    # P452-C D-1: the registration decline stored nothing, and the same power-on never asks twice
    rig.s.vsd_flush()
    cfg = pv.fatget(img, "POKEDNA/CONFIG.CFG").decode("latin1")
    check("icdecl" not in cfg, "D-1: a decline at the REGISTRATION confirm stores no icdecl line in config.cfg")
    check("romem=/Emerald2.gba" in cfg, "D-1: the new registration itself is in config.cfg (the card is the one we think)")
    # reboot on the same card
    rig2 = env.boot(img, "d1b_"); rig2.img = img
    env.shot(rig2, "d1_04_reboot", "reboot with icdecl=1: straight to the box grid (no prompt)", absent=["Extract art"])
    # fresh card, answer YES
    img2 = env.image("d1y", b"romem=/Emerald.gba\nanim=0\n")
    rig3 = env.boot(img2, "d1c_"); rig3.img = img2
    env.shot(rig3, "d1_05_prompt_again", "fresh card: the prompt", claim=["Extract art"])
    TRACE.append("A (hold 3 frames, as perf_vsd) answer YES")
    rig3.key("A", BIG)
    rig3.s.core.set_keys(raw=gs.KEY["A"]); rig3.s.run(3); rig3.s.core.set_keys(raw=0)
    rig3.quiet(idle=300, cap=120000)
    env.shot(rig3, "d1_06_yes", "answered YES: extraction result screen")
    env.tap(rig3, "A", "dismiss result")
    env.shot(rig3, "d1_07_art", "after extraction: the box grid with real art")
    n0 = len(env.lines)
    env.tap(rig3, "B", "second save open (same art)")
    env.shot(rig3, "d1_08_second_open_art", "second open: same real art, ROM kept open")
    check(any("kept open" in l for l in env.lines[n0:]), "B2: the second open kept the ROM open")
    rig3.s.vsd_flush()


def scn_reg(env):
    img = env.image("reg", b"romem=/Emerald.gba\nanim=0\nicdecl=1\n", {"/Emerald2.gba": env.rom})
    rig = env.boot(img, "rg_"); rig.img = img
    env.shot(rig, "rg_01_box", "boot with Emerald.gba registered, icdecl=1 (no prompt)", absent=["Extract art"])
    n0 = len(env.lines)
    env.tap(rig, "B", "second save open")
    check(any("kept open" in l for l in env.lines[n0:]), "reg: the second open with an unchanged ROM is skipped (kept open)")
    env.tap(rig, "START", "main menu")
    for i in range(int(os.environ.get("NDOWN", "20"))):
        TRACE.append(f"{rig.s.prefix}DOWN   menu row {i + 1}"); rig.key("DOWN")
    env.shot(rig, "rg_02_menu", "menu at settings row")
    env.tap(rig, "A", "open settings")
    env.shot(rig, "rg_03_settings", "settings")
    for i in range(int(os.environ.get("SDOWN", "3"))):
        TRACE.append(f"{rig.s.prefix}DOWN   settings row {i + 1}"); rig.key("DOWN")
    env.shot(rig, "rg_04_row", "settings row")
    env.tap(rig, "A", "Game ROM row -> menu")
    env.shot(rig, "rg_05_menu", "Game ROM menu")
    env.tap(rig, "A", "Change ROM -> picker")
    env.shot(rig, "rg_06_picker", "ROM picker")
    n1 = len(env.lines)
    env.tap(rig, "DOWN", "picker: Emerald.gba"); env.tap(rig, "DOWN", "picker: Emerald2.gba")
    env.tap(rig, "A", "pick Emerald2.gba -> registered")
    env.shot(rig, "rg_07_registered", "GAME ROM registered message")
    env.tap(rig, "A", "dismiss -> extract-now confirm")
    env.shot(rig, "rg_08_extract_confirm", "auto extract confirm after registering", claim=["Extract art"])
    env.tap(rig, "B", "decline (no forced wait)")
    reg = env.lines[n1:]
    check(any("streaming from SD /Emerald2.gba" in l for l in reg),
          "B2 pin: registering a DIFFERENT ROM file re-opens it (streaming from SD /Emerald2.gba), never 'kept open'")
    check(not any("kept open" in l for l in reg), "B2 pin: no skip was taken during the registration")
    # back out to the box grid and open the save again: the NEW registration is open and now skippable again
    env.tap(rig, "B", "leave settings"); env.tap(rig, "B", "leave menu")
    n2 = len(env.lines)
    env.tap(rig, "B", "second save open after registering")
    env.shot(rig, "rg_09_after", "save re-opened on the newly registered ROM: no second prompt in this power-on (D-1)",
             absent=["Extract art"])
    after = env.lines[n2:]
    check(not any("streaming from SD /Emerald.gba" in l for l in after), "B2 pin: the old path is never reopened")
    # P452-C D-1: the registration decline stored nothing, and the same power-on never asks twice
    rig.s.vsd_flush()
    cfg = pv.fatget(img, "POKEDNA/CONFIG.CFG").decode("latin1")
    check("icdecl" not in cfg, "D-1: a decline at the REGISTRATION confirm stores no icdecl line in config.cfg")
    check("romem=/Emerald2.gba" in cfg, "D-1: the new registration itself is in config.cfg (the card is the one we think)")
    # reboot on the same card
    rig2 = env.boot(img, "d1b_"); rig2.img = img
    env.shot(rig2, "d1_04_reboot", "reboot with icdecl=1: straight to the box grid (no prompt)", absent=["Extract art"])
    # fresh card, answer YES
    img2 = env.image("d1y", b"romem=/Emerald.gba\nanim=0\n")
    rig3 = env.boot(img2, "d1c_"); rig3.img = img2
    env.shot(rig3, "d1_05_prompt_again", "fresh card: the prompt", claim=["Extract art"])
    TRACE.append("A (hold 3 frames, as perf_vsd) answer YES")
    rig3.key("A", BIG)
    rig3.s.core.set_keys(raw=gs.KEY["A"]); rig3.s.run(3); rig3.s.core.set_keys(raw=0)
    rig3.quiet(idle=300, cap=120000)
    env.shot(rig3, "d1_06_yes", "answered YES: extraction result screen")
    env.tap(rig3, "A", "dismiss result")
    env.shot(rig3, "d1_07_art", "after extraction: the box grid with real art")
    n0 = len(env.lines)
    env.tap(rig3, "B", "second save open (same art)")
    env.shot(rig3, "d1_08_second_open_art", "second open: same real art, ROM kept open")
    check(any("kept open" in l for l in env.lines[n0:]), "B2: the second open kept the ROM open")
    rig3.s.vsd_flush()


def scn_reg(env):
    img = env.image("reg", b"romem=/Emerald.gba\nanim=0\nicdecl=1\n", {"/Emerald2.gba": env.rom})
    rig = env.boot(img, "rg_"); rig.img = img
    env.shot(rig, "rg_01_box", "boot with Emerald.gba registered, icdecl=1 (no prompt)", absent=["Extract art"])
    n0 = len(env.lines)
    env.tap(rig, "B", "second save open")
    check(any("kept open" in l for l in env.lines[n0:]), "reg: the second open with an unchanged ROM is skipped (kept open)")
    env.tap(rig, "START", "main menu")
    for i in range(int(os.environ.get("NDOWN", "20"))):
        TRACE.append(f"{rig.s.prefix}DOWN   menu row {i + 1}"); rig.key("DOWN")
    env.shot(rig, "rg_02_menu", "menu at settings row")
    env.tap(rig, "A", "open settings")
    env.shot(rig, "rg_03_settings", "settings")
    for i in range(int(os.environ.get("SDOWN", "3"))):
        TRACE.append(f"{rig.s.prefix}DOWN   settings row {i + 1}"); rig.key("DOWN")
    env.shot(rig, "rg_04_row", "settings row")
    env.tap(rig, "A", "Game ROM row -> menu")
    env.shot(rig, "rg_05_menu", "Game ROM menu")
    env.tap(rig, "A", "Change ROM -> picker")
    env.shot(rig, "rg_06_picker", "ROM picker")
    n1 = len(env.lines)
    env.tap(rig, "DOWN", "picker: Emerald.gba"); env.tap(rig, "DOWN", "picker: Emerald2.gba")
    env.tap(rig, "A", "pick Emerald2.gba -> registered")
    env.shot(rig, "rg_07_registered", "GAME ROM registered message")
    env.tap(rig, "A", "dismiss -> extract-now confirm")
    env.shot(rig, "rg_08_extract_confirm", "auto extract confirm after registering", claim=["Extract art"])
    env.tap(rig, "B", "decline (no forced wait)")
    reg = env.lines[n1:]
    check(any("streaming from SD /Emerald2.gba" in l for l in reg),
          "B2 pin: registering a DIFFERENT ROM file re-opens it (streaming from SD /Emerald2.gba), never 'kept open'")
    check(not any("kept open" in l for l in reg), "B2 pin: no skip was taken during the registration")
    # back out to the box grid and open the save again: the NEW registration is open and now skippable again
    env.tap(rig, "B", "leave settings"); env.tap(rig, "B", "leave menu")
    n2 = len(env.lines)
    env.tap(rig, "B", "second save open after registering")
    env.shot(rig, "rg_09_after", "save re-opened on the newly registered ROM: no second prompt in this power-on (D-1)",
             absent=["Extract art"])
    after = env.lines[n2:]
    check(not any("streaming from SD /Emerald.gba" in l for l in after), "B2 pin: the old path is never reopened")
    # P452-C D-1: the registration decline stored nothing, and the same power-on never asks twice
    rig.s.vsd_flush()
    cfg = pv.fatget(img, "POKEDNA/CONFIG.CFG").decode("latin1")
    check("icdecl" not in cfg, "D-1: a decline at the REGISTRATION confirm stores no icdecl line in config.cfg")
    check("romem=/Emerald2.gba" in cfg, "D-1: the new registration itself is in config.cfg (the card is the one we think)")
    check(not any("Extract art from ROM" in l for l in after),
          "D-1: the save re-open in the same power-on shows no second ask (registration set offered)")
    # reboot on the same card: nothing was declined for good, so the save-open re-offer asks
    rig2 = env.boot(img, "rg2_"); rig2.img = img
    env.shot(rig2, "rg_11_reboot_reoffer", "reboot after the registration decline: the save-open re-offer asks (a failed claim is a FAIL)",
             claim=["Extract art"])


if __name__ == "__main__":
    sys.exit(main())
