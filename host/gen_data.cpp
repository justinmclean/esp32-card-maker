// Invent rule sets, self-test each, and print the ones that pass as token lines with a
// quality score, for training a model that writes rule sets.
//
//   clang++ -std=c++17 -O2 -I../engine gen_data.cpp -o gen_data
//   ./gen_data <tries> <seed> > part.tsv        (one process per core, different seeds)
//
// Output: "score<TAB>tokens" per kept rule set. Score, higher is better:
//   skill (Monte Carlo beats random: 0.65 to 1) + fairness (first-player edge, 0 to 0.5)
//   + 0.25 if games last 20 to 60 turns.
#include <cmath>
#include <cstdlib>
#include "ruletokens.h"

using namespace cards;

int main(int argc, char **argv) {
    int tries = argc > 1 ? atoi(argv[1]) : 1000;
    uint64_t seed = argc > 2 ? strtoull(argv[2], nullptr, 10) : 1;
    if (argc > 1 && std::string(argv[1]) == "--vocab") {   // one token per line, id order
        for (auto &t : token_vocab()) printf("%s\n", t.c_str());
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--grammar") {  // field order per family
        for (int f = 0; f < N_FAMILIES; f++) {
            printf("family=%s", FAMILY_NAME[f]);
            for (auto &fd : fields_for((Family)f)) printf(" %s", fd.name.c_str());
            printf("\n");
        }
        return 0;
    }
    if (argc > 3 && std::string(argv[3]) == "--check") {
        // Round trip: every random rule set must survive tokens -> rules -> tokens.
        Rng rng(seed);
        for (int i = 0; i < tries; i++) {
            Rules r = random_rules(rng), back;
            auto t = to_tokens(r);
            if (!from_tokens(t, back) || to_tokens(back) != t || to_json(back) != to_json(r)) {
                fprintf(stderr, "round trip failed:\n%s\n%s\n", join(t).c_str(), to_json(r).c_str());
                return 1;
            }
        }
        fprintf(stderr, "%d rule sets survive the round trip; vocabulary %zu tokens\n", tries,
                token_vocab().size());
        return 0;
    }
    Rng rng(seed);
    for (int i = 0; i < tries; i++) {
        Rules r = random_rules(rng);
        Report rep = test_rules(r, seed * 1000003ULL + i);
        if (!rep.ok) continue;
        double first = (double)rep.first_wins / std::max(1, rep.games - rep.draws - rep.unfinished);
        double score = rep.mc_vs_random + 0.5 * (1 - 2 * std::fabs(first - 0.5)) +
                       (rep.mean_turns >= 20 && rep.mean_turns <= 60 ? 0.25 : 0);
        printf("%.3f\t%s\n", score, join(to_tokens(r)).c_str());
    }
}
