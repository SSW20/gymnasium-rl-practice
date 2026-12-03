"""Export Q tables as raw float32 so that Unreal (-OppOpeningTable / -OppDefenseTable) can read them.

Usage: python export_tables.py <opening_q.npy> <defense_q.npy> <out_prefix>
Writes <out_prefix>_opening.bin (4*4*10*2*23 floats) and <out_prefix>_defense.bin (4*9*3*2*5 floats).
"""
import sys
from pathlib import Path

import numpy as np


def expand_defense(q):
    """Old defense tables (4,3,3,2,5) -> (4,9,3,2,5): the second axis becomes step + 3 * attack class,
    every class starts with the old step values."""
    return np.tile(q, (1, 3, 1, 1, 1)) if q.shape == (4, 3, 3, 2, 5) else q


def main(opening, defense, prefix):
    q_open = np.load(opening).astype(np.float32)
    q_def = expand_defense(np.load(defense).astype(np.float32))
    assert q_open.shape == (4, 4, 10, 2, 23), q_open.shape
    assert q_def.shape == (4, 9, 3, 2, 5), q_def.shape
    Path(prefix).parent.mkdir(parents=True, exist_ok=True)
    q_open.tofile(f"{prefix}_opening.bin")
    q_def.tofile(f"{prefix}_defense.bin")
    print(f"{prefix}_opening.bin {q_open.size} floats, {prefix}_defense.bin {q_def.size} floats")


if __name__ == "__main__":
    main(*sys.argv[1:4])
