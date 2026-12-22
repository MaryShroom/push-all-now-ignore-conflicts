#!/usr/bin/env bash
# Measures how much CPU a process uses while it sits idle, and how often it
# wakes up. PANIC is meant to be event-driven, so both should stay near zero.
#
# Attach to a running PANIC (open a folder and a file, click into the editor,
# then leave it alone):
#     tools/idle-cpu.sh -p "$(pidof panic)" -s 10
#
# Or start ./build/panic for an empty window. Extra arguments go to it:
#     tools/idle-cpu.sh -s 10 /path/to/folder
#
# Leave the mouse and keyboard alone while it samples. Pointer movement over the
# window sends hundreds of events a second and reads as high CPU (it did once).
#
# Options: -p PID to attach, -s SECONDS to sample (default 10), -w SECONDS to
# wait before sampling when starting it (default 3). Set PANIC_BIN to use a
# different binary. Uses /proc only, so it needs Linux.
#
# Exit status is 1 if CPU use over the sample is above IDLE_MAX_CPU_PCT
# (default 0.1), and 2 if the measurement could not be made.

set -u

usage() { sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'; }

seconds=10
settle=3
pid=
while getopts "p:s:w:h" opt; do
    case $opt in
        p) pid=$OPTARG ;;
        s) seconds=$OPTARG ;;
        w) settle=$OPTARG ;;
        h) usage; exit 0 ;;
        *) usage >&2; exit 2 ;;
    esac
done
shift $((OPTIND - 1))

if ! [[ $seconds =~ ^[0-9]+$ ]] || ((seconds < 1)); then
    echo "-s must be a whole number of seconds, 1 or more" >&2
    exit 2
fi
if ! [[ $settle =~ ^[0-9]+$ ]]; then
    echo "-w must be a whole number of seconds" >&2
    exit 2
fi

before=
after=
launched=
cleanup() {
    rm -f "$before" "$after"
    if [[ -n $launched ]]; then
        kill "$pid" 2>/dev/null
    fi
}
trap cleanup EXIT

if [[ -z $pid ]]; then
    bin=${PANIC_BIN:-./build/panic}
    if [[ ! -x $bin ]]; then
        echo "cannot run $bin (build it first, or set PANIC_BIN)" >&2
        exit 2
    fi
    "$bin" "$@" &
    pid=$!
    launched=1
    echo "started $bin (pid $pid), waiting ${settle}s for it to settle"
    sleep "$settle"
fi

if [[ ! -d /proc/$pid/task ]]; then
    echo "no running process with pid $pid" >&2
    exit 2
fi

tick=$(getconf CLK_TCK)

# One line per thread: tid, name, CPU time in ns, voluntary context switches.
# A voluntary switch is the thread going to sleep, so it counts wakeups.
snapshot() {
    local dir tid name cpu vol
    for dir in /proc/"$pid"/task/*; do
        tid=${dir##*/}
        name=$(cat "$dir/comm" 2>/dev/null) || continue
        vol=$(awk '/^voluntary_ctxt_switches/ { print $2 }' "$dir/status" 2>/dev/null) || continue
        if [[ -r $dir/schedstat ]] && read -r cpu _ < "$dir/schedstat"; then
            :
        else
            # Fall back to clock ticks. The name can contain spaces, so skip
            # past its closing parenthesis before counting fields.
            cpu=$(awk -v t="$tick" '{ sub(/^.*\) /, ""); printf "%d", ($12 + $13) * 1000000000 / t }' \
                "$dir/stat" 2>/dev/null) || continue
        fi
        printf '%s\t%s\t%s\t%s\n' "$tid" "$name" "$cpu" "$vol"
    done
}

before=$(mktemp)
after=$(mktemp)

echo "sampling pid $pid for ${seconds}s"
snapshot > "$before"
sleep "$seconds"
if [[ ! -d /proc/$pid/task ]]; then
    echo "process $pid exited during the measurement" >&2
    exit 2
fi
snapshot > "$after"

awk -F'\t' -v secs="$seconds" -v limit="${IDLE_MAX_CPU_PCT:-0.1}" '
    NR == FNR { cpu0[$1] = $3; vol0[$1] = $4; next }
    ($1 in cpu0) {
        dc = $3 - cpu0[$1]
        dv = $4 - vol0[$1]
        cpu += dc
        vol += dv
        threads++
        if (dv > 0 || dc > 0) {
            name[$1] = $2
            tv[$1] = dv
            tc[$1] = dc
        }
    }
    END {
        pct = cpu / (secs * 1e9) * 100
        printf "threads sampled: %d\n", threads
        printf "CPU:     %.3f%% (%.2f ms over %d s)\n", pct, cpu / 1e6, secs
        printf "wakeups: %.1f/s\n", vol / secs
        for (t in name)
            printf "  %-18s %6.1f wakeups/s  %8.3f ms CPU\n", name[t], tv[t] / secs, tc[t] / 1e6
        if (pct > limit) {
            printf "FAIL: CPU is above %s%%\n", limit
            exit 1
        }
        print "OK: idle CPU is within the limit"
    }
' "$before" "$after"
