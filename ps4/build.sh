#!/usr/bin/env bash
# Build this tree for the PlayStation 4 with orbsdk. The work is in build-support/orbis/build.sh.
#
# SPDX-License-Identifier: MIT
set -euo pipefail
exec "$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)/build-support/orbis/build.sh" "$@"
