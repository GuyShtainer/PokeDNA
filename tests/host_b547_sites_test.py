#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b547_sites_test.py -- B547 site guards (pure Python, self-mutating).
 1. `gbsc_evict_oldest` appears nowhere in source/ (a full file opens the next chunk; nothing is evicted).
 2. `xh_unlink_ledger(` is called only from xfer_chain.c (xr_ledger_unlink) and defined in xfer_heal.c; every other delete
    of a ledger goes through xr_ledger_store / xr_ledger_unlink so an emptied non-last chunk is never unlinked under a live
    later chunk. After L1b (2026-12-21) it is called nowhere else.
 3. A ledger-key `xr_open(` appears only in xfer_chain.c and xfer_io.c (its definition): every other reader goes through
    xr_chunk_open / xr_chain_* so a lookup always sees the whole chain. ALLOW_OPEN lists any non-ledger use with its reason."""
import pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "source"
# file -> (allowed count, reason)
ALLOW = {"xfer_chain.c": (1, "xr_ledger_unlink wraps it"), "xfer_heal.c": (1, "its definition")}
# xr_open( call/definition sites: file -> (allowed count, reason). No non-ledger use exists today.
ALLOW_OPEN = {"xfer_chain.c": (99, "the chain helpers' own primary open"), "xfer_io.c": (99, "its definition")}


def strip_comments(t):
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def check(files):
    """files: {name: text} -> list of problems"""
    bad = []
    for n, t in files.items():
        c = strip_comments(t)
        if "gbsc_evict_oldest" in c:
            bad.append(f"{n}: gbsc_evict_oldest is back")
        k = len(re.findall(r"\bxh_unlink_ledger\s*\(", c))
        if n == "xfer_heal.h":
            continue
        allowed = ALLOW.get(n, (0, ""))[0]
        if k != allowed:
            bad.append(f"{n}: xh_unlink_ledger( x{k}, allowed {allowed}")
        o = len(re.findall(r"\bxr_open\s*\(", c))
        if o > ALLOW_OPEN.get(n, (0, ""))[0] and not n.endswith(".h"):
            bad.append(f"{n}: xr_open( x{o} -- a ledger lookup must go through xr_chunk_open / xr_chain_* (the whole chain)")
    return bad


def main():
    files = {p.name: p.read_text() for p in sorted(SRC.glob("*.[ch]"))}
    bad = check(files)
    for b in bad:
        print("FAIL", b)
    if bad:
        return 1
    print("ok   gbsc_evict_oldest absent; xh_unlink_ledger( only in", ", ".join(sorted(ALLOW)))
    # self-mutation: each planted regression must be caught
    muts = [
        ("evict back in gen12", "pdna_gen12.c", lambda t: t + "\nint x(void){ return gbsc_evict_oldest(0,0); }\n"),
        ("raw unlink in gen12", "pdna_gen12.c", lambda t: t + "\nvoid y(const char*p){ xh_unlink_ledger(p); }\n"),
        ("raw unlink in xfer_view", "xfer_view.c", lambda t: t + "\nvoid y(const char*p){ xh_unlink_ledger(p); }\n"),
        ("raw xr_open in main", "pdna_main.c", lambda t: t + "\nint z(void){ return xr_open(0,0,0,0,0); }\n"),
        ("raw xr_open in gen12", "pdna_gen12.c", lambda t: t + "\nint z(void){ return xr_open(0,0,0,0,0); }\n"),
        ("store sheds its unlink", "xfer_chain.c", lambda t: t.replace("xh_unlink_ledger(path)", "FR_OK")),
    ]
    for name, f, fn in muts:
        if f not in files:
            print("FAIL mutant file missing", f); return 1
        m = dict(files); m[f] = fn(files[f])
        if m[f] == files[f]:
            print("FAIL mutant did not apply:", name); return 1
        red = bool(check(m))
        print(("ok   " if red else "FAIL ") + f"mutant {name} -> {'RED' if red else 'SURVIVED'}")
        if not red:
            return 1
    print("host_b547_sites_test: all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
