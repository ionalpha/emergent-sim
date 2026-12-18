// The declarative experiment runner. The file format is documented in docs/experiments.md.
#pragma once

#include "json.hpp"

#include <string>

namespace headless
{
enum class Verdict
{
    Pass = 0,
    Fail = 1,        // an assertion was false
    Invalid = 2,     // the file or its arguments are not a valid experiment
    Unsupported = 3, // the world cannot answer something the experiment asks
    Error = 4        // the world failed or refused a call while running
};

const char* verdictName(Verdict v);

// Hard ceilings. An experiment's own "limits" may only lower them.
constexpr int64_t kMaxStepsCeiling = 100'000;
constexpr int64_t kMaxTotalStepsCeiling = 400'000; // every world stepped for the run, main plus replays and restores
constexpr size_t kMaxAssertions = 256;
constexpr size_t kMaxExperimentEvents = 10'000;

struct Outcome
{
    Verdict verdict = Verdict::Invalid;
    json::Value report; // the full JSON verdict
};

// `sceneBytes` is the scene file when `hasScene`, else the built-in default room is used.
Outcome runExperiment(const std::string& experimentText, const std::string& sceneBytes, bool hasScene);
} // namespace headless
