// Card Maker rules engine: plays any rule set in the DESIGN.md format, two players.
// Plain C++17, no Arduino code, so the same file builds on the Mac and the CoreS3.
//
// Four families of game:
//   shedding    be first to play all your cards onto a pile (Crazy Eights)
//   tricks      win tricks, or avoid them (Whist, Hearts)
//   collecting  draw and discard until your hand is all sets and runs (Rummy)
//   capturing   take cards from the table by rank or by adding up (Scopa, Casino)
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace cards {

// ---- cards -----------------------------------------------------------------------
// 0..51: rank * 4 + suit, rank 0 is a two and 12 an ace. 52 and 53 are jokers.
using Card = uint8_t;
const Card JOKER_A = 52, JOKER_B = 53;
const int N_RANKS = 13;
inline bool is_joker(Card c) { return c >= 52; }
inline int rank_of(Card c) { return c / 4; }
inline int suit_of(Card c) { return c % 4; }   // 0 clubs, 1 diamonds, 2 hearts, 3 spades
inline bool red(int suit) { return suit == 1 || suit == 2; }
const char *const RANK_NAME[N_RANKS] = {"2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K", "A"};
const char *const SUIT_NAME[4] = {"clubs", "diamonds", "hearts", "spades"};
const char *const SUIT_SHORT = "CDHS";
inline std::string card_name(Card c) {
    if (is_joker(c)) return "Jk";
    return std::string(RANK_NAME[rank_of(c)]) + SUIT_SHORT[suit_of(c)];
}
// Capturing by adding up: ace 1, 2 to 10 face value, jack 11, queen 12, king 13.
inline int value_of(Card c) { int r = rank_of(c); return r == 12 ? 1 : r + 2; }

// ---- a rule set (the JSON format in DESIGN.md) ------------------------------------
enum Family : uint8_t { SHED, TRICKS, COLLECT, CAPTURE, N_FAMILIES };
const char *const FAMILY_NAME[N_FAMILIES] = {"shed", "tricks", "collect", "capture"};
enum Match : uint8_t { M_SUIT = 1, M_RANK = 2, M_COLOUR = 4, M_HIGHER = 8, M_ADJACENT = 16 };
enum Stuck : uint8_t { DRAW_ONE, DRAW_UNTIL, PASS };
enum Power : uint8_t { P_NONE, P_WILD, P_SKIP, P_DRAW_TWO, P_DRAW_FOUR, P_REVERSE, P_SWAP, P_PEEK, N_POWERS };
const char *const POWER_NAME[N_POWERS] = {"none", "wild", "skip", "draw_two", "draw_four", "reverse", "swap", "peek"};
enum Trump : int8_t { T_NONE = -1, T_TURN_UP = -2 };   // 0..3 is a fixed suit
enum Goal : uint8_t { G_MOST, G_FEWEST, G_AVOID_HEARTS };
enum Scoring : uint8_t { S_WIN_HAND, S_CARDS_LEFT, S_PER_HAND };
enum Meld : uint8_t { MELD_SETS = 1, MELD_RUNS = 2 };            // collecting: either or both
enum Wild : uint8_t { W_NONE, W_JOKERS, W_TWOS };                 // collecting
enum CaptureBy : uint8_t { CAP_RANK = 1, CAP_SUM = 2 };           // capturing: either or both
enum Aim : uint8_t { AIM_CARDS, AIM_SPADES, AIM_POINTS };         // capturing

struct Rules {
    std::string name;
    Family family = SHED;
    int jokers = 0;
    uint16_t removed = 0;          // bit r set: rank r taken out of the deck
    int deal = 7;
    // shedding
    uint8_t match = M_SUIT | M_RANK;
    Stuck stuck = DRAW_ONE;
    Power power[N_RANKS + 1] = {};  // index 13 is the joker
    // tricks
    int8_t trump = T_NONE;
    bool follow_suit = true;
    Goal goal = G_MOST;
    // collecting
    uint8_t melds = MELD_SETS | MELD_RUNS;
    Wild wild = W_NONE;
    // capturing
    uint8_t capture = CAP_RANK;
    Aim aim = AIM_CARDS;
    bool sweep = false;            // clearing the table scores a point
    int table_start = 4;
    // match
    Scoring scoring = S_WIN_HAND;
    int target = 1;

    int deck_size() const {
        int n = jokers;
        for (int r = 0; r < N_RANKS; r++) if (!(removed >> r & 1)) n += 4;
        return n;
    }
    Power power_of(Card c) const { return is_joker(c) ? power[13] : power[rank_of(c)]; }
    bool is_wild(Card c) const {   // collecting
        return (wild == W_JOKERS && is_joker(c)) || (wild == W_TWOS && !is_joker(c) && rank_of(c) == 0);
    }
};

// ---- game state ------------------------------------------------------------------
struct Move {
    enum Kind : uint8_t { PLAY, DRAW, PASS_TURN } kind = PLAY;
    Card card = 0;      // the card played; for a collecting DRAW, 0 the stock and 1 the discard
    int8_t suit = -1;   // the suit named with a wild card
    uint16_t take = 0;  // capturing: bit i set takes table card i
};

struct Rng {   // small, fast, seedable: the same seed gives the same game on any machine
    uint64_t s;
    explicit Rng(uint64_t seed = 1) : s(seed * 2654435761ULL + 1) {}
    uint32_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)s; }
    int below(int n) { return (int)(next() % (uint32_t)n); }
    template <class T> void shuffle(std::vector<T> &v) {
        for (int i = (int)v.size() - 1; i > 0; i--) std::swap(v[i], v[below(i + 1)]);
    }
};

