// What the device lets through: run only the device's quick checks (100 random games: it
// ends, it is fair, a sensible length), then measure skill on the rule sets that pass.
// Skill: Monte Carlo with 20 playouts against Monte Carlo with 2, half the games in each
// seat; at 0.6 or more, playing better reliably wins.
//
//   clang++ -std=c++17 -O2 -I../engine filter_eval.cpp -o filter_eval
//   ./filter_eval < samples.txt          ./filter_eval --random 400
#include <cmath>
#include <iostream>
#include "ruletokens.h"

using namespace cards;

static double skill(const Rules &r, Rng &rng, int games) {
    double score = 0;
    for (int g = 0; g < games; g++) {
        int me = g & 1;
        State s = deal(r, rng, g >> 1 & 1);
        while (s.winner < 0)
            apply(s, s.to_move == me ? monte_carlo_move(s, rng, 20) : monte_carlo_move(s, rng, 2), rng);
        score += s.winner == me ? 1 : s.winner == 2 ? 0.5 : 0;
    }
    return score / games;
}

int main(int argc, char **argv) {
    std::vector<Rules> sets;
    if (argc > 2 && std::string(argv[1]) == "--random") {
        Rng rng(77);
        for (int i = 0; i < atoi(argv[2]); i++) sets.push_back(random_rules(rng));
    } else {
        std::string line;
        while (std::getline(std::cin, line)) {
            Rules r;
            if (from_tokens(split(line), r)) sets.push_back(r);
        }
    }
    const char *fam[] = {"shedding", "tricks", "collecting", "capturing"};
    int n[4] = {}, kept[4] = {}, skilled[4] = {};
    double skill_sum[4] = {};
    Rng rng(4242);
    for (size_t i = 0; i < sets.size(); i++) {
        const Rules &r = sets[i];
        int f = (int)r.family;
        n[f]++;
        if (!test_rules(r, 9000 + i, 100, 0, 0).ok) continue;
        kept[f]++;
        double s = skill(r, rng, 60);
        skill_sum[f] += s;
        skilled[f] += s >= 0.6;
    }
    int N = 0, K = 0, S = 0;
    double SS = 0;
    printf("%-11s %5s %14s %22s %11s\n", "family", "sets", "device keeps", "of those, skill counts", "mean skill");
    for (int f = 0; f < 4; f++) {
        N += n[f]; K += kept[f]; S += skilled[f]; SS += skill_sum[f];
        printf("%-11s %5d %8d (%3.0f%%) %15d (%3.0f%%) %11.2f\n", fam[f], n[f], kept[f],
               100.0 * kept[f] / std::max(1, n[f]), skilled[f], 100.0 * skilled[f] / std::max(1, kept[f]),
               skill_sum[f] / std::max(1, kept[f]));
    }
    printf("%-11s %5d %8d (%3.0f%%) %15d (%3.0f%%) %11.2f\n", "all", N, K, 100.0 * K / std::max(1, N), S,
           100.0 * S / std::max(1, K), SS / std::max(1, K));
}
