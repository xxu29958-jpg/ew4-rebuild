#pragma once

#include "rules.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace dispatch {

// A journal is at most sixteen commands. Rebuild through the authoritative
// transition rather than trusting a duplicate deserializer of live objects.
struct Step {
    Command command;
    Key before, after, traffic, demand, arrivals;
    bool operator==(const Step&) const = default;
};
struct Match {
    Key seed;
    int first;
    World world;
    std::vector<Step> log;
    std::vector<Receipt> delivered;
};

Match begin(const Network& g, Key seed, int first);
Status apply(const Network& g, Match& match, const Command& command);
std::string save(const Network& g, const Match& match, Key configuration);
Match restore(const Network& g, std::string_view data, Key configuration,
              std::vector<View>* observations = nullptr, std::vector<Survey>* surveys = nullptr);

} // namespace dispatch
