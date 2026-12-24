#!/bin/sh
# After a CI build: trims the compiler cache to what this run used (ccache stamps an entry when it hits), and prints
# save=true or save=false (for $GITHUB_OUTPUT): whether it is worth saving as a new cache. ccache's own summary goes to
# stderr. GitHub drops the oldest caches past 10 GB in all, and if every run saves, pull requests push out master's, which
# every new branch starts from. A pull request's own cache also hides newer ones of master's from it. So:
# - master saves when it compiled anything the cache lacked;
# - a pull request saves only when that was more than a tenth of its compiles (a flag or a header most files include).
#   Its next push then starts warm. Otherwise that push starts from master's newest, and compiles those few again.
# Usage: scripts/ccache-trim.sh <event name>, with CCACHE_DIR set and pc-suites.sh's counters still in it.
# Tests: scripts/ccache-trim-test.sh.
stats=$(ccache --print-stats)
# The run began when pc-suites.sh zeroed the counters; 5 s to spare. "Older than a day" kept a day of other builds'
# entries, four times what a build uses.
start=$(printf '%s\n' "$stats" | awk -F '\t' '$1 == "stats_zeroed_timestamp" { print $2 }')
[ "${start:-0}" = 0 ] || ccache --evict-older-than $(($(date +%s) - start + 5))s >&2
ccache -s >&2
percent=0
[ "${1:-}" != pull_request ] || percent=10
printf '%s\n' "$stats" | awk -F '\t' -v percent=$percent '
	$1 ~ /^(direct|preprocessed)_cache_hit$/ { hits += $2 }
	$1 == "cache_miss" { misses += $2 }
	END { print "save=" (100 * misses > percent * (hits + misses) ? "true" : "false") }'
