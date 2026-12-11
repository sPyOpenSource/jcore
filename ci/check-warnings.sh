#!/bin/sh
# Compare the compiler warnings in a build log with the agreed maximum in
# ci/max-warnings.  A warning from a header counts once, however many files
# include it.  Fails when there are more warnings than the maximum; lower
# the maximum when warnings have been fixed.
#
# Usage: ci/check-warnings.sh build.log
set -e
log=${1:?build log}
max=$(cat "$(dirname "$0")/max-warnings")
warnings=$(grep -E ': warning: ' "$log" | sort -u)
count=$(printf '%s' "$warnings" | grep -c . || true)

echo "$count compiler warnings (maximum $max)"
if [ -n "$GITHUB_STEP_SUMMARY" ]; then
    {
        echo "### $count compiler warnings (maximum $max)"
        echo '```'
        printf '%s\n' "$warnings"
        echo '```'
    } >> "$GITHUB_STEP_SUMMARY"
fi

if [ "$count" -gt "$max" ]; then
    echo "There are more warnings than before. Fix the new ones; they are listed in the build log."
    exit 1
fi
if [ "$count" -lt "$max" ]; then
    echo "Fewer warnings than the maximum: lower ci/max-warnings to $count."
fi
