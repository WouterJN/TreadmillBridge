#pragma once
// A program as a Garmin workout (FIT file type 5): steps by time or distance with a speed range, heart-rate range
// or open target, and repeats folded back (6 x [1:00 fast, 2:00 easy] instead of 12 steps). The incline goes into
// the step name (watches cannot set it). A watch imports it when the file is copied to GARMIN/NewFiles over USB.
#include <stdint.h>

#include <string>
#include <vector>

#include "workout.h"

namespace bridge {

constexpr size_t kFitWorkoutMaxSteps = 100;  // most watches take up to 100 steps (repeats count as one)

// False with error when the program has more steps than a watch takes, even with repeats folded.
bool fitWorkout(const workout::Program& p, uint32_t createdUtc, std::vector<uint8_t>& out, std::string& error);

}  // namespace bridge
