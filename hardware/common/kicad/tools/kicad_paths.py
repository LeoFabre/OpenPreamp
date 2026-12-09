# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""Locate KiCad libraries without depending on a developer's home directory."""
import os
from pathlib import Path


def library_dir(kind):
    """Honor KiCad's library environment variables, then common install locations."""
    suffix = {'symbols': 'SYMBOL_DIR', 'footprints': 'FOOTPRINT_DIR'}[kind]
    candidates = []
    for version in range(12, 5, -1):
        value = os.environ.get('KICAD{}_{}'.format(version, suffix))
        if value:
            candidates.append(Path(value))
    for app in (Path.home() / 'Applications/KiCad/KiCad.app',
                Path('/Applications/KiCad/KiCad.app'),
                Path.home() / 'KiCad/KiCad.app'):
        candidates.append(app / 'Contents/SharedSupport' / kind)
    candidates.extend(Path(root) / kind for root in
                      ('/usr/share/kicad', '/usr/local/share/kicad', '/opt/homebrew/share/kicad'))
    for candidate in candidates:
        if candidate.is_dir():
            return str(candidate)
    raise FileNotFoundError('KiCad {} library not found; set KICAD9_{}'.format(kind, suffix))
