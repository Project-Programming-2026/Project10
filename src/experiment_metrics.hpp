#pragma once

#include "experiment.hpp"
#include "project10/evaluation/plot.hpp"

#include <array>

namespace project10::experiment {

struct MetricDefinition { const char* key; const char* label; };
inline constexpr MetricDefinition kMetrics[] = {
  {"conditional_mse", "Conditional MSE"},
  {"mean_mse", "Side-averaged MSE"},
  {"kendall", "Kendall distance"},
  {"weighted_kendall", "Weighted Kendall distance"},
  {"normalized_weighted_kendall", "Normalized weighted Kendall distance"},
  {"log_loss", "Pre-match cumulative Log Loss"},
  {"brier", "Pre-match cumulative Brier Score"}
};

inline constexpr const char* kP0Methods[] = {
  kBaselineMethod, "Integrated-fixed", "Integrated-adaptive", "Integrated-zero-start", "TrueSkillSide"
};

inline evaluation::MetricPlot metricPlot(const MetricDefinition& metric) {
  evaluation::MetricPlot plot{metric.key, metric.label, {}};
  if (std::string_view(metric.key) == "normalized_weighted_kendall")
    plot.missingReason = "Undefined: all latent abilities are equal";
  return plot;
}

}  // namespace project10::experiment