struct State {
    const Rules *r = nullptr;
    std::vector<Card> hand[2], stock, pile;   // pile: discards, top is back()
    std::vector<Card> table;                  // capturing: face-up cards
    int to_move = 0;
    int8_t suit = -1;          // shedding: the suit to follow (a wild can change it)
    int8_t trump = -1;         // tricks: the trump suit for this hand, -1 none
    Card led = 0;              // tricks: the card led this trick
    bool trick_open = false;
    int leader = 0;
    int tricks[2] = {0, 0}, hearts[2] = {0, 0};
    int turns = 0;
    int winner = -1;           // -1 still playing, 0 or 1, 2 a draw
    bool peeked[2] = {false, false};
    int stuck_run = 0;         // shedding: turns in a row without a card played
    bool free_play = false;    // shedding: both were stuck, so any card may be played
    uint8_t phase = 0;         // collecting: 0 draw, 1 discard
    int taken[2] = {0, 0}, spades[2] = {0, 0}, points[2] = {0, 0}, sweeps[2] = {0, 0};
    int last_capture = -1;     // capturing: who took last (gets the table at the end)
};

const int TURN_LIMIT = 400;

inline void deal_hands(State &s, int n) {
    for (int i = 0; i < n; i++)
        for (int p = 0; p < 2; p++)
            if (!s.stock.empty()) { s.hand[p].push_back(s.stock.back()); s.stock.pop_back(); }
}

// A new hand: shuffle, deal, and set up the pile, trump or table.
inline State deal(const Rules &r, Rng &rng, int first = 0) {
    State s;
    s.r = &r;
    for (Card c = 0; c < 52; c++) if (!(r.removed >> rank_of(c) & 1)) s.stock.push_back(c);
    for (int j = 0; j < r.jokers; j++) s.stock.push_back(JOKER_A + j);
    rng.shuffle(s.stock);
    deal_hands(s, r.deal);
    if (r.family == SHED) {
        // Turn up a starting card that is not a joker or a power card.
        for (size_t i = 0; i < s.stock.size(); i++) {
            Card c = s.stock[s.stock.size() - 1 - i];
            if (!is_joker(c) && r.power_of(c) == P_NONE) {
                s.stock.erase(s.stock.end() - 1 - i);
                s.pile.push_back(c);
                s.suit = suit_of(c);
                break;
            }
        }
        if (s.pile.empty()) { s.pile.push_back(s.stock.back()); s.stock.pop_back(); s.suit = 0; }
    } else if (r.family == TRICKS) {
        if (r.trump == T_TURN_UP) s.trump = s.stock.empty() ? -1 : suit_of(s.stock.back());
        else s.trump = r.trump;
        s.leader = first;
    } else if (r.family == COLLECT) {
        s.pile.push_back(s.stock.back());
        s.stock.pop_back();
    } else {
        for (int i = 0; i < r.table_start && !s.stock.empty(); i++) {
            s.table.push_back(s.stock.back());
            s.stock.pop_back();
        }
    }
    s.to_move = first;
    return s;
}

