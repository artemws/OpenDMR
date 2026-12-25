"""src/services/tetra_phy.c's TETRA downlink receive on modelled recordings: tetra/c/check_rx.py does the checking"""
import subprocess
import sys

import pytest

from testlib import ROOT, need_module


def test_tetra_rx(compiler):
    need_module('numpy')
    need_module('scipy')
    try:
        r = subprocess.run([sys.executable, '-B', str(ROOT / 'tetra' / 'c' / 'check_rx.py')], cwd=str(ROOT),
                           env=dict(compiler.env, GCC=compiler.path), capture_output=True, text=True,
                           errors='replace', timeout=300)
    except subprocess.TimeoutExpired:
        pytest.fail('tetra/c/check_rx.py did not finish in 300 s', pytrace=False)
    if r.returncode:
        pytest.fail('tetra/c/check_rx.py exit %d\n%s' % (r.returncode, (r.stdout + r.stderr).strip()), pytrace=False)
