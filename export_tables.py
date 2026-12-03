"""Export Q tables as raw float32 so that Unreal (-OppOpeningTable / -OppDefenseTable) can read them.

Usage: python export_tables.py <opening_q.npy> <defense_q.npy> <out_prefix>
Writes <out_prefix>_opening.bin (4*4*10*48*23 floats) and <out_prefix>_defense.bin (4*9*3*9*5 floats).
"""
import sys
from pathlib import Path

import numpy as np


def expand_defense(q):
    """Defense tables to the current layout (4, 9, 3, 9, 5).

    (4,3,3,2,5): the second axis becomes step + 3 * attack class (each class starts with the old step values).
    (4,9,3,2,5): the fourth axis becomes posture level * 3 + last defense; level 0 (low) takes the old Low=1
    values, levels 1 and 2 take Low=0, and every last-defense value copies the same numbers."""
    if q.shape == (4, 3, 3, 2, 5):
        q = np.tile(q, (1, 3, 1, 1, 1))
    if q.shape == (4, 9, 3, 2, 5):
        q = np.stack([q[:, :, :, 1 if level == 0 else 0] for level in range(3) for _ in range(3)], axis=3)
    return q


def expand_opening(q):
    """Opening tables (4,4,10,2,23) -> (4,4,10,6,23): the fourth axis becomes low + 2 * opponent habit
    (0 unclear, 1 guards, 2 dodges); every habit starts with the same values."""
    if q.shape == (4, 4, 10, 2, 23):
        q = np.tile(q, (1, 1, 1, 3, 1))
    # (4,4,10,6,23) -> (4,4,10,48,23): the fourth axis becomes low + 2*habit + 6*previous attack group (8 groups)
    return np.tile(q, (1, 1, 1, 8, 1)) if q.shape == (4, 4, 10, 6, 23) else q


def main(opening, defense, prefix):
    q_open = expand_opening(np.load(opening).astype(np.float32))
    q_def = expand_defense(np.load(defense).astype(np.float32))
    assert q_open.shape == (4, 4, 10, 48, 23), q_open.shape
    assert q_def.shape == (4, 9, 3, 9, 5), q_def.shape
    Path(prefix).parent.mkdir(parents=True, exist_ok=True)
    q_open.tofile(f"{prefix}_opening.bin")
    q_def.tofile(f"{prefix}_defense.bin")
    print(f"{prefix}_opening.bin {q_open.size} floats, {prefix}_defense.bin {q_def.size} floats")


if __name__ == "__main__":
    main(*sys.argv[1:4])
