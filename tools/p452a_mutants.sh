#!/bin/sh
# P452-A: remove ONE guard of source/box_resume.c at a time (scratch copy) and show the matching pin RED.
# Usage: tools/p452a_mutants.sh   (from the project root). Exit 0 only if every mutant is caught.
set -u
R=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); rc=0
mut() { # name  sed-expression
  cp "$R/source/box_resume.c" "$T/box_resume.c"
  sed -i.bak "$2" "$T/box_resume.c"
  if cmp -s "$R/source/box_resume.c" "$T/box_resume.c"; then echo "MUTANT $1: sed changed nothing"; rc=1; return; fi
  cc -std=c11 -I "$R/source" "$R/tests/host_p452a_test.c" "$T/box_resume.c" -o "$T/m" 2>/dev/null || { echo "MUTANT $1: build failed"; rc=1; return; }
  if "$T/m" >"$T/out" 2>&1; then echo "MUTANT $1: SURVIVED (pin did not go red)"; rc=1; else echo "MUTANT $1: RED ($(grep -c '^FAIL' "$T/out") pin(s): $(grep '^FAIL' "$T/out" | head -2 | sed 's/FAIL pin //' | tr '\n' ';'))"; fi
}
mut exit_frame      's/return frame == 0 \&\& pend == 0/return pend == 0/'
mut exit_pend       's/frame == 0 \&\& pend == 0 \&\&/frame == 0 \&\&/'
mut exit_covered    's/ \&\& !any_covered//'
mut exit_chunk      's/ \&\& !chunk_on//'
mut exit_unverified 's/ \&\& !unverified_swap//'
mut enter_epoch     's/return r->valid \&\& r->epoch == epoch;/return r->valid;/'
mut load_checksum   's/ \&\& r->sum == vram_sum//'
mut gen_rule        's/(uint16_t)(stored + 1u) == cur_after_acquire/1/'
mut slot_form       's/ \&\& kept_form == new_form//'
mut slot_species    's/kept_species == new_species \&\& //'
mut slot_egg        's/if (new_egg) return kept_egg != 0;/if (new_egg) return 1;/'
mut skip_lostcache  's/return cache_bit ? -1 : 1;/return cache_bit ? 0 : 1;/'
mut skip_nopose     's/if (!pose_ok) return 0;/if (!pose_ok) return 1;/'
mut wp_wallpaper    's/ \&\& h->wp == wp//'
mut wp_epoch        's/ \&\& h->epoch == epoch//'
mut wp_trusted      's/if (!h || !trusted) return 0;/if (!h) return 0;/'
mut wp_fnv          's/ \&\& h->fnv == payload_fnv//'
rm -rf "$T"; exit $rc
