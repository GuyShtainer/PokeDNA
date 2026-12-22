#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""retail_roms.py -- the SHA-1 of each retail dump the table generators read.

One table for tools/gen_statics.py and tools/gen_trades.py. A dump whose SHA-1 differs (a patched,
hacked or bad copy) is refused before anything is read from it, so it can never become a table that
accuses a real Pokemon. A dump that is not there at all is left to the caller.
"""
import hashlib
import os

SHA1 = {
    "Sapphire":  "4722efb8cd45772ca32555b98fd3b9719f8e60a9",
    "Ruby":      "5b64eacf892920518db4ec664e62a086dd5f5bc8",
    "Emerald":   "f3ae088181bf583e55daf962a92bb46f4f1d07b7",
    "FireRed":   "dd5945db9b930750cb39d00c84da8571feebf417",
    "LeafGreen": "574fa542ffebb14be69902d1d36f1ec0a4afd71e",
}


def wrong_dumps(roms):
    """One message per <roms>/<Game>.gba that is present and is not the retail image."""
    bad = []
    for name, want in SHA1.items():
        path = os.path.join(roms, name + ".gba")
        if not os.path.exists(path):
            continue
        with open(path, "rb") as f:
            got = hashlib.sha1(f.read()).hexdigest()
        if got != want:
            bad.append("%s: SHA-1 %s, the retail %s is %s" % (path, got, name, want))
    return bad
