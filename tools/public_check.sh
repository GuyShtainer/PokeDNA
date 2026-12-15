#!/usr/bin/env bash
# public_check.sh -- pre-commit gate for the PUBLIC repo (B537 N8; the hook always
# called this script but it was missing, so the step silently skipped).
# Refuses a commit that stages: a ROM/save/state/ELF (*.gba *.sav* *.ss* *.elf), any
# path under assets/ or reference/, or a NEW file containing a developer home path.
# When an artless ROM is built in the repo root it also runs check_no_desc_text.sh.
# Usage: run from the hook (staged files); exits non-zero with a message on any hit.
set -euo pipefail

ROOT="$(git rev-parse --show-toplevel)"
fail=0

# Staged adds/copies/modifies/renames (a deletion never publishes anything).
staged="$(git -C "$ROOT" diff --cached --name-only --diff-filter=ACMR)"

if [ -n "$staged" ]; then
  bad="$(printf '%s\n' "$staged" | grep -E '\.(gba|elf)$|\.sav|\.ss[0-9a-z]*$' || true)"
  if [ -n "$bad" ]; then
    echo "public_check: ROM/save/state/ELF staged (never commit these):" >&2
    printf '  %s\n' "$bad" >&2
    fail=1
  fi
  bad="$(printf '%s\n' "$staged" | grep -E '^(assets|reference)/' || true)"
  if [ -n "$bad" ]; then
    echo "public_check: path under assets/ or reference/ staged (local-only, not for the public repo):" >&2
    printf '  %s\n' "$bad" >&2
    fail=1
  fi
fi

# A developer home path in a NEW file's added lines (split so this file does not match itself).
needle="/Us""ers/guy""shtainer"
new_files="$(git -C "$ROOT" diff --cached --name-only --diff-filter=A)"
if [ -n "$new_files" ]; then
  while IFS= read -r f; do
    if git -C "$ROOT" diff --cached -U0 -- "$f" | grep -E '^\+[^+]' | grep -q -F "$needle"; then
      echo "public_check: new file $f contains a developer home path ($needle)" >&2
      fail=1
    fi
  done <<EOL
$new_files
EOL
fi

# The description-text guard, only where an artless build exists to inspect.
if [ -f "$ROOT/PokeDNA-artless.gba" ] && [ -f "$ROOT/PokeDNA-artless.elf" ]; then
  (cd "$ROOT" && bash tools/check_no_desc_text.sh PokeDNA-artless >/dev/null) || {
    echo "public_check: tools/check_no_desc_text.sh failed on PokeDNA-artless" >&2
    fail=1
  }
fi

if [ "$fail" -ne 0 ]; then
  echo "public_check: commit refused" >&2
  exit 1
fi
exit 0
