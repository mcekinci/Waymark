"""Reject optimization before loading release tooling."""
import os
import sys

if 'PYTHONOPTIMIZE' in os.environ or sys.flags.optimize:
    raise SystemExit('Unset PYTHONOPTIMIZE and run release tools without -O')
