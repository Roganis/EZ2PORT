#!/bin/sh
# Run a list of scripts through the original and the port, one at a time -
# never both at once, the original's play is keyed on time and a concurrent
# port run pulled it to 48 fps - and compare each. Usage: batch.sh NAME...
# where scripts/NAME.osc exists; runs land under $EZ2_ORACLE_RUNS/NAME.
here=$(cd "$(dirname "$0")" && pwd)
for n in "$@"; do
    echo "=== $n  $(date +%H:%M:%S)"
    runs=${EZ2_ORACLE_RUNS:-/path/to/ez2oracle}
    # resumable: a half whose recording ended is kept
    if ! grep -q "^# ended" "$runs/$n/orig/frames.txt" 2>/dev/null; then
        python3 "$here/oracle.py" orig "$here/scripts/$n.osc" --run "$n" --pixels 3 --max-frames 16000 --timeout 540 2>&1 | grep "^oracle: /"
    fi
    if ! grep -q "^# ended" "$runs/$n/port/frames.txt" 2>/dev/null; then
        python3 "$here/oracle.py" port "$here/scripts/$n.osc" --run "$n" --pixels 3 --max-frames 16000 --timeout 540 2>&1 | grep "^oracle: /"
    fi
    python3 "$here/compare.py" "${EZ2_ORACLE_RUNS:-/path/to/ez2oracle}/$n" 2>&1 | sed -n '/^## Per screen/,/^## /p' | grep "^|"
    t=$(ls -t "/path/to/Final EX"/oracle-*.trace 2>/dev/null | head -1)
    [ -n "$t" ] && python3 "$here/tally.py" "$t"
    grep "KOOL\|chart zero" "${EZ2_ORACLE_RUNS:-/path/to/ez2oracle}/$n/port/ez2play.log" | head -4
done
