#!/bin/bash
# replay.sh <upstream bare clone> <engine diff> : the lanes' engine edits put on upstream as it was a year ago, then every upstream commit since merged over them one by one
set -u
UP=$1; D=$2; T=$(dirname $D)/replay; git -C $UP worktree list | grep -q "$T" || git -C $UP worktree add -q --detach $T $(git -C $UP rev-list -1 --before=2025-12-24 HEAD)
cd $T; git config user.name study; git config user.email study@invalid; git config rerere.enabled false
base=$(git rev-parse HEAD); echo "base $(git log -1 --format='%h %cs' $base)"
sed -E 's# (a|b)/deluge/src/# \1/src/#g' $D > /tmp/claude-1000/s/826781027805/scratchpad/mc/up.diff
# patch, not git apply: the context has DeluQ's other patches in it. The virtual analog file isn't in upstream yet then.
filterdiff() { awk '/^diff --git/ { keep = !/voice_virtual_analog/ } keep' ../up.diff; }
filterdiff | patch -p1 -F3 --no-backup-if-mismatch | grep -vE '^patching'; git add -u; echo "applied to the oldest: $(git diff --cached --shortstat)"
git commit -qam "lanes on the oldest"
n=0; c=0
for u in $(git -C $UP rev-list --reverse --first-parent $base..HEAD 2>/dev/null || true); do :; done
for u in $(git -C $UP rev-list --reverse --first-parent $base..main); do n=$((n+1)); if ! git merge -q -m "merge $u" $u >/dev/null 2>&1; then c=$((c+1)); echo "CONFLICT $(git log -1 --format='%h %cs %s' $u): $(git diff --name-only --diff-filter=U | tr '\n' ' ')"; git diff | head -40; exit; fi; done
echo "$n merges, $c conflicts"; git diff --stat main HEAD | tail -8
