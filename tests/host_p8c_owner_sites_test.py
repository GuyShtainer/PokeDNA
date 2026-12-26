#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P8-C / 4250 wiring pins (text): both journal callers hand the save's path to the journal and log a withheld offer; the owner
record is read/written only past the write_ok gate and before the first record write. The behaviour is pinned by
host_jrn_funnel_test.c / host_jrn_gb_test.c; this file pins the call sites those tests cannot see. Each pin is also run
against a mutated copy of the text and must go RED."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "source"


def strip(t: str) -> str:
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def body(t: str, name: str) -> str:
    m = re.search(r"\b" + re.escape(name) + r"\([^;{]*\)\s*\{", t)
    if not m:
        return ""
    i, d = m.end(), 1
    while d and i < len(t):
        d += (t[i] == "{") - (t[i] == "}")
        i += 1
    return t[m.start():i]


def pins(main: str, gen12: str, app: str) -> dict:
    ma, g12, ja = strip(main), strip(gen12), strip(app)
    load, gbo = body(ma, "app_journal_load"), body(ma, "app_gb_journal_open")
    op, ogb = body(ja, "jrnapp_open"), body(ja, "ja_open_gb")   # P470-HIST: jrnapp_open_gb(_compat) are thin calls to ja_open_gb
    return {
        "P1 the Gen-3 caller passes the save's path": "app_can_edit(), g_path)" in load,
        "P2 the GB caller hands its path on to the compat open": "app_can_edit(), path)" in gbo,
        "P3 the GB session passes g_ed->path": "gb_journal_key_legacy(&g_ed->s), g_ed->path)" in g12,
        "P4 both callers log a withheld offer": "app_journal_owner_log();" in load and "app_journal_owner_log();" in gbo,
        "P5 the owner is read only in ja_open_bound, past both write_ok gates":
            ja.count("ja_own_read();") == 1 and "ja_own_read();" in body(ja, "ja_open_bound")
            and op.index("!write_ok") < op.index("ja_open_adopt") and ogb.index("!write_ok") < ogb.index("ja_open_adopt"),
        "P6 the owner is written only before a record write (flush, chain)":
            ja.count("ja_own_gate()") == 3 and ja.count("ja_own_sync()") == 1   # the three call sites (flush, chain, the adoption prepare); the one sync call is inside the gate
            and body(ja, "jrnapp_flush").index("!ja_own_gate()") < body(ja, "jrnapp_flush").index("jrn_flush(&s_j)")
            and body(ja, "jrnapp_chain").index("!ja_own_gate()") < body(ja, "jrnapp_chain").index("jrn_chain_record(")
            and body(ja, "ja_prepare").index("!ja_own_gate()") < body(ja, "ja_prepare").index("ja_redirect_key(nk)")   # P470-HIST: owner record BEFORE the redirect
            and "ja_own_sync()) return 1" in body(ja, "ja_own_gate") and "return 0;" in body(ja, "ja_own_gate"),
        "P7 the offer and the cut-off both honour the owner": ja.count("s_own.other) return 0") == 2,
        "P8 B579: the rest point flushes with room made": "jrnapp_flush_room(false);" in body(ma, "app_journal_rest"),
    }


def main() -> int:
    main_c, g12_c, app_c = [(SRC / n).read_text(errors="replace") for n in ("pdna_main.c", "pdna_gen12.c", "jrn_app.c")]
    bad = [k for k, v in pins(main_c, g12_c, app_c).items() if not v]
    for k in bad:
        print("FAIL", k)
    muts = [
        ("main", "app_can_edit(), g_path)", "app_can_edit(), 0)", "P1"),
        ("main", "app_journal_owner_log();", "", "P4"),
        ("app", "ja_own_read();                                            /* only", "/* only", "P5"),
        ("app", "  if (!ja_own_gate()) { rmbl_resume(); return JRN_E_IO; }    /* the owner record lands before the first record of the session */\n  rc = jrn_flush(&s_j);", "  rc = jrn_flush(&s_j);\n  if (!ja_own_gate()) { rmbl_resume(); return JRN_E_IO; }", "P6"),
        ("app", "    if (!ja_own_gate()) { rmbl_resume(); return JRN_E_IO; }\n    s_own.adopt = 0;\n  }\n  if (rc == JRN_OK && have_key) ja_redirect_key(nk);", "    s_own.adopt = 0;\n  }\n  if (rc == JRN_OK && have_key) ja_redirect_key(nk);\n  if (rc == JRN_OK && have_key && !ja_own_gate()) return JRN_E_IO;", "P6"),   # M6: the redirect lands before the owner record
        ("app", "s_own.other) return 0;   /* 4250: the history", ") return 0;   /* 4250: the history", "P7"),
        ("app", "  s_state = JA_ERROR;\n  return 0;\n}", "  s_state = JA_ERROR;\n  return 1;\n}", "P6"),   # R2: the gate turns the journal off but lets the record through
        ("main", "(void)jrnapp_flush_room(false);", "(void)jrnapp_flush();", "P8"),
    ]
    for which, a, b, pin in muts:
        t = {"main": main_c, "gen12": g12_c, "app": app_c}
        if a not in t[which]:
            print("FAIL mutation anchor missing", pin)
            bad.append(pin)
            continue
        t[which] = t[which].replace(a, b, 1)
        red = [k for k, v in pins(t["main"], t["gen12"], t["app"]).items() if not v]
        print(("ok   " if any(k.startswith(pin) for k in red) else "FAIL ") + f"mutant {pin} -> RED: {red}")
        if not any(k.startswith(pin) for k in red):
            bad.append(pin)
    print("host_p8c_owner_sites_test:", "FAILED" if bad else "all pins hold and every mutant is caught")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
