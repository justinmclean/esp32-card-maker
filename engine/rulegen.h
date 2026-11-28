// Random rule sets, JSON output, readable rules text and the self-play quality test.
#pragma once
#include "cards.h"

namespace cards {

// ---- random rule sets ---------------------------------------------------------------
const char *const NAME_A[] = {"Crow's", "Midnight", "Lantern", "Copper", "River", "Fox",
                              "Salt", "Thunder", "Paper", "Velvet", "Iron", "Moth",
                              "Harbour", "Saffron", "Bramble", "Quartz"};
const char *const NAME_B[] = {"Gambit", "Ladder", "Run", "Pact", "Court", "Drift", "Feast",
                              "Crown", "Rally", "Shuffle", "Gate", "Parade", "Trick",
                              "Wager", "Spiral", "Hollow"};

inline Rules random_rules(Rng &rng) {
    Rules r;
    r.name = std::string(NAME_A[rng.below(16)]) + " " + NAME_B[rng.below(16)];
    r.family = (Family)rng.below(N_FAMILIES);
    if (rng.below(3) == 0) r.removed = 0x1F;           // 32-card deck: no 2 to 6
    if (r.family == SHED) {
        r.jokers = rng.below(3);
        r.match = 0;
        const uint8_t opts[] = {M_SUIT, M_RANK, M_COLOUR, M_HIGHER, M_ADJACENT};
        while (!r.match) for (uint8_t o : opts) if (rng.below(3) == 0) r.match |= o;
        r.stuck = (Stuck)rng.below(3);
        int n_powers = rng.below(5);
        for (int i = 0; i < n_powers; i++) {
            int rank = rng.below(N_RANKS);
            if (r.removed >> rank & 1) continue;
            r.power[rank] = (Power)(1 + rng.below(N_POWERS - 1));
        }
        if (r.jokers) r.power[13] = rng.below(2) ? P_WILD : P_DRAW_FOUR;
        r.deal = 5 + rng.below(4);
        const Scoring sc[] = {S_WIN_HAND, S_CARDS_LEFT, S_PER_HAND};
        r.scoring = sc[rng.below(3)];
        r.target = r.scoring == S_CARDS_LEFT ? 50 + 25 * rng.below(3) : r.scoring == S_PER_HAND ? 2 + rng.below(3) : 1;
    } else if (r.family == TRICKS) {
        const int8_t trumps[] = {T_NONE, T_TURN_UP, T_TURN_UP, 0, 1, 2, 3};
        r.trump = trumps[rng.below(7)];
        r.follow_suit = rng.below(4) != 0;
        r.goal = (Goal)rng.below(3);
        if (r.goal == G_AVOID_HEARTS) r.trump = T_NONE;
        int max_deal = (r.deck_size() - 1) / 2;
        r.deal = std::min(max_deal, 5 + rng.below(9));
        r.scoring = rng.below(2) ? S_PER_HAND : S_WIN_HAND;
        r.target = r.scoring == S_PER_HAND ? 2 + rng.below(3) : 1;
    } else if (r.family == COLLECT) {
        r.removed = 0;                                   // runs need the low cards
        r.melds = 1 + rng.below(3);
        r.wild = (Wild)rng.below(3);
        r.jokers = r.wild == W_JOKERS ? 2 : 0;
        r.deal = rng.below(2) ? 7 : 10;
        r.scoring = rng.below(2) ? S_PER_HAND : S_WIN_HAND;
        r.target = r.scoring == S_PER_HAND ? 2 + rng.below(3) : 1;
    } else {
        r.capture = 1 + rng.below(3);
        r.aim = (Aim)rng.below(3);
        r.sweep = rng.below(2);
        r.table_start = rng.below(2) ? 4 : 0;
        const int deals[] = {3, 4, 6};
        r.deal = deals[rng.below(3)];
        r.scoring = rng.below(2) ? S_PER_HAND : S_WIN_HAND;
        r.target = r.scoring == S_PER_HAND ? 2 + rng.below(3) : 1;
    }
    return r;
}

// ---- names from the rules -----------------------------------------------------------
// A name that hints at how the game plays: a word for its most distinctive rule plus a
// word for its kind of game ("Wild Twos Rummy", "Diamond Court", "Counting Harvest").
// Chosen by a hash of the rules, not at random, so a game always keeps the same name.
std::string to_json(const Rules &r);

inline std::string rule_name(const Rules &r) {
    Rules plain = r;
    plain.name = "";
    uint32_t h = 2166136261u;
    for (char ch : to_json(plain)) { h ^= (uint8_t)ch; h *= 16777619u; }
    auto pick = [&](const std::vector<std::string> &v) { std::string w = v[h % v.size()]; h /= 7; return w; };
    std::vector<std::string> adj, noun;
    const char *suit_word[4] = {"Club", "Diamond", "Heart", "Spade"};
    if (r.family == SHED) {
        noun = {"Rush", "Dash", "Scramble", "Race", "Getaway", "Shuffle", "Sprint", "Stampede",
                "Bolt", "Flurry", "Dump", "Exodus"};
        bool wild = false, draw = false, swap = false, skip = false;
        for (int k = 0; k <= N_RANKS; k++) {
            wild |= r.power[k] == P_WILD;
            draw |= r.power[k] == P_DRAW_TWO || r.power[k] == P_DRAW_FOUR;
            swap |= r.power[k] == P_SWAP;
            skip |= r.power[k] == P_SKIP || r.power[k] == P_REVERSE;
        }
        if (swap) { adj.push_back("Swapper's"); adj.push_back("Trading"); }
        if (draw) { adj.push_back("Pile-Up"); adj.push_back("Stacking"); adj.push_back("Pick-Up"); }
        if (wild) { adj.push_back("Wild"); adj.push_back("Wildcard"); adj.push_back("Joker's"); }
        if (skip) { adj.push_back("Skipping"); adj.push_back("Leapfrog"); }
        if (r.match == M_HIGHER || r.match == (M_HIGHER | M_RANK)) adj.push_back("Climbing");
        if (r.match & M_ADJACENT) adj.push_back("Stepping");
        if (r.match & M_COLOUR) adj.push_back("Colour");
        if (r.jokers && adj.empty()) adj.push_back("Joker");
        if (r.removed) adj.push_back("Short");
        if (adj.empty()) adj = {"Quick", "Plain", "Simple"};
    } else if (r.family == TRICKS) {
        noun = {"Court", "Crown", "Tricks", "Duel", "Council", "Gambit", "Throne", "Joust",
                "Parley", "Treaty", "Siege", "Bargain"};
        if (r.goal == G_AVOID_HEARTS) {
            const std::vector<std::string> hearts = {"Heartless", "Heartbreak", "Cold-Hearted",
                                                     "Faint-Hearted", "Broken-Hearted", "Hard-Hearted"};
            std::string first = pick(hearts);
            return first + " " + pick(noun);
        }
        if (r.goal == G_FEWEST) { adj = {"Ducking", "Lowball", "Misere", "Dodging", "Shy", "Humble"}; }
        else if (r.trump >= 0) adj.push_back(suit_word[(int)r.trump]);
        else if (r.trump == T_TURN_UP) { adj = {"Turn-Up", "Turncoat"}; }
        else adj = {"Plain", "Open", "Honest", "Fair", "Even"};
        if (!r.follow_suit) adj.push_back("Loose");
        if (r.removed) adj.push_back("Short");
    } else if (r.family == COLLECT) {
        noun = {"Rummy", "Gathering", "Hoard", "Collection", "Harvest", "Muster", "Roundup",
                "Assembly", "Stash", "Set"};
        if (r.wild == W_TWOS) return h % 3 == 0 ? "Deuces Wild" : (h % 3 == 1 ? "Wild Twos " : "Deuces ") + pick(noun);
        if (r.wild == W_JOKERS) adj.push_back("Joker");
        if (r.melds == MELD_RUNS) { adj.push_back("Straight"); adj.push_back("Ladder"); }
        if (r.melds == MELD_SETS) { adj.push_back("Triples"); adj.push_back("Matching"); }
        if (r.deal >= 10) adj.push_back("Long");
        if (adj.empty()) adj = {"Classic", "Simple"};
    } else {
        noun = {"Raid", "Haul", "Catch", "Fishing", "Plunder", "Swoop", "Netting", "Heist",
                "Pickings", "Snatch"};
        if (r.capture == CAP_SUM) adj = {"Counting", "Adding", "Sums"};
        else if (r.capture == CAP_RANK) adj = {"Pairing", "Matching"};
        else adj = {"Double", "Two-Way"};
        if (r.aim == AIM_SPADES) adj.push_back("Spade");
        if (r.aim == AIM_POINTS) adj.push_back("Treasure");
        if (r.sweep) adj.push_back("Sweeping");
    }
    std::string a = pick(adj);
    return a + " " + pick(noun);
}

// ---- JSON (the DESIGN.md format) -----------------------------------------------------
inline std::string to_json(const Rules &r) {
    std::string j = "{\"name\": \"" + r.name + "\", \"family\": \"" +
                    FAMILY_NAME[r.family] + "\", ";
    j += "\"deck\": {\"jokers\": " + std::to_string(r.jokers) + ", \"remove\": [";
    bool first = true;
    for (int k = 0; k < N_RANKS; k++)
        if (r.removed >> k & 1) { j += std::string(first ? "" : ", ") + "\"" + RANK_NAME[k] + "\""; first = false; }
    j += "]}, \"deal\": " + std::to_string(r.deal) + ", ";
    if (r.family == SHED) {
        j += "\"shed\": {\"match\": [";
        const char *mn[] = {"suit", "rank", "colour", "higher", "adjacent"};
        first = true;
        for (int b = 0; b < 5; b++)
            if (r.match >> b & 1) { j += std::string(first ? "" : ", ") + "\"" + mn[b] + "\""; first = false; }
        const char *sn[] = {"draw_one", "draw_until", "pass"};
        j += std::string("], \"stuck\": \"") + sn[r.stuck] + "\", \"powers\": {";
        first = true;
        for (int k = 0; k <= N_RANKS; k++)
            if (r.power[k] != P_NONE) {
                j += std::string(first ? "" : ", ") + "\"" + (k == 13 ? "joker" : RANK_NAME[k]) +
                     "\": \"" + POWER_NAME[r.power[k]] + "\"";
                first = false;
            }
        j += "}}, ";
    } else if (r.family == COLLECT) {
        const char *mn[] = {"", "sets", "runs", "both"};
        const char *wn[] = {"none", "jokers", "twos"};
        j += std::string("\"collect\": {\"melds\": \"") + mn[r.melds] + "\", \"wild\": \"" +
             wn[r.wild] + "\"}, ";
    } else if (r.family == CAPTURE) {
        const char *cn[] = {"", "rank", "sum", "both"};
        const char *an[] = {"cards", "spades", "points"};
        j += std::string("\"capture\": {\"by\": \"") + cn[r.capture] + "\", \"aim\": \"" +
             an[r.aim] + "\", \"sweep\": " + (r.sweep ? "true" : "false") + ", \"table\": " +
             std::to_string(r.table_start) + "}, ";
    } else {
        std::string t = r.trump == T_NONE ? "none" : r.trump == T_TURN_UP ? "turn_up" : SUIT_NAME[(int)r.trump];
        const char *gn[] = {"most", "fewest", "avoid_hearts"};
        j += "\"tricks\": {\"trump\": \"" + t + "\", \"follow_suit\": " +
             (r.follow_suit ? "true" : "false") + ", \"goal\": \"" + gn[r.goal] + "\"}, ";
    }
    const char *scn[] = {"win_hand", "cards_left", "per_hand"};
    j += std::string("\"scoring\": {\"type\": \"") + scn[r.scoring] + "\", \"target\": " +
         std::to_string(r.target) + "}}";
    return j;
}

// ---- readable rules --------------------------------------------------------------------
inline std::string rules_text(const Rules &r) {
    std::string t = r.name + "\n\n";
    t += r.removed ? "Use a 32-card deck: take out the 2s to 6s" : "Use a full deck";
    if (r.jokers) t += std::string(" with ") + (r.jokers == 1 ? "one joker" : "two jokers");
    t += ". Deal " + std::to_string(r.deal) + " cards each.\n";
    if (r.family == SHED) {
        t += "Turn up the top card of the rest to start a pile. Be the first to get rid of all your cards.\n";
        t += "On your turn, play a card onto the pile if it ";
        const char *mt[] = {"matches its suit", "matches its rank", "is the same colour",
                            "is higher", "is one rank above or below"};
        std::vector<std::string> parts;
        for (int b = 0; b < 5; b++) if (r.match >> b & 1) parts.push_back(mt[b]);
        for (size_t i = 0; i < parts.size(); i++)
            t += (i ? (i + 1 == parts.size() ? " or " : ", ") : "") + parts[i];
        t += " (aces are high).\n";
        const char *st[] = {"If you can't play, draw a card, and play it if you can.",
                            "If you can't play, draw until you can, then play that card.",
                            "If you can't play, pass."};
        t += std::string(st[r.stuck]) + "\n";
        t += "If neither player can play, the next player may play any card.\n";
        const char *pt[] = {"", "is wild: play it on anything and name the next suit",
                            "makes the other player miss a turn",
                            "makes the other player draw two and miss a turn",
                            "is wild, and the other player draws four and misses a turn",
                            "reverses play (with two players, you go again)",
                            "swaps your hand with the other player's",
                            "lets you look at the other player's hand"};
        // "An 8", "an ace", "a jack", "a joker".
        const char *const rank_text[] = {"A 2", "A 3", "A 4", "A 5", "A 6", "A 7", "An 8", "A 9",
                                         "A 10", "A jack", "A queen", "A king", "An ace", "A joker"};
        for (int k = 0; k <= N_RANKS; k++)
            if (r.power[k] != P_NONE)
                t += std::string(rank_text[k]) + " " + pt[r.power[k]] + ".\n";
    } else if (r.family == COLLECT) {
        t += "Turn up the next card to start a discard pile. Be the first to make your whole hand into ";
        const char *mt[] = {"", "sets (three or four cards of a rank)",
                            "runs (three or more cards in a row in one suit, aces high)",
                            "sets (three or four of a rank) and runs (three or more in a row in one suit, aces high)"};
        t += std::string(mt[r.melds]) + ".\n";
        if (r.wild == W_JOKERS) t += "The jokers are wild: they stand for any card.\n";
        if (r.wild == W_TWOS) t += "Twos are wild: they stand for any card.\n";
        t += "On your turn, take the top card of the stock or the discard pile, then discard a card. "
             "If your hand is all ";
        t += r.melds == MELD_SETS ? "sets" : r.melds == MELD_RUNS ? "runs" : "sets and runs";
        t += " after you discard, you win.\n";
    } else if (r.family == CAPTURE) {
        if (r.table_start) t += "Deal " + std::to_string(r.table_start) + " cards face up on the table.\n";
        t += "On your turn, play a card. ";
        if (r.capture == CAP_RANK) t += "It captures every table card of the same rank. ";
        else if (r.capture == CAP_SUM)
            t += "It captures table cards that add up to its value (ace 1, jack 11, queen 12, king 13). ";
        else t += "It captures table cards of the same rank, or cards that add up to its value "
                  "(ace 1, jack 11, queen 12, king 13). ";
        t += "If it can capture, it must; otherwise it stays on the table.\n";
        t += "When both hands are empty, deal again from the stock. When the stock runs out, "
             "whoever captured last takes the rest of the table.\n";
        const char *at[] = {"Capture the most cards.", "Capture the most spades.",
                            "Score the most points: a point for each ace and the 2 of clubs, two for the 10 of diamonds."};
        t += std::string(at[r.aim]) + "\n";
        if (r.sweep) t += "Clearing the table with a capture scores an extra point.\n";
    } else {
        if (r.trump == T_TURN_UP) t += "Turn up the next card: its suit is trumps.\n";
        else if (r.trump >= 0) {
            std::string su = SUIT_NAME[(int)r.trump];
            su[0] = (char)toupper(su[0]);
            t += su + " are trumps.\n";
        }
        else t += "There are no trumps.\n";
        t += "The non-dealer leads. Each trick, both players play one card; the higher card of the suit led wins";
        t += r.trump == T_NONE ? ".\n" : ", unless a trump is played.\n";
        t += r.follow_suit ? "You must follow suit if you can.\n" : "You may play any card.\n";
        t += "The winner of a trick leads the next.\n";
        const char *gt[] = {"Win the most tricks.", "Win the fewest tricks.",
                            "Avoid hearts: each heart in the tricks you win counts against you."};
        t += std::string(gt[r.goal]) + "\n";
    }
    if (r.scoring == S_CARDS_LEFT)
        t += "After each hand, the loser scores a point per card left in hand. First to " +
             std::to_string(r.target) + " loses.\n";
    else if (r.scoring == S_PER_HAND)
        t += "Each hand won scores a point. First to " + std::to_string(r.target) + " wins.\n";
    else t += "One hand decides it.\n";
    return t;
}

// ---- is it any good? -------------------------------------------------------------------
struct Report {
    int games = 0, unfinished = 0, draws = 0, first_wins = 0;
    double mean_turns = 0;
    double mc_vs_random = 0;   // share of games a strong player wins against a weak but
                               // sensible one (Monte Carlo thinking hard against thinking
                               // a little): does playing better pay off?
    bool ok = false;
    std::string why;
};

inline Report test_rules(const Rules &r, uint64_t seed, int games = 300, int mc_games = 40,
                         int playouts = 20) {
    Report rep;
    Rng rng(seed);
    long turns = 0;
    for (int g = 0; g < games; g++) {
        State s = deal(r, rng, 0);
        while (s.winner < 0) apply(s, random_move(s, rng), rng);
        rep.games++;
        turns += s.turns;
        if (s.turns >= TURN_LIMIT) rep.unfinished++;
        else if (s.winner == 2) rep.draws++;
        else if (s.winner == 0) rep.first_wins++;
    }
    rep.mean_turns = (double)turns / games;
    double first = (double)rep.first_wins / std::max(1, games - rep.draws - rep.unfinished);
    if (rep.unfinished > games / 100) { rep.why = "games do not end"; return rep; }
    if (rep.mean_turns < 10) { rep.why = "games are too short"; return rep; }
    if (rep.mean_turns > 120) { rep.why = "games are too long"; return rep; }
    if (first < 0.35 || first > 0.65) { rep.why = "the first player has too big an edge"; return rep; }
    if (rep.draws > games / 4) { rep.why = "too many draws"; return rep; }
    // mc_games 0: skip the skill games (on the device, after a model that learned from
    // rule sets that passed them): only the checks above.
    if (mc_games <= 0) { rep.ok = true; rep.why = "good"; return rep; }
    // Does skill matter? Nobody plays at random, so beating a random player proves little.
    // Instead: Monte Carlo with many playouts against Monte Carlo with two, half the games
    // in each seat. A game rewards skill if thinking harder reliably wins.
    double score = 0;
    for (int g = 0; g < mc_games; g++) {
        int me = g & 1;
        State s = deal(r, rng, g >> 1 & 1);
        while (s.winner < 0)
            apply(s, s.to_move == me ? monte_carlo_move(s, rng, playouts) : monte_carlo_move(s, rng, 2), rng);
        score += s.winner == me ? 1 : s.winner == 2 ? 0.5 : 0;
    }
    rep.mc_vs_random = score / mc_games;
    if (rep.mc_vs_random < 0.6) { rep.why = "skill barely matters"; return rep; }
    rep.ok = true;
    rep.why = "good";
    return rep;
}

}  // namespace cards
