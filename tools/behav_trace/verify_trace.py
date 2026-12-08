#!/usr/bin/env python3
"""The behaviour traces' comparer, the shared engine's since stage A3: engine/tools/behav_trace/verify_trace.py (docs/native.md).

This file keeps the old path working, as a command (the same arguments) and as a module.
"""
import importlib.util
import os
import runpy
import sys

TOOL = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../engine/tools/behav_trace/verify_trace.py"))
if not os.path.isfile(TOOL):
    print(f"{TOOL}: not there (git submodule update --init)", file=sys.stderr)
    sys.exit(2)
if __name__ == "__main__":
    runpy.run_path(TOOL, run_name="__main__")
else:
    _spec = importlib.util.spec_from_file_location(__name__, TOOL)
    sys.modules[__name__] = importlib.util.module_from_spec(_spec)  # (import gives its caller this one)
    _spec.loader.exec_module(sys.modules[__name__])
