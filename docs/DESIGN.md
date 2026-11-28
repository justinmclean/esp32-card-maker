# Card Maker

The CoreS3 invents a card game for a standard deck, explains the rules, and plays it
against you.

## How it works

1. **A rule set is written** by a small model trained on good rule sets, as tokens
   (`engine/ruletokens.h`) that map one to one onto the JSON format below.
2. **The engine tests it** by playing games against itself. Rule sets whose games never
   end, end in a few turns, or where the first player nearly always wins are thrown
   away.
3. **The rules are shown** as readable text made from the same JSON, so what you read is
   exactly what the engine plays.
4. **You play against the device.** It picks moves by playing out many random
   continuations of the game from each legal move and choosing the move that wins most
   often (Monte Carlo search). It samples what your hidden cards might be rather than
   looking at them, so it plays fair.

The engine is plain C++ with no Arduino code, so the same source runs on the Mac (fast
testing of thousands of rule sets) and on the device.

## Scope

Two players: you and the device. Four families of game:

- **Shedding** (Crazy Eights, Uno-style): be first to play all your cards.
- **Tricks** (Whist-style): each round both players play one card, the higher card of
  the suit led wins the trick, unless a trump is played.
- **Collecting** (Rummy-style): draw and discard until your whole hand is sets and runs.
- **Capturing** (Scopa or Casino-style): take cards from the table by matching rank or
  by adding up.

The examples and tables below cover shedding and tricks; collecting and capturing work
the same way with their own fields (`meld`, `wild`, `capture`, `aim`, `sweep`, `table`),
listed in `engine/ruletokens.h`.

## Rule-set format

```json
{
  "name": "Crow's Gambit",
  "family": "shed",
  "deck":   {"jokers": 2, "remove": []},
  "deal":   7,
  "shed": {
    "match": ["suit", "rank"],
    "stuck": "draw_one",
    "powers": {"8": "wild", "2": "draw_two", "J": "skip", "joker": "wild"}
  },
  "scoring": {"type": "cards_left", "target": 50}
}
```

```json
{
  "name": "Three Lanterns",
  "family": "tricks",
  "deck":   {"jokers": 0, "remove": ["2", "3", "4", "5", "6"]},
  "deal":   8,
  "tricks": {"trump": "turn_up", "follow_suit": true, "goal": "most"},
  "scoring": {"type": "per_hand", "target": 3}
}
```

### Fields

| Field | Values | Meaning |
|---|---|---|
| `family` | `shed`, `tricks` | the kind of game |
| `deck.jokers` | 0, 1, 2 | jokers added |
| `deck.remove` | ranks | ranks taken out (a 32-card deck removes 2 to 6) |
| `deal` | 3 to 12 | cards each; must fit the deck |
| `shed.match` | any of `suit`, `rank`, `colour`, `higher`, `adjacent` | a card may be played on the pile if it meets **any** listed test |
| `shed.stuck` | `draw_one`, `draw_until`, `pass` | when you cannot play: draw one (and play it if you can), draw until you can, or pass |
| `shed.powers` | rank or `joker` to a power | see below |
| `tricks.trump` | `none`, `turn_up`, `hearts`, `spades`, ... | trump suit: none, the suit of a card turned up after the deal, or a fixed suit |
| `tricks.follow_suit` | true, false | must you play the suit led if you can |
| `tricks.goal` | `most`, `fewest`, `avoid_hearts` | win the most tricks, the fewest, or avoid taking hearts (each heart in your tricks is a point against you) |
| `scoring.type` | `win_hand`, `cards_left`, `per_hand` | one hand decides it; the loser scores the cards left in hand (first to `target` loses); or one point per hand won (first to `target` wins) |

### Powers (shedding)

| Power | Effect (two players) |
|---|---|
| `wild` | can be played on anything; you name the suit that must follow |
| `skip` | the other player misses their turn, so you play again |
| `draw_two` | the other player draws two and misses their turn |
| `draw_four` | wild, and the other player draws four and misses their turn |
| `reverse` | with two players, the same as skip |
| `swap` | you swap hands with the other player |
| `peek` | you see the other player's hand until your next turn |

## Is a rule set any good?

`test_rules` in `engine/rulegen.h`. Keep the rule set only if, over 300 games of random
play:

- no more than 1% of games hit the turn limit;
- the average game lasts between 10 and 120 turns;
- the first player wins between 35% and 65% of games;
- no more than a quarter are draws;

and, over 40 games of a Monte Carlo player with 20 playouts a move against one with 2,
the stronger player scores at least 60%, so skill matters. Training data passes all of
this; the device, to stay fast, runs only the random-play checks, over 100 games.
