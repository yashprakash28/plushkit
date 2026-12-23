// Automatic rigging of a plain mesh onto the standard skeleton (fit.cpp).
#pragma once
#include <functional>
#include <string>
#include <vector>
#include "json.hpp"
#include "character.h"

namespace px {

struct FitOptions {
    int quarterTurns = 0;    // extra 90 degree turns, if the automatic guess is wrong
    bool flipFront = false;  // the automatic front/back guess was wrong
    bool addFace = true;
};

struct FitReport {
    bool ok = false;
    std::string error;
    std::vector<std::string> notes;  // what had to be guessed, in plain words
    nlohmann::json metrics;
};

bool autoFit(Character& ch, const FitOptions& opt, FitReport& report,
             const std::function<void(float, const std::string&)>& progress = {});

}  // namespace px
