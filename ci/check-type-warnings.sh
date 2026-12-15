#!/bin/sh
# Compare the type warnings of "make typecheck" with an agreed maximum per
# kind of warning.  A warning from a header counts once, however many files
# include it.  Fails when a kind has more warnings than its maximum; lower
# the maximum when warnings have been fixed.
#
# Usage: ci/check-type-warnings.sh typecheck.log ci/max-type-warnings
#
# ci/max-type-warnings has one line per kind: the warning flag and its
# maximum, e.g. "-Wreturn-type 22".
set -e
log=${1:?log}
maxfile=${2:?file with the maxima}
failed=0
lower=""
summary=""

while read -r flag max; do
    [ -n "$flag" ] || continue
    # The flag in brackets, possibly followed by other flags: [-Wint-conversion] or [-Wfoo,-Wbar]
    warnings=$(grep -E ": warning: .*\[$flag[],]" "$log" | sort -u || true)
    count=$(printf '%s' "$warnings" | grep -c . || true)
    line="$count $flag (maximum $max)"
    echo "$line"
    summary="$summary
$line"
    if [ "$count" -gt "$max" ]; then
        failed=1
        printf '%s\n' "$warnings" | sed 's/^/    /'
    elif [ "$count" -lt "$max" ]; then
        lower="$lower $flag=$count"
    fi
done < "$maxfile"

if [ -n "$GITHUB_STEP_SUMMARY" ]; then
    {
        echo "### Type warnings"
        echo '```'
        printf '%s\n' "$summary" | sed '/^$/d'
        echo '```'
    } >> "$GITHUB_STEP_SUMMARY"
fi

if [ "$failed" = 1 ]; then
    echo "There are more type warnings than before. Fix the new ones (listed above)."
    exit 1
fi
if [ -n "$lower" ]; then
    echo "Fewer type warnings than the maximum: lower in $maxfile:$lower"
fi