// ---- shedding ----------------------------------------------------------------------
inline bool can_play_shed(const State &s, Card c) {
    const Rules &r = *s.r;
    if (s.free_play) return true;
    Power p = r.power_of(c);
    if (p == P_WILD || p == P_DRAW_FOUR) return true;
    if (is_joker(c)) return false;            // a joker without a wild power is not playable
    Card top = s.pile.back();
    bool top_joker = is_joker(top);
    if ((r.match & M_SUIT) && suit_of(c) == s.suit) return true;
    if (top_joker) return suit_of(c) == s.suit;
    if ((r.match & M_RANK) && rank_of(c) == rank_of(top)) return true;
    if ((r.match & M_COLOUR) && red(suit_of(c)) == red(s.suit)) return true;
    if ((r.match & M_HIGHER) && rank_of(c) > rank_of(top)) return true;
    if ((r.match & M_ADJACENT) && std::abs(rank_of(c) - rank_of(top)) == 1) return true;
    return false;
}

inline bool refill_stock(State &s, Rng &rng) {
    if (!s.stock.empty()) return true;
    if (s.pile.size() <= 1) return false;
    Card top = s.pile.back();
    s.pile.pop_back();
    s.stock.swap(s.pile);
    s.pile.push_back(top);
    rng.shuffle(s.stock);
    return true;
}

inline bool draw_card(State &s, int p, Rng &rng) {
    if (!refill_stock(s, rng)) return false;
    s.hand[p].push_back(s.stock.back());
    s.stock.pop_back();
    return true;
}

// ---- tricks ------------------------------------------------------------------------
inline int trick_winner(const State &s, Card lead, Card follow) {
    // Returns 0 if the card led wins, 1 if the following card wins.
    if (suit_of(follow) == suit_of(lead)) return rank_of(follow) > rank_of(lead) ? 1 : 0;
    if (s.trump >= 0 && suit_of(follow) == s.trump) return 1;
    return 0;
}

// ---- collecting --------------------------------------------------------------------
// Can every card in the hand be put into sets (3 or 4 of a rank) and runs (3 or more in
// a row in one suit), with wild cards filling gaps? Aces are high in runs.
inline bool meld_rec(uint64_t mask, int wilds, bool any, uint8_t melds) {
    if (!mask) return wilds == 0 || any;   // spare wild cards join a meld already made
    int c = __builtin_ctzll(mask);         // the lowest card left: it must start a meld
    int r = c / 4, s = c % 4;
    uint64_t rest = mask & ~(1ULL << c);
    if (melds & MELD_SETS) {
        int others[3], k = 0;
        for (int su = 0; su < 4; su++) if (su != s && (rest >> (r * 4 + su) & 1)) others[k++] = r * 4 + su;
        for (int sub = 0; sub < (1 << k); sub++) {
            uint64_t m = rest;
            int size = 1;
            for (int i = 0; i < k; i++) if (sub >> i & 1) { m &= ~(1ULL << others[i]); size++; }
            int need = std::max(0, 3 - size);
            if (need <= wilds && meld_rec(m, wilds - need, true, melds)) return true;
        }
    }
    if (melds & MELD_RUNS) {
        uint64_t m = rest;
        int used = 0;
        for (int nr = r + 1, len = 2; nr < N_RANKS; nr++, len++) {
            int id = nr * 4 + s;
            if (m >> id & 1) m &= ~(1ULL << id);
            else if (used < wilds) used++;
            else break;
            if (len >= 3 && meld_rec(m, wilds - used, true, melds)) return true;
        }
    }
    return false;
}

inline bool all_melded(const Rules &r, const std::vector<Card> &hand) {
    uint64_t mask = 0;
    int wilds = 0;
    for (Card c : hand) {
        if (r.is_wild(c)) wilds++;
        else if (is_joker(c)) return false;   // a joker that is not wild can't be melded
        else mask |= 1ULL << c;
    }
    return meld_rec(mask, wilds, false, r.melds);
}

// How useful a card is to a collecting hand: other cards of its rank, and cards of its
// suit one or two ranks away. Used by the playout player to choose what to discard.
inline int meld_friends(const Rules &r, const std::vector<Card> &hand, Card c) {
    if (r.is_wild(c)) return 100;
    if (is_joker(c)) return -1;
    int f = 0;
    for (Card h : hand) {
        if (h == c || is_joker(h) || r.is_wild(h)) continue;
        if ((r.melds & MELD_SETS) && rank_of(h) == rank_of(c)) f += 2;
        if ((r.melds & MELD_RUNS) && suit_of(h) == suit_of(c)) {
            int d = std::abs(rank_of(h) - rank_of(c));
            f += d == 1 ? 2 : d == 2 ? 1 : 0;
        }
    }
    return f;
}

