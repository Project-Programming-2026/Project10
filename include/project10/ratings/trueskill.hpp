#pragma once

#include "project10/simulation/matches.hpp"

#include <ostream>
#include <vector>

namespace project10::ratings {

struct TrueSkillRating {
  double mu = 25.0;
  double sigma = 25.0 / 3.0;
};

struct TrueSkillSideEffect {
  double mu = 0.0;
  double sigma = 25.0 / 6.0;
};

void updateTrueSkill(TrueSkillRating& a, TrueSkillRating& b, int resultA);
double predictTrueSkill(const TrueSkillRating& a, const TrueSkillRating& b);
void updateTrueSkillWithSide(TrueSkillRating& a, TrueSkillRating& b, TrueSkillSideEffect& side,
                            int resultA, int condition);
double predictTrueSkillWithSide(const TrueSkillRating& a, const TrueSkillRating& b,
                                const TrueSkillSideEffect& side, int condition);
void writeTrueSkillPredictions(
  std::ostream& output, int runID, int numPlayers, int interval,
  const std::vector<Match>& matches
);
void writeTrueSkillWithSidePredictions(
  std::ostream& output, std::ostream& effectTrace, int runID, int numPlayers, int interval,
  const std::vector<Match>& matches, std::ostream* online = nullptr
);

}
