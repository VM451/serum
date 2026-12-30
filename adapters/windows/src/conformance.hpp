#pragma once

#include <string>
#include <vector>

namespace serum {

struct ConformanceSummary {
    size_t scenarios = 0;
    size_t steps = 0;
    size_t checks = 0;
    std::vector<std::string> failures;
};

/// Replays every JSON scenario in `scenarios_dir` through the real Blood ABI,
/// checks expectations, and compares each frame with the Blood-encoded golden
/// frame in `golden_dir`.
ConformanceSummary run_conformance_dir(const std::string& scenarios_dir, const std::string& golden_dir);

}  // namespace serum
