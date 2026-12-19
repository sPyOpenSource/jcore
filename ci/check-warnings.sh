#!/bin/sh
# Compare the warnings in a log with an agreed maximum.  A warning from a
# header counts once, however many files include it.  Fails when there are
# more warnings than the maximum; lower the maximum when warnings have been
# fixed.
#
# Usage: ci/check-warnings.sh build.log ci/max-warnings
#        ci/check-warnings.sh analyze.log ci/max-analyzer-findings analyzer
#
# With "analyzer", only clang analyzer findings count (those that end in a
# checker name such as [core.NullDereference]), not compiler warnings.
set -e
log=${1:?log}
maxfile=${2:?file with the maximum}
max=$(cat "$maxfile")
if [ "$3" = analyzer ]; then
    what="clang analyzer findings"
    warnings=$(grep -E ': warning: .*\[[a-z]+\.[A-Za-z.]+\]$' "$log" | sort -u || true)
else
    what="compiler warnings"
    warnings=$(grep -E ': warning: ' "$log" | sort -u || true)
fi
count=$(printf '%s' "$warnings" | grep -c . || true)

echo "$count $what (maximum $max)"
if [ -n "$GITHUB_STEP_SUMMARY" ]; then
    {
        echo "### $count $what (maximum $max)"
        echo '```'
        printf '%s\n' "$warnings"
        echo '```'
    } >> "$GITHUB_STEP_SUMMARY"
fi

if [ "$count" -gt "$max" ]; then
    echo "There are more $what than before. Fix the new ones; the log says where."
    exit 1
fi
if [ "$count" -lt "$max" ]; then
    echo "Fewer $what than the maximum: lower $maxfile to $count."
fi
