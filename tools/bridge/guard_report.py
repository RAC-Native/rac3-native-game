#!/usr/bin/env python3
"""The bridge guard's report, the shared engine's since stage A3: engine/tools/bridge/guard_report.py (docs/native.md).

This file keeps the old path working: the same arguments, RAC3's binary (build/rac3-native) when --binary is not given.
"""
import os
import sys

TOOLS = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../engine/tools/bridge"))
if not os.path.isfile(os.path.join(TOOLS, "guard_report.py")):
    print(f"{TOOLS}/guard_report.py: not there (git submodule update --init)", file=sys.stderr)
    sys.exit(2)
sys.path.insert(0, TOOLS)
import guard_report  # noqa: E402  (the engine's: its folder comes first)

if __name__ == "__main__":
    guard_report.main(binary="build/rac3-native", anchor="rac3_bridge_guard_anchor")
