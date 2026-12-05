# ESP32 Card Maker

The M5Stack CoreS3 invents a new card game for a standard deck, explains the rules, and
plays it against you. A small model on the ESP32-S3 writes the rules; a rules engine on
the same chip tests them by playing games against itself before you ever see them.

| Invent a game | Read the rules | Play |
|---|---|---|
| ![](docs/menu.png) | ![](docs/rules.png) | ![](docs/tricks.png) |

## What it makes

Four families of game, each with many variations:

- **Shedding** (like Crazy Eights): be first to play all your cards. Which cards may follow
  which, what happens when you're stuck, and which ranks have powers (wild, skip, draw two,
  swap hands...) all vary.
- **Tricks** (like Whist or Hearts): win the most tricks, the fewest, or avoid hearts, with
  or without trumps and following suit.
- **Collecting** (like Rummy): draw and discard until your hand is all sets and runs.
- **Capturing** (like Scopa or Casino): take cards from the table by matching rank or by
  adding up.

Every game gets a name built from its rules, a rules screen you can open during play, and
you can save the games you like (up to 24) and replay them later.

| Collecting | Capturing | Saved games |
|---|---|---|
| ![](docs/collecting.png) | ![](docs/capturing.png) | ![](docs/saved.png) |

## The model

The trained model is in this repo: **`firmware/model/model.bin`** (82 KB), with
`firmware/model/tokenizer.json` (its 215 rule tokens). The same files, with a model card,
are on Hugging Face: [jmclean/esp32-card-maker](https://huggingface.co/jmclean/esp32-card-maker).

That is small for a generative model: the other ESP32 text models on Hugging Face are
mostly 1 to 15 MB. It gets away with it because its job is narrow, and the engine does
the rest.

Narrow doesn't mean few games. Counting every combination of rules the model can write
that the engine accepts, there are about 59 quadrillion (5.9 x 10^16) possible games,
ignoring the name, powers on ranks a 32-card deck removes, and a joker's power when there
are no jokers. Most of that variety is in shedding games: each of the 13 ranks can have
one of 8 powers (including none), which alone gives 8^13, about 550 billion. Tricks,
collecting and capturing games come to about 29,000 between them. The model still picks
the four kinds about evenly, because training repeats the smaller families' rule sets: in
400 games from `host/play`, each came up between 21% and 30% of the time. Many games are
close variants (the same game with a different deal size), and not all pass the engine's
tests.

`model.bin` is the device format: 4-bit weights in the layout from
[slvDev/esp32-ai](https://github.com/slvDev/esp32-ai). The inference code in
`firmware/src` (`llm.h`, `llm_s3.h` and `llm_s3_dot.S`) is from
[justinmclean/esp32-ai](https://github.com/justinmclean/esp32-ai) at commit `074f6bd`,
which adds the ESP32-S3's vector instructions and a quantised attention cache: writing a
rule set went from 0.12 to 0.35 seconds down to 0.06. To fine-tune it further, start from
the full-precision weights in **`weights/card-maker.safetensors`**; `training/weights.py`
turns them into a checkpoint training can start from.

## How it works

1. **The model writes a rule set** as up to 28 tokens, one per rule
   (`family=shed deal=7 match_suit=1 power_8=wild ...`). Decoding is constrained, so every
   rule set it writes is complete and valid. This takes 0.2 to 0.5 seconds on the device.
2. **The engine tests it** by playing 100 quick games against itself: the games must end,
   last a sensible length, not favour the first player, and not end in too many draws.
   If a rule set fails, the model writes another.
3. **The rules are shown** as text made from the same rule set, so what you read is exactly
   what the engine plays.
4. **The device plays you** with Monte Carlo search: for each legal move it plays out 200
   random games and picks the move that wins most often. It guesses at your hidden cards
   rather than looking at them, so it plays fair.

The engine (`engine/`) is plain C++ with no Arduino code, so the same source runs on a
computer and on the device.

### Where the training data comes from

There is no collection of card game rules in a form a program can play, so the training
data is made by the engine itself: random rule sets, each tested with a longer self-play
test that also checks skill matters (a player that thinks harder must reliably beat one
that barely thinks). Those that pass are scored for skill, fairness and game length, and
the model trains on the best half of each family: 5,226 rule sets.

### How good is it?

Tested on 400 rule sets from the model and 400 random ones. First with the full
self-play test (`host/eval_rules.cpp`), then the way the device works: its quick checks,
then the skill test on whatever those let through (`host/filter_eval.cpp`):

| | Model | Random rules |
|---|---|---|
| Pass the full test | 70% | 50% |
| Device accepts | 95% | 77% |
| Of those, skill matters | 74% | 68% |

So the model's main gains are fewer rejected ideas and more games where playing well pays
off, most of all in capturing games (skill matters in 90% of those the device accepts,
against 68% for random rules). Shedding games are the hardest to get right: skill matters
in only 38% of them (28% for random rules).

## Run it

### On a computer (no ESP32 needed)

`host/play.cpp` loads the same model file, runs the same inference code, sampling and
rules engine as the device, and plays you in the terminal. It only needs a C++ compiler.
From the repo root:

```bash
c++ -std=c++17 -O2 -Iengine host/play.cpp -o play
```

```bash
./play
```

It invents a game, prints the rules, then lists your legal moves each turn: type a move's
number, `r` for the rules or `q` to quit. `./play -f tricks` asks for a kind of game
(`shed`, `tricks`, `collect` or `capture`), `-s 7` sets the seed, and `--watch` has the
computer play both sides.

There is no headless ESP32 build: without a CoreS3, use this version.

### On an M5Stack CoreS3 (screen and touch)

Needs [PlatformIO](https://platformio.org). From `firmware/`:

```bash
pio run -e m5stack-cores3 -t upload_model
```

```bash
pio run -e m5stack-cores3 -t upload
```

The model goes into flash at 0x890000, inside the `model` partition in `partitions.csv`,
so it can share that partition with other models. Over serial (115200) you can also play
by typing: `invent`, `play 3` (card 3 of your hand), `draw`, `suit hearts`, `next`,
`rules`. `tools/serial_play.py` plays a game from a terminal; `tools/screenshot.py` saves
the screen.

## Train it yourself

1. Clone [justinmclean/esp32-ai](https://github.com/justinmclean/esp32-ai), a fork of
   [slvDev/esp32-ai](https://github.com/slvDev/esp32-ai) with the training options this
   needs (another data folder, windows that start at each rule set, starting from saved
   weights, and CPU training), check out commit `75bc998`, the one this model was trained
   with, and set up its environment. The same changes are in `training/esp32-ai.patch`, for
   applying to slvDev's commit `52ebcbb` yourself.

   ```bash
   git clone https://github.com/justinmclean/esp32-ai.git ~/esp32-ai
   git -C ~/esp32-ai checkout 75bc998
   ```

2. Point `ESP32AI` at that checkout (default `~/esp32-ai`), then make the training data.
   Nothing is downloaded: the engine invents and tests the rule sets.

   ```bash
   training/make_data.sh
   ```

   This builds `host/gen_data`, tests 18,000 random rule sets (about 45 minutes on an
   8-core laptop) and writes the training files to `$ESP32AI/data/rules`.

3. Train and export the model into `firmware/model` (about a minute on a laptop CPU):

   ```bash
   training/train.sh
   ```

## Licences and credits

- **Code:** MIT (`LICENSE`). `firmware/src/llm.h`, `llm_s3.h` and `llm_s3_dot.S` are from
  [justinmclean/esp32-ai](https://github.com/justinmclean/esp32-ai), a fork of
  [slvDev/esp32-ai](https://github.com/slvDev/esp32-ai), MIT (`LICENSE-esp32-ai`), with
  vector kernels from [msb-msb/esp32-ai](https://github.com/msb-msb/esp32-ai) (MIT).
- **Model:** MIT, like the code. It is trained only on rule sets this repo's engine
  generated.