// ---- capturing ---------------------------------------------------------------------
// The ways card c can capture from the table, as bit masks over table positions.
inline void capture_options(const State &s, Card c, std::vector<uint16_t> &out) {
    out.clear();
    const Rules &r = *s.r;
    int n = std::min<int>((int)s.table.size(), 14);
    if (r.capture & CAP_RANK) {
        uint16_t m = 0;
        for (int i = 0; i < n; i++) if (rank_of(s.table[i]) == rank_of(c)) m |= 1 << i;
        if (m) out.push_back(m);
    }
    if (r.capture & CAP_SUM) {
        for (uint32_t m = 1; m < (1u << n); m++) {
            int sum = 0;
            for (int i = 0; i < n && sum <= 13; i++) if (m >> i & 1) sum += value_of(s.table[i]);
            if (sum == value_of(c) && std::find(out.begin(), out.end(), m) == out.end()) out.push_back(m);
        }
    }
}

inline void finish_capture_hand(State &s) {
    const Rules &r = *s.r;
    if (s.last_capture >= 0) {   // the last to capture takes what is left on the table
        for (Card c : s.table) {
            s.taken[s.last_capture]++;
            s.spades[s.last_capture] += suit_of(c) == 3;
            s.points[s.last_capture] += (rank_of(c) == 12) + 2 * (c == 8 * 4 + 1) + (c == 0);
        }
        s.table.clear();
    }
    int a[2];
    for (int p = 0; p < 2; p++) {
        a[p] = r.aim == AIM_CARDS ? s.taken[p] : r.aim == AIM_SPADES ? s.spades[p] : s.points[p];
        if (r.sweep) a[p] += s.sweeps[p];
    }
    s.winner = a[0] > a[1] ? 0 : a[1] > a[0] ? 1 : 2;
}

// ---- moves -------------------------------------------------------------------------
inline void legal_moves(const State &s, std::vector<Move> &out) {
    out.clear();
    const Rules &r = *s.r;
    const auto &h = s.hand[s.to_move];
    if (r.family == SHED) {
        for (Card c : h) {
            if (!can_play_shed(s, c)) continue;
            Power p = r.power_of(c);
            if (p == P_WILD || p == P_DRAW_FOUR) {
                for (int8_t su = 0; su < 4; su++) out.push_back({Move::PLAY, c, su, 0});
            } else {
                out.push_back({Move::PLAY, c, -1, 0});
            }
        }
        if (out.empty()) out.push_back({r.stuck == PASS ? Move::PASS_TURN : Move::DRAW, 0, -1, 0});
    } else if (r.family == TRICKS) {
        bool must_follow = false;
        if (s.trick_open && r.follow_suit)
            for (Card c : h) if (suit_of(c) == suit_of(s.led)) must_follow = true;
        for (Card c : h)
            if (!must_follow || suit_of(c) == suit_of(s.led)) out.push_back({Move::PLAY, c, -1, 0});
    } else if (r.family == COLLECT) {
        if (s.phase == 0) {
            if (!s.stock.empty() || s.pile.size() > 1) out.push_back({Move::DRAW, 0, -1, 0});
            if (!s.pile.empty()) out.push_back({Move::DRAW, 1, -1, 0});
            if (out.empty()) out.push_back({Move::PASS_TURN, 0, -1, 0});
        } else {
            for (Card c : h) out.push_back({Move::PLAY, c, -1, 0});
        }
    } else {
        // Capturing: a card that can capture must capture (choose how); otherwise it is
        // laid on the table.
        static thread_local std::vector<uint16_t> opts;
        for (Card c : h) {
            capture_options(s, c, opts);
            if (opts.empty()) out.push_back({Move::PLAY, c, -1, 0});
            for (uint16_t m : opts) out.push_back({Move::PLAY, c, -1, m});
        }
    }
}

inline void finish_tricks_hand(State &s) {
    const Rules &r = *s.r;
    int a, b;
    if (r.goal == G_AVOID_HEARTS) { a = -s.hearts[0]; b = -s.hearts[1]; }
    else if (r.goal == G_FEWEST) { a = -s.tricks[0]; b = -s.tricks[1]; }
    else { a = s.tricks[0]; b = s.tricks[1]; }
    s.winner = a > b ? 0 : b > a ? 1 : 2;
}

