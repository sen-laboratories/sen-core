#!/bin/sh
# SPDX-License-Identifier: MIT
# SPDX-FileCopyrightText: 2026 SEN Labs e.U.
#
# Checks how the access level is set on files and folders (the work of "Set Access to…"), see AccessApplyTest.cpp. Does not start or stop anything; works in a folder of its own that it removes.
SRC=${SRC:-$(dirname "$0")}
HEADERS=/boot/home/config/non-packaged/develop/headers
g++ -std=c++17 -Wall -Wno-multichar -I$HEADERS -o /tmp/access-apply-test $SRC/AccessApplyTest.cpp $SRC/../../src/access/AccessApply.cpp -lbe 2>&1 | grep -E "error|Error" | head -20
[ -x /tmp/access-apply-test ] || { echo "FAIL the test did not compile"; exit 1; }
/tmp/access-apply-test
