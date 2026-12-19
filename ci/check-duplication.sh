#!/bin/sh
# Copied code in the kernel sources, found by PMD's copy/paste detector
# (CPD): blocks of at least 100 tokens that occur more than once.  Counts
# the duplicated lines (a block of n lines that occurs k times counts
# n*(k-1)) and fails when there are more than ci/max-duplicated-lines.
# Lower that number when duplicates have been removed.
#
# PMD is downloaded into build/pmd (checked against its SHA-256) unless a
# directory with the unpacked release is given.  Needs Java 11 or newer.
#
# Usage: ci/check-duplication.sh [pmd directory]
set -e
cd "$(dirname "$0")/.."
version=7.30.0
sha256=14fbf34dbcb51e895e27c33898cd6d7e9d028b1cc22ae23a5e8b100f7538446e
pmd=${1:-build/pmd/pmd-bin-$version}
if [ ! -x "$pmd/bin/pmd" ]; then
    mkdir -p build/pmd
    curl -sSfL --retry 5 -o build/pmd/pmd.zip \
        "https://github.com/pmd/pmd/releases/download/pmd_releases/$version/pmd-dist-$version-bin.zip"
    echo "$sha256  build/pmd/pmd.zip" | sha256sum -c -
    unzip -q -o build/pmd/pmd.zip -d build/pmd
fi

report=build/duplication.csv
# symbols.h is generated from the linked kernel.  CPD exits with 4 when it
# finds duplicates; --no-fail-on-error skips files it cannot tokenize.
status=0
"$pmd/bin/pmd" cpd --minimum-tokens 100 --language cpp --no-fail-on-error \
    --dir src --exclude src/Headers/symbols.h --format csv > "$report" || status=$?
if [ "$status" != 0 ] && [ "$status" != 4 ]; then
    echo "CPD failed (exit $status)"
    exit 1
fi

# csv: lines,tokens,occurrences,line,file,line,file,...
max=$(cat ci/max-duplicated-lines)
count=$(awk -F, 'NR > 1 { n += $1 * ($3 - 1) } END { print n + 0 }' "$report")
top=$(awk -F, -v dir="$PWD/" 'NR > 1 { gsub(/"/, ""); s = $1 " lines, " $3 "x:"
        for (i = 4; i < NF; i += 2) { f = $(i+1); sub(dir, "", f); s = s " " f ":" $i }; print s }' "$report" \
    | sort -rn | head -20)
echo "$count duplicated lines (maximum $max)"
if [ -n "$GITHUB_STEP_SUMMARY" ]; then
    { echo "### $count duplicated lines (maximum $max)"; echo '```'; printf '%s\n' "$top"; echo '```'; } >> "$GITHUB_STEP_SUMMARY"
fi
if [ "$count" -gt "$max" ]; then
    printf '%s\n' "$top"
    echo "There is more copied code than before. The largest blocks are listed above; $report has all of them."
    exit 1
fi
if [ "$count" -lt "$max" ]; then
    echo "Less copied code than the maximum: lower ci/max-duplicated-lines to $count."
fi