inline void apply(State &s, const Move &m, Rng &rng) {
    const Rules &r = *s.r;
    int p = s.to_move, o = 1 - p;
    // A card that is not in the mover's hand can never be played.
    if (m.kind == Move::PLAY &&
        std::find(s.hand[p].begin(), s.hand[p].end(), m.card) == s.hand[p].end()) return;
    if (r.family == COLLECT) {
        if (m.kind == Move::DRAW) {
            if (m.card == 1 && !s.pile.empty()) { s.hand[p].push_back(s.pile.back()); s.pile.pop_back(); }
            else if (!draw_card(s, p, rng)) { s.winner = 2; return; }
            s.phase = 1;
            return;
        }
        if (m.kind == Move::PASS_TURN) { s.winner = 2; return; }
        s.turns++;
        auto &h = s.hand[p];
        h.erase(std::find(h.begin(), h.end(), m.card));
        s.pile.push_back(m.card);
        s.phase = 0;
        if (all_melded(r, h)) { s.winner = p; return; }
        s.to_move = o;
        if (s.turns >= TURN_LIMIT) s.winner = 2;
        return;
    }
    s.turns++;
    if (r.family == CAPTURE) {
        auto &h = s.hand[p];
        h.erase(std::find(h.begin(), h.end(), m.card));
        if (m.take) {
            std::vector<Card> keep;
            int got = 1;
            auto score = [&](Card c) {
                s.spades[p] += suit_of(c) == 3;
                s.points[p] += (rank_of(c) == 12) + 2 * (c == 8 * 4 + 1) + (c == 0);   // aces, 10D, 2C
            };
            score(m.card);
            for (size_t i = 0; i < s.table.size(); i++) {
                if (i < 16 && (m.take >> i & 1)) { got++; score(s.table[i]); }
                else keep.push_back(s.table[i]);
            }
            s.table.swap(keep);
            s.taken[p] += got;
            s.last_capture = p;
            if (s.table.empty() && !(s.stock.empty() && s.hand[o].empty() && h.empty())) s.sweeps[p]++;
        } else {
            s.table.push_back(m.card);
        }
        s.to_move = o;
        if (s.hand[0].empty() && s.hand[1].empty()) {
            if (s.stock.empty()) finish_capture_hand(s);
            else deal_hands(s, r.deal);
        }
        return;
    }
    if (r.family == SHED) {
        if (m.kind == Move::PLAY) {
            auto &h = s.hand[p];
            h.erase(std::find(h.begin(), h.end(), m.card));
            s.pile.push_back(m.card);
            s.stuck_run = 0;
            s.free_play = false;
            Power pw = r.power_of(m.card);
            s.suit = (pw == P_WILD || pw == P_DRAW_FOUR) ? m.suit : suit_of(m.card);
            if (h.empty()) { s.winner = p; return; }
            bool again = false;
            switch (pw) {
                case P_SKIP: case P_REVERSE: again = true; break;
                case P_DRAW_TWO: for (int i = 0; i < 2; i++) draw_card(s, o, rng); again = true; break;
                case P_DRAW_FOUR: for (int i = 0; i < 4; i++) draw_card(s, o, rng); again = true; break;
                case P_SWAP: std::swap(s.hand[0], s.hand[1]); break;
                case P_PEEK: s.peeked[p] = true; break;
                default: break;
            }
            if (s.hand[p].empty()) { s.winner = p; return; }   // after a swap
            s.to_move = again ? p : o;
        } else if (m.kind == Move::DRAW) {
            // Draw one (play it if possible), or draw until a card can be played.
            int limit = r.stuck == DRAW_UNTIL ? 200 : 1;
            for (int i = 0; i < limit; i++) {
                if (!draw_card(s, p, rng)) break;
                Card c = s.hand[p].back();
                if (can_play_shed(s, c)) {
                    Power pw = r.power_of(c);
                    int8_t su = -1;
                    if (pw == P_WILD || pw == P_DRAW_FOUR) {   // name the suit held most
                        int n[4] = {0, 0, 0, 0};
                        for (Card h : s.hand[p]) if (!is_joker(h)) n[suit_of(h)]++;
                        su = (int8_t)(std::max_element(n, n + 4) - n);
                    }
                    s.turns--;   // the play below counts as this turn
                    apply(s, {Move::PLAY, c, su, 0}, rng);
                    return;
                }
            }
            s.to_move = o;
            if (++s.stuck_run >= 2) s.free_play = true;   // nobody can play: clear the pile
        } else {
            s.to_move = o;
            if (++s.stuck_run >= 2) s.free_play = true;
        }
        if (s.turns >= TURN_LIMIT && s.winner < 0) s.winner = 2;
        return;
    }
    // tricks
    auto &h = s.hand[p];
    h.erase(std::find(h.begin(), h.end(), m.card));
    if (!s.trick_open) {
        s.led = m.card;
        s.trick_open = true;
        s.to_move = o;
        return;
    }
    int w = trick_winner(s, s.led, m.card) == 0 ? o : p;   // o led this trick
    s.tricks[w]++;
    s.hearts[w] += (suit_of(s.led) == 2) + (suit_of(m.card) == 2);
    s.trick_open = false;
    s.to_move = s.leader = w;
    if (s.hand[0].empty() && s.hand[1].empty()) finish_tricks_hand(s);
}

