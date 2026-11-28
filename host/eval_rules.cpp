// Self-play test a batch of rule sets and report how many pass and how good they are.
// Reads token lines (from sample_rules.py) on stdin, or with --random tests that many
// random rule sets, for comparison.
//
//   clang++ -std=c++17 -O2 -I../engine eval_rules.cpp -o eval_rules
//   ./eval_rules < samples.txt          ./eval_rules --random 1000
#include <cmath>
#include <iostream>
#include <set>
#include "ruletokens.h"

using namespace cards;

int main(int argc, char **argv) {
    std::vector<Rules> sets;
    int invalid = 0;
    if (argc > 2 && std::string(argv[1]) == "--random") {
        Rng rng(99);
        for (int i = 0; i < atoi(argv[2]); i++) sets.push_back(random_rules(rng));
    } else {
        std::string line;
        while (std::getline(std::cin, line)) {
            Rules r;
            if (from_tokens(split(line), r)) sets.push_back(r);
            else invalid++;
        }
    }
    int pass = 0, shed = 0, shed_pass = 0;
    double score_sum = 0;
    std::set<std::string> distinct;
    for (size_t i = 0; i < sets.size(); i++) {
        const Rules &r = sets[i];
        Rules no_name = r;
        no_name.name = "";
        distinct.insert(to_json(no_name));
        shed += r.family == SHED;
        Report rep = test_rules(r, 5000 + i);
        if (!rep.ok) continue;
        pass++;
        shed_pass += r.family == SHED;
        double first = (double)rep.first_wins / std::max(1, rep.games - rep.draws - rep.unfinished);
        score_sum += rep.mc_vs_random + 0.5 * (1 - 2 * std::fabs(first - 0.5)) +
                     (rep.mean_turns >= 20 && rep.mean_turns <= 60 ? 0.25 : 0);
    }
    size_t n = sets.size();
    printf("%zu rule sets (%d invalid), %zu distinct\n", n, invalid, distinct.size());
    printf("  pass the self-play test: %d (%.0f%%)\n", pass, 100.0 * pass / std::max<size_t>(1, n));
    printf("  shedding: %d, of which pass %d (%.0f%%)\n", shed, shed_pass, 100.0 * shed_pass / std::max(1, shed));
    printf("  tricks: %zu, of which pass %d (%.0f%%)\n", n - shed, pass - shed_pass,
           100.0 * (pass - shed_pass) / std::max<size_t>(1, n - shed));
    printf("  mean quality score of those that pass: %.3f\n", score_sum / std::max(1, pass));
}
