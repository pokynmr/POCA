#!/bin/sh
# POCA Copyright (c) 2026, The Regents of The University of Colorado
# Open and Save of POKY projects through the main window (macOS).
# Usage: app.sh path/to/build [path/to/Qt]
# Links app.cpp with the objects of a finished POCA build.
build=$(cd "$1" && pwd) || exit 2
qt=${2:-$HOME/Qt/6.9.3/macos}
src=$(cd "$(dirname "$0")/../.." && pwd) || exit 2
work=$(mktemp -d) || exit 2
trap 'rm -rf "$work"' EXIT
flags="-std=gnu++17 -w -I$src/NAF -I$src/NAF/Qt3Compat -I$src/CARA -F$qt/lib"
libs=
for m in QtCore QtGui QtWidgets QtPrintSupport QtSvg; do
	flags="$flags -I$qt/lib/$m.framework/Headers"
	libs="$libs -framework $m"
done
objs=$(ls "$build"/tmp/*.o | grep -v '/mainAida\.o$')
clang++ $flags "$src/tests/poky/app.cpp" $objs -o "$work/app" -Wl,-rpath,"$qt/lib" $libs \
	-framework AppKit -framework ApplicationServices -framework OpenGL || exit 2
POCA_SCREEN= QT_QPA_PLATFORM=offscreen "$work/app" 2> "$work/log"
status=$?
[ $status -eq 0 ] || { echo "exit $status"; tail -5 "$work/log"; }
exit $status
