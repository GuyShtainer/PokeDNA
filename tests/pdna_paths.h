/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Machine-local folders for the host tests: no home directory is spelled in the tracked tree.
 * tools/pdna_paths.py (imported by tests/run_host_tests.py and the python tests) writes the
 * gitignored tests/pdna_paths_local.h with absolute folders found by walking up from the repo
 * to the toolkit layout (<toolkit>/projects/<repo>, <toolkit>/roms); -DPDNA_ROMS=... on the cc
 * line also wins. With neither, the defaults hold for a main checkout run from the repo root. */
#ifndef PDNA_PATHS_H
#define PDNA_PATHS_H
#if defined(__has_include)
#if __has_include("pdna_paths_local.h")
#include "pdna_paths_local.h"
#endif
#endif
#ifndef PDNA_ROMS
#define PDNA_ROMS "../../roms"
#endif
#ifndef PDNA_TOOLKIT
#define PDNA_TOOLKIT "../.."
#endif
#ifndef PDNA_MAIN
#define PDNA_MAIN "../../projects/PokeDNA"
#endif
#endif
