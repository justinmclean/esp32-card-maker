#!/usr/bin/env python3
"""Turn generated rule sets into training files for the esp32-ai trainer.

Keeps the best half by quality score (data/rulesets.tsv from gen_data), so the model
learns from games that are fair and reward skill, not just ones that pass.

    $ESP32AI/.venv/bin/python training/prepare_rules.py data/rulesets.tsv $ESP32AI/data/rules
"""
import json
import random
import sys
from pathlib import Path

import numpy as np

VOCAB = 256          # 197 tokens, padded
SEQ = 32             # longest rule set (shedding) is 28 tokens plus <eot>


def main():
    src, out_root = Path(sys.argv[1]), Path(sys.argv[2])
    here = Path(__file__).resolve().parent   # vocab.txt and grammar.txt from gen_data
    vocab = (here / "vocab.txt").read_text().split("\n")[:-1]
    tid = {t: i for i, t in enumerate(vocab)}
    rows = [l.split("\t") for l in src.read_text().splitlines() if l.strip()]
    # Skip lines that are incomplete (a generator still writing) or use unknown tokens.
    rows = [r for r in rows if len(r) == 2 and all(t in tid for t in r[1].split())
            and r[1].split()[-1].startswith("name_b=")]
    # The best half within each family: shedding games score lower on skill, and ranking
    # them all together would leave the model inventing almost only trick games.
    keep = []
    for fam in sorted({r[1].split()[0] for r in rows}):
        part = sorted((r for r in rows if r[1].startswith(fam)), key=lambda r: -float(r[0]))
        best = part[: len(part) // 2]
        # Balance the families: repeat a small family's rule sets (up to 15 times) so it
        # makes up a fair share of training. Collecting and capturing have small rule spaces,
        # so a few hundred examples, repeated, cover them.
        reps = max(1, min(15, 2500 // max(1, len(best))))
        keep += best * reps
        print(f"{fam}: {len(part):,} rule sets, keeping the best {len(best):,} "
              f"(score {float(best[-1][0]):.2f} and up), x{reps}")
    random.seed(0)
    random.shuffle(keep)
    seqs = []
    for _, toks in keep:
        ids = [tid[t] for t in toks.split()] + [tid["<eot>"]]
        assert len(ids) <= SEQ
        seqs.append(ids)
    n_val = max(200, len(seqs) // 50)
    out = out_root / f"vocab-{VOCAB}"
    out.mkdir(parents=True, exist_ok=True)
    for name, part in (("val", seqs[:n_val]), ("train", seqs[n_val:])):
        np.array([i for s in part for i in s], dtype=np.uint16).tofile(out / f"{name}.bin")
    # The trainer hashes tokenizer.json to tie a checkpoint to its token layout.
    json.dump({"type": "rules", "vocab": vocab, "eot": tid["<eot>"],
               "grammar": (here / "grammar.txt").read_text().splitlines()},
              open(out / "tokenizer.json", "w"), indent=1)
    print(f"wrote {out}: train {len(seqs) - n_val:,} rule sets, val {n_val:,}")


if __name__ == "__main__":
    main()
