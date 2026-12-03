#!/bin/bash
# Train the rule model (about a minute on a laptop CPU) and export it for the device:
# firmware/model/model.bin, firmware/model/tokenizer.json and firmware/src/rule_vocab.h.
# Needs justinmclean/esp32-ai (or slvDev's esp32-ai with esp32-ai.patch applied), and the
# data from make_data.sh.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ESP32AI=${ESP32AI:-$HOME/esp32-ai}
STEPS=${STEPS:-3000}
cd "$ESP32AI"
# Small enough that the CPU is as quick as a GPU. Rule sets are short, so training windows
# need no alignment (ESP32AI_ALIGN_EOT=0).
ESP32AI_DEVICE=cpu ESP32AI_DATA=data/rules ESP32AI_ALIGN_EOT=0 PYTHONPATH=src \
    .venv/bin/python research/tinystories/train.py --arm ple --vocab 256 --d-model 64 --n-layers 4 \
    --n-heads 4 --ple-dim 32 --target-core 100000 --batch-size 64 --seq-len 32 --steps "$STEPS" \
    --eval-every 500 --tag rules
PYTHONPATH=src .venv/bin/python "$HERE/export_model.py" runs/ple-rules-s0.pt data/rules/vocab-256/tokenizer.json
