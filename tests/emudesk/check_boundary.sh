#!/bin/sh
# check_boundary.sh - wrapper used by "make emudesk-check"
#
# Copyright (C) 2026 The EmuTOS development team
#
# Authors:
#  FCB   Francis C Bullen
#
# This file is distributed under the GPL, version 2 or at your
# option any later version.  See doc/license.txt for details.
#
# usage: check_boundary.sh <nm> <object>...
exec python3 -I "$(dirname "$0")/check_boundary.py" "$@"
