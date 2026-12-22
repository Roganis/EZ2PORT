#!/bin/sh
# Run a test and say so when its exit status is a failure.
#
# SPDX-License-Identifier: GPL-3.0-or-later
# Part of the EZ2DECOMP port. See ../LICENSE.
#
# A CTest with a PASS_REGULAR_EXPRESSION passes on the text alone: a program
# that printed PASSED and then crashed counted as a pass. This prints a line
# every such test's FAIL_REGULAR_EXPRESSION names (the end of CMakeLists.txt).
"$@"
rc=$?
[ "$rc" -eq 0 ] || [ "$rc" -eq 77 ] || echo "EXIT STATUS $rc"
exit "$rc"
