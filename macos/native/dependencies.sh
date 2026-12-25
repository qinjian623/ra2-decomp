#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Run with --help for the offline cache and precompiled resource options.
set -euo pipefail
exec python3 -B "$(dirname "$0")/prepare.py" "$@"
