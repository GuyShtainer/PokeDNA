#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_p471h1_sites_test.py -- P471 H1: the item parcel file has ONE module both sessions share.

Text-level structural check (pdna_gen12.c and pdna_parcel.c need tonc and do not compile on the host). Checks:
  1. pdna_gen12.c no longer touches the parcel file itself: no sf_*( ... ITEM_PARCEL_PATH ), no ITEM_PARCEL_PATH, no
     g_ed->sidecar use inside a parcel function, and it calls pcl_room / pcl_append / pcl_remove_last.
  2. pdna_parcel.c uses the shared EWRAM scratch (pdna_scratch.h, >= IP_FILE_MAX + 1 bytes, size-asserted) and never touches g_ed->sidecar.
  3. pcl_read validates every entry with ip_entry_ok; the writer renames a bad file aside and never unlinks the primary
     (only items.pdp.bad is unlinked, to make room for the rename); an emptied parcel is written, not unlinked.
  4. item_parcel.c's ip_entry_ok requires item != 0 and exactly one bit (the x & (x-1) test).
Pure stdlib. The self-mutation harness at the bottom proves each check still has teeth on every run.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(name):
    with open(os.path.join(ROOT, "source", name), encoding="utf-8", errors="replace") as fh:
        return fh.read()


def strip_comments(text):
    out, i, n = [], 0, len(text)
    while i < n:
        two = text[i:i + 2]
        if two == "/*":
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        elif two == "//":
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif text[i] == '"':
            j = i + 1
            while j < n and text[j] != '"':
                j += 2 if text[j] == "\\" else 1
            out.append(text[i:j + 1])
            i = j + 1
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


def body(text, name):
    """Brace-scan the first definition `name(...) {` (tolerates __attribute__ before the name)."""
    for m in re.finditer(r"\b" + re.escape(name) + r"\s*\(", text):
        j, depth = m.end(), 1
        while j < len(text) and depth:
            depth += {"(": 1, ")": -1}.get(text[j], 0)
            j += 1
        k = j
        while k < len(text) and text[k] in " \t\r\n":
            k += 1
        if k < len(text) and text[k] == "{":
            depth, e = 0, k
            while e < len(text):
                depth += {"{": 1, "}": -1}.get(text[e], 0)
                e += 1
                if depth == 0:
                    return text[k:e]
    raise AssertionError("function not found: " + name)


def check_all(gen12, pcl, ip):
    bad = []

    def need(cond, msg):
        if not cond:
            bad.append(msg)

    need("ITEM_PARCEL_PATH" not in gen12, "pdna_gen12.c still names ITEM_PARCEL_PATH")
    need(not re.search(r"\bsf_\w+\s*\([^;]*items\.pdp", gen12), "pdna_gen12.c still calls sf_*() on items.pdp")
    for fn in ("gb_parcel_read", "gb_parcel_write", "gb_parcel_room", "item_entry_ok"):
        need(not re.search(r"\b" + fn + r"\b", gen12), "pdna_gen12.c still has " + fn)
    for fn in ("pcl_room(", "pcl_append(", "pcl_remove_last("):
        need(fn in gen12, "pdna_gen12.c does not call " + fn)

    need("g_pdna_scratch" in pcl and re.search(r"sizeof\s+g_pdna_scratch\s*>=\s*IP_FILE_MAX\s*\+\s*1", pcl) is not None,
         "pdna_parcel.c does not use the shared EWRAM scratch (BFIX-B F3) with a size assert of IP_FILE_MAX + 1")
    need("g_ed" not in pcl and "sidecar" not in pcl, "pdna_parcel.c borrows g_ed / the sidecar")
    need("ITEM_PARCEL_PATH" in pcl, "pdna_parcel.c does not own the parcel path")

    rd = body(pcl, "pcl_read")
    need("ip_entry_ok(" in rd, "pcl_read does not validate entries with ip_entry_ok")
    # P471 BFIX-A F2: only FR_NO_FILE / FR_NO_PATH from a f_stat BEFORE the read mean "empty"; an open error is a failure
    need(re.search(r"rp\s*=\s*ITEM_PARCEL_PATH\s*;", rd) is not None and re.search(r"f_stat\(\s*rp\s*,", rd) is not None
         and "FR_NO_FILE" in rd and "FR_NO_PATH" in rd and "return 1" in rd,
         "pcl_read: an absent file is no longer an empty parcel (f_stat + FR_NO_FILE/FR_NO_PATH)")
    need(rd.find("f_stat(") < rd.find("sf_read_full("), "pcl_read: the f_stat does not precede the read")
    need("SF_ERR_OPEN" not in rd and "if (st != SF_OK) return -1;" in rd, "pcl_read: an open error reads as an empty parcel again")
    wr = body(pcl, "pcl_write")
    # P471 BFIX-A F9: a set-aside never deletes an older .bad: a numbered free name, or a refusal
    need("f_unlink" not in wr, "pcl_write unlinks something (the older .bad must survive a second set-aside)")
    need("pcl_aside_name(aside)" in wr and "f_rename(ITEM_PARCEL_PATH, aside)" in wr, "pcl_write does not rename a bad file aside to a free name")
    need("sf_write_verified(" in wr, "pcl_write is not a verified write")

    ok = body(ip, "ip_entry_ok")
    need(re.search(r"item\s*==\s*0", ok) is not None, "ip_entry_ok does not refuse item 0")
    need(re.search(r"\(d\s*&\s*\(uint8_t\)\(d\s*-\s*1u\)\)\s*!=\s*0", ok) is not None, "ip_entry_ok lost the exactly-one-bit test")
    need("ITEMDST_G3BAG" in ok and "ITEMDST_G3PC" in ok and "ITEMDST_G3PCMON" in ok, "ip_entry_ok lost a Gen-3 parcel bit")
    return bad


