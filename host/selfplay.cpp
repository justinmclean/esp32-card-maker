// Generate random rule sets, test each with self-play, and print the ones that pass.
//
//   clang++ -std=c++17 -O2 -I../engine selfplay.cpp -o selfplay && ./selfplay 200
#include <chrono>
#include <cstdlib>
#include <map>
#include "rulegen.h"

using namespace cards;

int main(int argc, char **argv) {
    int n = argc > 1 ? atoi(argv[1]) : 100;
    uint64_t seed = argc > 2 ? strtoull(argv[2], nullptr, 10) : 1;
    Rng rng(seed);
    std::map<std::string, int> why;
    int kept = 0;
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < n; i++) {
        Rules r = random_rules(rng);
        Report rep = test_rules(r, seed * 1000 + i);
        why[std::string(FAMILY_NAME[r.family]) + ": " + rep.why]++;
        if (!rep.ok) continue;
        kept++;
        if (kept <= 3) {
            printf("%s\n", rules_text(r).c_str());
            printf("JSON: %s\n", to_json(r).c_str());
            printf("test: %.0f turns a game, first player wins %.0f%%, Monte Carlo beats random %.0f%%\n\n",
                   rep.mean_turns,
                   100.0 * rep.first_wins / std::max(1, rep.games - rep.draws - rep.unfinished),
                   100 * rep.mc_vs_random);
        }
    }
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    printf("%d of %d rule sets kept (%.1f s, %.0f ms each)\n", kept, n, secs, 1000 * secs / n);
    for (auto &[k, v] : why) printf("  %4d  %s\n", v, k.c_str());
}
