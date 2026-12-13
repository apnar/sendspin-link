#!/bin/sh
# mkpatch.sh OUT.patch "Subject" FILE... : a patch of FILEs (paths relative to the tree) against the pristine kernel
# source, with the patches in BASE (space-separated patch file names) applied to it first: for files that an
# earlier patch creates (the MT7668 driver: BASE="patches/5001-... patches/5002-...").  PATCH_BODY: the
# description under the subject.
set -e
cd "$(dirname "$0")"
KVER=$(sed -n 's/^KVER=//p' build.sh)
out=$1; subj=$2; shift 2
P=$(mktemp -d); trap 'rm -rf "$P"' EXIT
if [ -n "$BASE" ]; then
    tar -xJf dl/linux-"$KVER".tar.xz -C "$P"
    for b in $BASE; do patch -d "$P/linux-$KVER" -p1 -s < "$b"; done
else
    # shellcheck disable=SC2046  # (one argument a file)
    tar -xJf dl/linux-"$KVER".tar.xz -C "$P" $(for f in "$@"; do echo "linux-$KVER/$f"; done) 2>/dev/null || true
fi
{ echo "Subject: $subj"; echo; [ -n "$PATCH_BODY" ] && printf '%s\n\n' "$PATCH_BODY"; echo "---"
  for f in "$@"; do
      a="$P/linux-$KVER/$f"; [ -e "$a" ] || a=/dev/null
      diff -u --label "a/$f" --label "b/$f" "$a" "linux-$KVER/$f" || true
  done; } > "$out.new"
mv "$out.new" "$out"
echo "$out: $(grep -c '^+' "$out") added lines"
