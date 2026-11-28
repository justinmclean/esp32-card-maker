#!/bin/bash
# Make the training data: no download, the engine invents it. Random rule sets are each
# tested with the full self-play test (300 random games, then 40 games of a strong player
# against a weak one), and those that pass are written with a quality score. Then
# prepare_rules.py keeps the best half of each family and writes the training files to
# $ESP32AI/data/rules.
#   6 processes x 3,000 tries, about 10,000 rule sets that pass (ours: 10,452); about 45
#   minutes on an 8-core laptop.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$HERE/.."
ESP32AI=${ESP32AI:-$HOME/esp32-ai}
TRIES=${TRIES:-3000}
mkdir -p "$ROOT/data"
c++ -std=c++17 -O2 -I"$ROOT/engine" "$ROOT/host/gen_data.cpp" -o "$ROOT/host/gen_data"
"$ROOT/host/gen_data" 2000 7 --check
for i in 1 2 3 4 5 6; do
    "$ROOT/host/gen_data" "$TRIES" $((200 + i)) > "$ROOT/data/part$i.tsv" &
done
wait
cat "$ROOT"/data/part*.tsv > "$ROOT/data/rulesets.tsv"
echo "$(wc -l < "$ROOT/data/rulesets.tsv") rule sets passed"
"$ESP32AI/.venv/bin/python" "$HERE/prepare_rules.py" "$ROOT/data/rulesets.tsv" "$ESP32AI/data/rules"