def main():
    gen12 = strip_comments(read("pdna_gen12.c"))
    pcl = strip_comments(read("pdna_parcel.c"))
    ip = strip_comments(read("item_parcel.c"))
    fails = check_all(gen12, pcl, ip)
    for f in fails:
        print("FAIL:", f)
    if fails:
        return 1
    # self-mutation: each must turn the check RED
    muts = [
        ("gen12 reads items.pdp itself", lambda g, p, i: (g + '\nstatic void x(void){ sf_read_full(PDNA_XFER_DIR "/items.pdp", 0, 0, 0); }', p, i)),
        ("gen12 keeps gb_parcel_read", lambda g, p, i: (g + "\nstatic int gb_parcel_read(void){return 0;}", p, i)),
        ("buffer leaves the shared EWRAM scratch", lambda g, p, i: (g, p.replace("g_pdna_scratch", "buf"), i)),
        ("module borrows the sidecar", lambda g, p, i: (g, p + "\nvoid f(void){ g_ed->sidecar; }", i)),
        ("reader skips ip_entry_ok", lambda g, p, i: (g, p.replace("ip_entry_ok(&e)", "1"), i)),
        ("writer unlinks the older .bad", lambda g, p, i: (g, p.replace("FRESULT rr = FR_DENIED;", 'FRESULT rr = FR_DENIED; f_unlink(ITEM_PARCEL_PATH ".bad");', 1), i)),
        ("reader maps an open error to empty", lambda g, p, i: (g, p.replace("if (st != SF_OK) return -1;", "if (st == SF_ERR_OPEN) return 1;\n  if (st != SF_OK) return -1;", 1), i)),
        ("reader drops the f_stat gate", lambda g, p, i: (g, p.replace("f_stat(rp", "f_statx(rp", 1), i)),
        ("ip_entry_ok accepts two bits", lambda g, p, i: (g, p, i.replace("(d & (uint8_t)(d - 1u)) != 0", "0"))),
        ("ip_entry_ok accepts item 0", lambda g, p, i: (g, p, i.replace("e->item == 0", "0"))),
    ]
    for name, fn in muts:
        g, p, i = fn(gen12, pcl, ip)
        if not check_all(g, p, i):
            print("SURVIVED mutant:", name)
            return 1
    print("host_p471h1_sites_test: ok (%d mutants killed)" % len(muts))
    return 0


if __name__ == "__main__":
    sys.exit(main())
