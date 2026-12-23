# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""Cut whole functions out of a C source file by name, so a host test can run the REAL code of a file it cannot link."""
import re


def cut(src, name):
    """The text of function `name` (definition, not prototype), from its return type to the closing brace.
    The functions cut here hold no unbalanced brace inside a comment or string."""
    for m in re.finditer(r"^[A-Za-z_][^;{}=\n]*\b" + name + r"\([^;{}]*?\)\s*\{", src, re.M):
        i = src.index("{", m.start())
        depth, k = 0, i
        while k < len(src):
            if src[k] == "{":
                depth += 1
            elif src[k] == "}":
                depth -= 1
                if depth == 0:
                    return src[m.start():k + 1]
            k += 1
    raise SystemExit("not found in source: " + name)
