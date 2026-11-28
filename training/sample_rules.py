#!/usr/bin/env python3
"""Sample rule sets from a trained rule model, held to valid output (constrained decoding).

At each step only the tokens of the next field are allowed: the family first, then that
family's fields in order (data/grammar.txt), then <eot>. Every sample is a complete rule
set in the format from_tokens() reads.

    cd $ESP32AI && PYTHONPATH=src .venv/bin/python <repo>/training/sample_rules.py \
        runs/ple-rules-s0.pt data/rules/vocab-256/tokenizer.json 1000 1.3 > samples.txt
"""
import json
import sys

import torch

from model import Config, TinyLM


def main():
    run, layout_path, n = sys.argv[1], sys.argv[2], int(sys.argv[3])
    temperature = float(sys.argv[4]) if len(sys.argv) > 4 else 1.0
    torch.manual_seed(0)
    ck = torch.load(run, map_location="cpu", weights_only=False)
    model = TinyLM(Config(**ck["cfg"])).eval()
    model.load_state_dict(ck["state"])
    lay = json.load(open(layout_path))
    vocab = lay["vocab"]
    V = ck["cfg"]["vocab_size"]
    grammar = {g.split()[0]: g.split()[1:] for g in lay["grammar"]}

    def mask_for(prefix):
        m = torch.zeros(V, dtype=torch.bool)
        for i, t in enumerate(vocab):
            if t.startswith(prefix):
                m[i] = True
        return m

    family_mask = mask_for("family=")
    field_masks = {f: [mask_for(field + "=") for field in fields] for f, fields in grammar.items()}

    batch = 100
    with torch.no_grad():
        for start in range(0, n, batch):
            b = min(batch, n - start)
            seqs = [[] for _ in range(b)]
            idx = torch.full((b, 1), lay["eot"], dtype=torch.long)   # start after an <eot>
            steps = 1 + max(len(v) for v in grammar.values())
            for step in range(steps):
                logits = model(idx)[0][:, -1, :] / temperature
                for row in range(b):
                    if step == 0:
                        m = family_mask
                    else:
                        fam = vocab[seqs[row][0]]
                        masks = field_masks[fam]
                        if step - 1 >= len(masks):
                            continue
                        m = masks[step - 1]
                    logits[row, ~m] = -float("inf")
                nxt = torch.multinomial(torch.softmax(logits, -1), 1)
                for row in range(b):
                    fam = vocab[seqs[row][0]] if seqs[row] else None
                    if step == 0 or step - 1 < len(grammar[fam]):
                        seqs[row].append(int(nxt[row]))
                idx = torch.cat([idx, nxt], 1)
            for s in seqs:
                print(" ".join(vocab[i] for i in s))


if __name__ == "__main__":
    main()
