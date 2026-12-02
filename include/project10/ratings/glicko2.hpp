#pragma once
#include "project10/simulation/skill_matches.hpp"
#include <filesystem>
using namespace std;
namespace fs = filesystem;

void generate_glicko2_prediction(int run_id, fs::path file_path);
void generate_glicko2_prediction(int run_id, fs::path file_path,
  fs::path matches_file, fs::path output_file, fs::path rating_output_file = {});

class Glicko2System: public RatingSystem{
public:
    Glicko2System(fs::path runDir);
    explicit Glicko2System(const vector<int>& ids);
    ~Glicko2System() override;
    double getRating(int playerId) const override;
    void update(const vector<Match>& matches) override;
};
