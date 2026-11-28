// Rule sets as a short token sequence, for a model that writes them.
//
// One token per choice, "field=value", in a fixed order for each family, so a model can
// be held to valid output: at each step only the tokens of the next field are allowed.
// The name comes last, so it is chosen after (and can suit) the rules.
//
//   shed:    family deck jokers deal match_suit match_rank match_colour match_higher
//            match_adjacent stuck power_2 .. power_A power_joker scoring target name_a name_b
//   tricks:  family deck deal trump follow goal scoring target name_a name_b
//   collect: family deck deal meld wild scoring target name_a name_b
//   capture: family deck deal table capture aim sweep scoring target name_a name_b
#pragma once
#include <map>
#include <sstream>
#include "rulegen.h"

namespace cards {

struct Field { std::string name; std::vector<std::string> values; };

inline std::vector<std::string> range_values(int lo, int hi) {
    std::vector<std::string> v;
    for (int i = lo; i <= hi; i++) v.push_back(std::to_string(i));
    return v;
}

// The fields in order for a family (after the family token itself).
inline std::vector<Field> fields_for(Family f) {
    std::vector<std::string> names_a(NAME_A, NAME_A + 16), names_b(NAME_B, NAME_B + 16);
    for (auto &n : names_a) for (auto &ch : n) if (ch == ' ') ch = '_';
    std::vector<std::string> powers(POWER_NAME, POWER_NAME + N_POWERS);
    std::vector<Field> out = {{"deck", {"full", "32"}}};
    if (f == SHED) {
        out.push_back({"jokers", {"0", "1", "2"}});
        out.push_back({"deal", range_values(3, 13)});
        for (const char *m : {"suit", "rank", "colour", "higher", "adjacent"})
            out.push_back({std::string("match_") + m, {"0", "1"}});
        out.push_back({"stuck", {"draw_one", "draw_until", "pass"}});
        for (int k = 0; k < N_RANKS; k++) out.push_back({std::string("power_") + RANK_NAME[k], powers});
        out.push_back({"power_joker", powers});
    } else if (f == TRICKS) {
        out.push_back({"deal", range_values(3, 13)});
        out.push_back({"trump", {"none", "turn_up", "clubs", "diamonds", "hearts", "spades"}});
        out.push_back({"follow", {"0", "1"}});
        out.push_back({"goal", {"most", "fewest", "avoid_hearts"}});
    } else if (f == COLLECT) {
        out.push_back({"deal", range_values(3, 13)});
        out.push_back({"meld", {"sets", "runs", "both"}});
        out.push_back({"wild", {"none", "jokers", "twos"}});
    } else {
        out.push_back({"deal", range_values(3, 13)});
        out.push_back({"table", {"0", "4"}});
        out.push_back({"capture", {"rank", "sum", "both"}});
        out.push_back({"aim", {"cards", "spades", "points"}});
        out.push_back({"sweep", {"0", "1"}});
    }
    out.push_back({"scoring", {"win_hand", "cards_left", "per_hand"}});
    out.push_back({"target", {"1", "2", "3", "4", "50", "75", "100"}});
    out.push_back({"name_a", names_a});
    out.push_back({"name_b", names_b});
    return out;
}

// Every token, in a fixed order: the model's vocabulary (after the special tokens).
inline std::vector<std::string> token_vocab() {
    // The first families keep their ids from the first model; new ones go after.
    std::vector<std::string> v = {"<eot>", "family=shed", "family=tricks"};
    std::map<std::string, bool> seen;
    for (Family f : {SHED, TRICKS})
        for (auto &fd : fields_for(f))
            for (auto &val : fd.values) {
                std::string t = fd.name + "=" + val;
                if (!seen[t]) { seen[t] = true; v.push_back(t); }
            }
    for (Family f : {COLLECT, CAPTURE}) {
        v.push_back(std::string("family=") + FAMILY_NAME[f]);
        for (auto &fd : fields_for(f))
            for (auto &val : fd.values) {
                std::string t = fd.name + "=" + val;
                if (!seen[t]) { seen[t] = true; v.push_back(t); }
            }
    }
    return v;
}

inline std::vector<std::string> to_tokens(const Rules &r) {
    std::vector<std::string> t = {std::string("family=") + FAMILY_NAME[r.family]};
    t.push_back(std::string("deck=") + (r.removed ? "32" : "full"));
    auto name_parts = [&]() {
        size_t sp = r.name.rfind(' ');
        std::string a = r.name.substr(0, sp), b = r.name.substr(sp + 1);
        for (auto &ch : a) if (ch == ' ') ch = '_';
        t.push_back("name_a=" + a);
        t.push_back("name_b=" + b);
    };
    const char *scn[] = {"win_hand", "cards_left", "per_hand"};
    if (r.family == SHED) {
        t.push_back("jokers=" + std::to_string(r.jokers));
        t.push_back("deal=" + std::to_string(r.deal));
        const char *mn[] = {"suit", "rank", "colour", "higher", "adjacent"};
        for (int b = 0; b < 5; b++) t.push_back(std::string("match_") + mn[b] + "=" + ((r.match >> b & 1) ? "1" : "0"));
        const char *sn[] = {"draw_one", "draw_until", "pass"};
        t.push_back(std::string("stuck=") + sn[r.stuck]);
        for (int k = 0; k < N_RANKS; k++) t.push_back(std::string("power_") + RANK_NAME[k] + "=" + POWER_NAME[r.power[k]]);
        t.push_back(std::string("power_joker=") + POWER_NAME[r.power[13]]);
    } else if (r.family == COLLECT) {
        t.push_back("deal=" + std::to_string(r.deal));
        const char *mn[] = {"", "sets", "runs", "both"};
        const char *wn[] = {"none", "jokers", "twos"};
        t.push_back(std::string("meld=") + mn[r.melds]);
        t.push_back(std::string("wild=") + wn[r.wild]);
    } else if (r.family == CAPTURE) {
        t.push_back("deal=" + std::to_string(r.deal));
        t.push_back("table=" + std::to_string(r.table_start));
        const char *cn[] = {"", "rank", "sum", "both"};
        const char *an[] = {"cards", "spades", "points"};
        t.push_back(std::string("capture=") + cn[r.capture]);
        t.push_back(std::string("aim=") + an[r.aim]);
        t.push_back(std::string("sweep=") + (r.sweep ? "1" : "0"));
    } else {
        t.push_back("deal=" + std::to_string(r.deal));
        std::string tr = r.trump == T_NONE ? "none" : r.trump == T_TURN_UP ? "turn_up" : SUIT_NAME[(int)r.trump];
        t.push_back("trump=" + tr);
        t.push_back(std::string("follow=") + (r.follow_suit ? "1" : "0"));
        const char *gn[] = {"most", "fewest", "avoid_hearts"};
        t.push_back(std::string("goal=") + gn[r.goal]);
    }
    t.push_back(std::string("scoring=") + scn[r.scoring]);
    t.push_back("target=" + std::to_string(r.target));
    name_parts();
    return t;
}

// Back from tokens to a rule set. Returns false if the sequence is not a valid rule set
// (wrong field order, unknown value, or a combination the engine can't play).
inline bool from_tokens(const std::vector<std::string> &t, Rules &r) {
    r = Rules();
    if (t.empty()) return false;
    bool known = false;
    for (int f = 0; f < N_FAMILIES; f++)
        if (t[0] == std::string("family=") + FAMILY_NAME[f]) { r.family = (Family)f; known = true; }
    if (!known) return false;
    auto fields = fields_for(r.family);
    if (t.size() != fields.size() + 1) return false;
    std::map<std::string, std::string> v;
    for (size_t i = 0; i < fields.size(); i++) {
        const std::string &tok = t[i + 1];
        size_t eq = tok.find('=');
        if (eq == std::string::npos || tok.substr(0, eq) != fields[i].name) return false;
        std::string val = tok.substr(eq + 1);
        if (std::find(fields[i].values.begin(), fields[i].values.end(), val) == fields[i].values.end()) return false;
        v[fields[i].name] = val;
    }
    r.removed = v["deck"] == "32" ? 0x1F : 0;
    r.deal = std::stoi(v["deal"]);
    const std::string sc = v["scoring"];
    r.scoring = sc == "win_hand" ? S_WIN_HAND : sc == "cards_left" ? S_CARDS_LEFT : S_PER_HAND;
    r.target = std::stoi(v["target"]);
    std::string a = v["name_a"];
    for (auto &ch : a) if (ch == '_') ch = ' ';
    r.name = a + " " + v["name_b"];
    if (r.family == SHED) {
        r.jokers = std::stoi(v["jokers"]);
        r.match = 0;
        const char *mn[] = {"suit", "rank", "colour", "higher", "adjacent"};
        for (int b = 0; b < 5; b++) if (v[std::string("match_") + mn[b]] == "1") r.match |= 1 << b;
        if (!r.match) return false;
        const std::string st = v["stuck"];
        r.stuck = st == "draw_one" ? DRAW_ONE : st == "draw_until" ? DRAW_UNTIL : PASS;
        for (int k = 0; k <= N_RANKS; k++) {
            std::string key = k == 13 ? "power_joker" : std::string("power_") + RANK_NAME[k];
            for (int p = 0; p < N_POWERS; p++) if (v[key] == POWER_NAME[p]) r.power[k] = (Power)p;
        }
        if (r.jokers && r.power[13] != P_WILD && r.power[13] != P_DRAW_FOUR) return false;
        if (r.deal * 2 + 1 > r.deck_size()) return false;
    } else if (r.family == COLLECT) {
        const std::string m = v["meld"], w = v["wild"];
        r.melds = m == "sets" ? MELD_SETS : m == "runs" ? MELD_RUNS : MELD_SETS | MELD_RUNS;
        r.wild = w == "none" ? W_NONE : w == "jokers" ? W_JOKERS : W_TWOS;
        r.jokers = r.wild == W_JOKERS ? 2 : 0;
        if (r.removed || r.deal * 2 + 2 > r.deck_size()) return false;
        if (r.scoring == S_CARDS_LEFT) return false;
    } else if (r.family == CAPTURE) {
        r.table_start = std::stoi(v["table"]);
        const std::string c = v["capture"], a2 = v["aim"];
        r.capture = c == "rank" ? CAP_RANK : c == "sum" ? CAP_SUM : CAP_RANK | CAP_SUM;
        r.aim = a2 == "cards" ? AIM_CARDS : a2 == "spades" ? AIM_SPADES : AIM_POINTS;
        r.sweep = v["sweep"] == "1";
        if (r.deal * 2 + r.table_start > r.deck_size()) return false;
        if (r.scoring == S_CARDS_LEFT) return false;
    } else {
        const std::string tr = v["trump"];
        r.trump = tr == "none" ? T_NONE : tr == "turn_up" ? T_TURN_UP
                : (int8_t)(std::find(SUIT_NAME, SUIT_NAME + 4, tr) - SUIT_NAME);
        r.follow_suit = v["follow"] == "1";
        const std::string g = v["goal"];
        r.goal = g == "most" ? G_MOST : g == "fewest" ? G_FEWEST : G_AVOID_HEARTS;
        if (r.deal * 2 + 1 > r.deck_size()) return false;
    }
    return true;
}

inline std::string join(const std::vector<std::string> &t) {
    std::string s;
    for (auto &x : t) s += (s.empty() ? "" : " ") + x;
    return s;
}

inline std::vector<std::string> split(const std::string &s) {
    std::vector<std::string> out;
    std::istringstream in(s);
    std::string w;
    while (in >> w) out.push_back(w);
    return out;
}

}  // namespace cards
