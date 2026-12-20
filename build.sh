#!/bin/sh
# SPDX-License-Identifier: MIT
# SPDX-FileCopyrightText: 2026 SEN Labs e.U.
#
# Builds the SEN server (bin/sen_server), the application of the settings window (bin/sen_settings), SEN Flow (bin/sen_flow) and the dialog that sets the access level (bin/sen_access) with its Tracker add-on (bin/sen_access_addon) as a release: optimised, without the debugging code. Arguments are passed on to make.
#   ./build.sh          the release build, for package.sh
#   ./build.sh debug    a build with debugging code and symbols (make with its default settings)
set -e
cd "$(dirname "$0")"

JOBS=$(getarch >/dev/null 2>&1 && nproc 2>/dev/null || echo 2)

if [ "$1" = debug ]; then
	shift
	make -j"$JOBS" "$@"
	make -f Makefile.settings -j"$JOBS" "$@"
	make -f Makefile.access -j"$JOBS" "$@"
	make -f Makefile.accessaddon -j"$JOBS" "$@"
	exec make -f Makefile.flow -j"$JOBS" "$@"
fi
make -j"$JOBS" OPTIMIZE=FULL SYMBOLS=FALSE DEBUGGER=FALSE "$@"
make -f Makefile.settings -j"$JOBS" OPTIMIZE=FULL SYMBOLS=FALSE DEBUGGER=FALSE "$@"
make -f Makefile.access -j"$JOBS" OPTIMIZE=FULL SYMBOLS=FALSE DEBUGGER=FALSE "$@"
make -f Makefile.accessaddon -j"$JOBS" OPTIMIZE=FULL SYMBOLS=FALSE DEBUGGER=FALSE "$@"
exec make -f Makefile.flow -j"$JOBS" OPTIMIZE=FULL SYMBOLS=FALSE DEBUGGER=FALSE "$@"
