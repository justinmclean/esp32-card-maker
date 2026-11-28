// Card Maker on a computer: the rule model invents a game, the engine tests it, and you
// play it against the computer in the terminal. The same model file, inference code
// (firmware/src/llm.h), sampling and engine as the device.
//
//   clang++ -std=c++17 -O2 -I../engine play.cpp -o play      (or g++)
//   ./play                     invent any kind of game and play it
//   ./play -f tricks           shed, tricks, collect or capture
//   ./play -t 1.3 -s 7         sampling temperature and random seed
//   ./play --watch             watch the computer play itself
//
// Type the number of a move; "r" shows the rules again, "q" quits.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iostream>
#include "../firmware/src/llm.h"
#include "../firmware/src/rule_vocab.h"
#include "rulegen.h"
#include "ruletokens.h"

using namespace cards;

static const int PLAYOUTS = 200, PLAYOUTS_COLLECT = 40;   // as on the device
static const int TEST_GAMES = 100;

static Model model;
static Scratch sc;

static bool load_model(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *base = (uint8_t *)malloc(n);
    if (fread(base, 1, n, f) != (size_t)n) return false;
    fclose(f);
    if (llm_load(base, &model) || model.out_vocab != RULE_VOCAB) return false;
    Cfg *c = &model.c;
    int D = c->dim, L = c->n_layers, P = c->ple_dim, F = c->ffn, S = c->seq_len;
    auto m = [](size_t k) { return (float *)malloc(k); };
    sc.x = m(D * 4); sc.h = m((F > D ? F : D) * 4); sc.qkv = m(3 * D * 4); sc.att = m(D * 4);
    sc.g1 = m(F * 4); sc.g2 = m((P > F ? P : F) * 4); sc.ple = m(L * P * 4); sc.tmpP = m(L * P * 4);
    sc.trow = m(L * P * 4); sc.scores = m(S * 4); sc.logits = m(model.out_vocab * 4);
    sc.kcache = m((size_t)L * S * D * 4); sc.vcache = m((size_t)L * S * D * 4);
    return true;
}

// One rule set, a field at a time, only allowing the tokens of the next field (as the device).
static bool model_rules(Rules &out, int family, float temperature, Rng &rng) {
    std::vector<std::string> toks;
    int pos = 0, fam = -1;
    llm_forward(&model, RULE_EOT, pos++, &sc);
    for (int step = 0;; step++) {
        char prefix[32];
        if (step == 0) snprintf(prefix, sizeof prefix, "family=%s", family >= 0 ? FAMILY_NAME[family] : "");
        else if (step - 1 < RULE_N_FIELDS[fam]) snprintf(prefix, sizeof prefix, "%s=", RULE_FIELD[fam][step - 1]);
        else break;
        size_t n = strlen(prefix);
        float mx = -1e30f, sum = 0.f;
        for (int v = 0; v < RULE_VOCAB; v++)
            if (!strncmp(RULE_TOKEN[v], prefix, n) && sc.logits[v] > mx) mx = sc.logits[v];
        static float pr[RULE_VOCAB];
        for (int v = 0; v < RULE_VOCAB; v++) {
            pr[v] = strncmp(RULE_TOKEN[v], prefix, n) ? 0.f : expf((sc.logits[v] - mx) / temperature);
            sum += pr[v];
        }
        float r = (rng.next() / 4294967296.0f) * sum;
        int tok = -1;
        for (int v = 0; v < RULE_VOCAB; v++) { if (pr[v] > 0) { tok = v; r -= pr[v]; if (r <= 0) break; } }
        if (tok < 0) return false;
        toks.push_back(RULE_TOKEN[tok]);
        if (step == 0)
            for (int f = 0; f < RULE_FAMILIES; f++) if (!strcmp(RULE_TOKEN[tok], RULE_FAMILY[f])) fam = f;
        if (fam < 0) return false;
        llm_forward(&model, tok, pos++, &sc);
    }
    if (!from_tokens(toks, out)) return false;
    out.name = rule_name(out);
    return true;
}

static std::string cards_text(const std::vector<Card> &v) {
    std::string s;
    for (Card c : v) s += (s.empty() ? "" : " ") + card_name(c);
    return s.empty() ? "(none)" : s;
}

static std::string move_text(const State &s, const Move &m) {
    const Rules &r = *s.r;
    if (m.kind == Move::PASS_TURN) return "pass";
    if (m.kind == Move::DRAW) {
        if (r.family == COLLECT) return m.card == 1 ? "take the " + card_name(s.pile.back()) + " from the discards"
                                                    : "draw from the stock";
        return "draw";
    }
    std::string t = (r.family == COLLECT ? "discard " : "play ") + card_name(m.card);
    if (m.suit >= 0) t += std::string(", calling ") + SUIT_NAME[m.suit];
    if (m.take) {
        t += ", taking";
        for (size_t k = 0; k < s.table.size(); k++) if (m.take >> k & 1) t += " " + card_name(s.table[k]);
    }
    return t;
}