// ---- players ----------------------------------------------------------------------
// The playout player: random, except in collecting games, where purely random draws and
// discards almost never make a hand of melds. There it takes a useful discard, goes out
// when it can, and throws away the card that helps its hand least.
inline Move random_move(const State &s, Rng &rng) {
    static thread_local std::vector<Move> moves;
    legal_moves(s, moves);
    const Rules &r = *s.r;
    if (r.family == COLLECT && moves[0].kind != Move::PASS_TURN) {
        const auto &h = s.hand[s.to_move];
        if (s.phase == 0) {
            bool can_stock = !s.stock.empty() || s.pile.size() > 1;
            if (!s.pile.empty() && (meld_friends(r, h, s.pile.back()) >= 2 || !can_stock))
                return {Move::DRAW, 1, -1, 0};
            return {Move::DRAW, 0, -1, 0};
        }
        int best = 1 << 30;
        std::vector<Card> worst;
        for (Card c : h) {
            std::vector<Card> rest(h);
            rest.erase(std::find(rest.begin(), rest.end(), c));
            if (all_melded(r, rest)) return {Move::PLAY, c, -1, 0};   // go out
            int f = meld_friends(r, h, c);
            if (f < best) { best = f; worst.clear(); }
            if (f == best) worst.push_back(c);
        }
        return {Move::PLAY, worst[rng.below((int)worst.size())], -1, 0};
    }
    return moves[rng.below((int)moves.size())];
}

// A truly random player: any legal move, equally likely. The self-play test measures
// skill as how much better the Monte Carlo player does against this.
inline Move uniform_move(const State &s, Rng &rng) {
    static thread_local std::vector<Move> moves;
    legal_moves(s, moves);
    return moves[rng.below((int)moves.size())];
}

// Play to the end with the playout player. Returns 1 if player p won, 0.5 a draw, 0 a loss.
inline float playout(State s, int p, Rng &rng) {
    while (s.winner < 0) apply(s, random_move(s, rng), rng);
    return s.winner == p ? 1.f : s.winner == 2 ? 0.5f : 0.f;
}

// A copy of the state as player p could know it: the other hand and the stock are
// shuffled together and dealt back out, so the opponent's cards are guessed, not seen.
inline State guess(const State &s, int p, Rng &rng) {
    State g = s;
    int o = 1 - p;
    if (s.peeked[p]) return g;
    std::vector<Card> unknown(g.hand[o]);
    unknown.insert(unknown.end(), g.stock.begin(), g.stock.end());
    rng.shuffle(unknown);
    size_t n = g.hand[o].size();
    g.hand[o].assign(unknown.begin(), unknown.begin() + n);
    g.stock.assign(unknown.begin() + n, unknown.end());
    return g;
}

// Monte Carlo: for each legal move, play many guessed games to the end and pick the move
// that wins most often.
inline Move monte_carlo_move(const State &s, Rng &rng, int playouts_per_move) {
    std::vector<Move> moves;
    legal_moves(s, moves);
    if (moves.size() == 1) return moves[0];
    int p = s.to_move;
    float best = -1;
    Move pick = moves[0];
    for (const Move &m : moves) {
        float score = 0;
        for (int i = 0; i < playouts_per_move; i++) {
            State g = guess(s, p, rng);
            apply(g, m, rng);
            score += playout(g, p, rng);
        }
        if (score > best) { best = score; pick = m; }
    }
    return pick;
}

}  // namespace cards
