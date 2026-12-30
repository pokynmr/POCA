#!/bin/sh
# POCA Copyright (c) 2026, The Regents of The University of Colorado
# Accented text round trip. Usage: roundtrip.sh path/to/CARA
# accented.cara is an ISO-8859-1 repository; check.lua is ISO-8859-1 too.
CARA=$1
cd "$(dirname "$0")" || exit 2
work=$(mktemp -d) || exit 2
trap 'rm -rf "$work"' EXIT
run() { # repository, script
	"$CARA" "$1" "$2" > "$work/log" 2>&1 &
	pid=$!
	( sleep 60; kill $pid 2>/dev/null ) >/dev/null 2>&1 &
	guard=$!
	wait $pid
	kill $guard 2>/dev/null; wait $guard 2>/dev/null
}
strip() { LC_ALL=C sed "s/modified='[^']*'/modified=''/" "$1"; }

RESULT=$work/result SAVED=$work/first.cara run accented.cara check.lua
cat "$work/result"
[ -s "$work/first.cara" ] || { echo "FAIL nothing saved"; cat "$work/log"; exit 1; }
printf 'cara:save( os.getenv( "SAVED" ) )\nos.exit( 0 )\n' > "$work/save.lua"
SAVED=$work/second.cara run "$work/first.cara" "$work/save.lua"
SAVED=$work/untouched.cara run accented.cara "$work/save.lua"

status=0
grep -q FAIL "$work/result" && status=1
same() {
	strip "$1" > "$work/a"; strip "$2" > "$work/b"
	if cmp -s "$work/a" "$work/b"; then echo "ok   $3"; else echo "FAIL $3"; diff "$work/a" "$work/b"; status=1; fi
}
if LC_ALL=C grep -q "&#xfffd;" "$work/first.cara"; then echo "FAIL text lost on save"; status=1; else echo "ok   no text lost on save"; fi
if [ "$(LC_ALL=C grep -c "one $(printf '\351') two" "$work/first.cara")" = 3 ]; then echo "ok   script bytes saved as ISO-8859-1"; else echo "FAIL script bytes saved as ISO-8859-1"; status=1; fi
same accented.cara "$work/untouched.cara" "load and save leaves the file unchanged"
same "$work/first.cara" "$work/second.cara" "accented and Greek text survives a second round trip"
exit $status