static void show_table(const State &s, int me, bool watch) {
    const Rules &r = *s.r;
    int other = 1 - me;
    printf("\n");
    if (watch || s.peeked[me]) printf("  Computer: %s\n", cards_text(s.hand[other]).c_str());
    else printf("  Computer: %zu cards\n", s.hand[other].size());
    switch (r.family) {
    case SHED:
        printf("  Pile: %s", s.pile.empty() ? "(empty)" : card_name(s.pile.back()).c_str());
        if (s.suit >= 0) printf(" (%s to follow)", SUIT_NAME[s.suit]);
        printf("   Stock: %zu\n", s.stock.size());
        break;
    case TRICKS:
        printf("  Trumps: %s   Tricks: you %d, computer %d", s.trump >= 0 ? SUIT_NAME[s.trump] : "none",
               s.tricks[me], s.tricks[other]);
        if (r.goal == G_AVOID_HEARTS) printf("   Hearts: you %d, computer %d", s.hearts[me], s.hearts[other]);
        printf("\n");
        if (s.trick_open) printf("  Led: %s\n", card_name(s.led).c_str());
        break;
    case COLLECT:
        printf("  Discards: %s   Stock: %zu\n", s.pile.empty() ? "(empty)" : card_name(s.pile.back()).c_str(),
               s.stock.size());
        break;
    case CAPTURE:
        printf("  Table: %s\n  Taken: you %d, computer %d   Stock: %zu\n", cards_text(s.table).c_str(),
               s.taken[me], s.taken[other], s.stock.size());
        break;
    default:
        break;
    }
    printf("  %s: %s\n", watch ? "Player" : "You", cards_text(s.hand[me]).c_str());
}

int main(int argc, char **argv) {
    const char *path = "firmware/model/model.bin";
    int family = -1;
    float temperature = 1.3f;
    uint64_t seed = (uint64_t)time(nullptr);
    bool watch = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-m" && i + 1 < argc) path = argv[++i];
        else if (a == "-t" && i + 1 < argc) temperature = atof(argv[++i]);
        else if (a == "-s" && i + 1 < argc) seed = strtoull(argv[++i], nullptr, 10);
        else if (a == "--watch") watch = true;
        else if (a == "-f" && i + 1 < argc) {
            std::string f = argv[++i];
            for (int k = 0; k < N_FAMILIES; k++) if (f == FAMILY_NAME[k]) family = k;
            if (family < 0) { fprintf(stderr, "family: shed, tricks, collect or capture\n"); return 1; }
        } else {
            fprintf(stderr, "usage: play [-m model.bin] [-f family] [-t temperature] [-s seed] [--watch]\n");
            return 1;
        }
    }
    if (!load_model(path)) {
        fprintf(stderr, "can't load the rule model from %s (run from the repo root, or use -m)\n", path);
        return 1;
    }
    Rng rng(seed);

    // Invent: the model writes a rule set, the engine tests it, and a failure means another.
    Rules rules;
    for (int tries = 1;; tries++) {
        if (!model_rules(rules, family, temperature, rng)) continue;
        Report rep = test_rules(rules, rng.next(), TEST_GAMES, 0, 0);
        printf("idea %d, %s: %s\n", tries, FAMILY_NAME[rules.family], rep.why.c_str());
        if (rep.ok) break;
    }
    printf("\n== %s ==\n\n%s\n", rules.name.c_str(), rules_text(rules).c_str());

    const int ME = 0, CPU = 1;
    int score[2] = {0, 0};
    for (int hand = 1;; hand++) {
        State s = deal(rules, rng, hand % 2 ? ME : CPU);   // you lead the first hand
        printf("\n---- hand %d ----\n", hand);
        std::vector<Move> moves;
        while (s.winner < 0) {
            const Rules &r = rules;
            int p = s.to_move;
            Move m;
            if (p == CPU || watch) {
                m = monte_carlo_move(s, rng, r.family == COLLECT ? PLAYOUTS_COLLECT : PLAYOUTS);
                if (watch && p == ME) show_table(s, ME, watch);
                printf("  %s: %s\n", p == ME ? "Player" : "Computer", move_text(s, m).c_str());
            } else {
                show_table(s, ME, watch);
                legal_moves(s, moves);
                for (size_t k = 0; k < moves.size(); k++) printf("    %zu  %s\n", k + 1, move_text(s, moves[k]).c_str());
                for (;;) {
                    printf("  Your move: ");
                    fflush(stdout);
                    std::string line;
                    if (!std::getline(std::cin, line) || line == "q") return 0;
                    if (line == "r") { printf("\n%s\n", rules_text(rules).c_str()); continue; }
                    int k = atoi(line.c_str());
                    if (k >= 1 && k <= (int)moves.size()) { m = moves[k - 1]; break; }
                }
            }
            int before[2] = {s.tricks[0], s.tricks[1]};
            apply(s, m, rng);
            if (rules.family == TRICKS && s.tricks[ME] + s.tricks[CPU] > before[ME] + before[CPU])
                printf("  %s the trick.\n", s.tricks[ME] > before[ME] ? (watch ? "Player takes" : "You take")
                                                                     : "Computer takes");
        }
        int w = s.winner;
        bool done = true;
        if (rules.scoring == S_CARDS_LEFT && w < 2) {
            score[1 - w] += s.hand[1 - w].size();
            done = score[1 - w] >= rules.target;
        } else if (rules.scoring == S_PER_HAND && w < 2) {
            score[w]++;
            done = score[w] >= rules.target;
        }
        const char *you = watch ? "Player" : "You";
        if (w == 2) printf("\nA draw.");
        else printf("\n%s %s the %s.", w == ME ? you : "Computer", w == ME && !watch ? "win" : "wins",
                    done ? "game" : "hand");
        if (rules.scoring != S_WIN_HAND) printf(" Score: %s %d, computer %d.", watch ? "player" : "you", score[ME], score[CPU]);
        printf("\n");
        if (done) return 0;
    }
}
