#!/bin/sh
# gate-reference.sh <fm1-8p clone> <commit>: prints the rows of fm18p_gate_expected.h, from fm1-8p's own tree at
# <commit> (never the copy vendored here), compiled as fm1-8p's Makefile compiles its host programs. Writes only to a
# temporary folder.
set -eu
[ $# = 2 ] || { echo "usage: $0 <fm1-8p clone> <commit>" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
git -C "$1" archive "$2" engine firmware/patch_codec.c firmware/patch_codec.h firmware/patch_store_tags.h \
	tests/vectors/records.txt Makefile | tar -x -C "$T"
mkdir "$T/fm1-8p" "$T/gate"
ln -s ../engine "$T/fm1-8p/engine"
ln -s ../firmware "$T/fm1-8p/firmware"
cp "$here/fm18p_gate.h" "$here/gate_reference.c" "$T/gate/"
cflags=$(sed -nE 's/^CFLAGS[[:space:]]*[:?]?=[[:space:]]*//p' "$T/Makefile" | head -1)
echo "# fm1-8p $2, cc ${cflags:--O2 -std=c99}" >&2
# shellcheck disable=SC2086
${CC:-cc} ${cflags:--O2 -std=c99} -I"$T/engine" -o "$T/ref" "$T/gate/gate_reference.c" "$T"/engine/*.c \
	"$T/firmware/patch_codec.c"
"$T/ref" < "$T/tests/vectors/records.txt"
