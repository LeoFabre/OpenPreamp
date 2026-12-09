#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Alias historique : voir check_nexus_lib.py."""
import runpy, pathlib
runpy.run_path(str(pathlib.Path(__file__).with_name("check_nexus_lib.py")), run_name="__main__")
