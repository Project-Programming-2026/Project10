#include "project10/evaluation/plot.hpp"

#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
void plotSummary(int argc, char** argv) {
  if (argc < 3 || std::string_view(argv[2]).empty())
    throw std::invalid_argument("--experiment-summaryに集計ディレクトリを指定してください。");
  std::string output, titlePrefix, gnuplot = "gnuplot";
  std::vector<std::string> methods;
  bool png = false, rainbow = false;
  for (int i = 3; i < argc; ++i) {
    const std::string_view option = argv[i];
    if (option == "--png") png = true;
    else if (option == "--rainbow") rainbow = true;
    else if (i + 1 < argc && !std::string_view(argv[i + 1]).empty() &&
             std::string_view(argv[i + 1]).substr(0, 2) != "--" &&
             (option == "--output" || option == "--gnuplot" || option == "--method" || option == "--title-prefix")) {
      const std::string value = argv[++i];
      if (option == "--method") methods.push_back(value);
      else if (option == "--gnuplot") gnuplot = value;
      else if (option == "--title-prefix") titlePrefix = value;
      else if (output.empty()) output = value;
      else throw std::invalid_argument("--outputは一度だけ指定してください。");
    } else throw std::invalid_argument("不正なオプション、または引数不足です: " + std::string(option));
  }
  if (output.empty()) throw std::invalid_argument("--outputに描画先を指定してください。");
  project10::evaluation::plotExperimentSummary(argv[2], output, methods, rainbow, png, gnuplot, titlePrefix);
  std::cout << "グラフ保存先: " << std::filesystem::absolute(output).string() << '\n';
}
}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc > 1 && std::string_view(argv[1]) == "--experiment-summary") {
      plotSummary(argc, argv);
      return 0;
    }
    const auto options = project10::evaluation::parseFileOptions(argc, argv, true);
    if (options.help) {
      std::cout << "project10_plot [--ranking] [--png] [--name graphs] [--gnuplot executable]\n"
                << "run IDを標準入力から読みます。既存出力は上書きしません。\n"
                << "project10_plot --input label run_ID CSV [--input ...] --name name [--ranking] [--png] [--gnuplot executable]\n"
                << "任意のMSE CSVまたは順位評価CSVを描画し、runs/comparisons/name/へ保存します。\n"
                << "project10_plot --experiment-summary directory --output directory --method ID [--method ID ...] [--rainbow] [--title-prefix text] [--png] [--gnuplot executable]\n"
                << "保存済みの集計結果から、手法を選んで条件付きMSEと正規化重み付きKendall距離を描画します。\n";
      return 0;
    }
    if (!options.inputs.empty()) {
      const auto output = project10::evaluation::plotFiles(options.inputs, options.name,
        options.png, options.gnuplot, options.arguments, options.ranking);
      std::cout << "グラフ保存先: " << output.string() << '\n';
      return 0;
    }
    std::cout << "Enter run ID: ";
    std::string input;
    std::getline(std::cin, input);
    std::istringstream parser(input);
    int runID;
    if (!(parser >> runID) || runID < 0 || !(parser >> std::ws).eof()) {
      throw std::invalid_argument("run IDが不正です。0以上の整数を入力してください。");
    }
    project10::evaluation::plotRun(runID, options.png, options.name.empty() ? "graphs" : options.name,
                                 options.gnuplot, std::cout, nullptr, false, options.ranking);
  } catch (const std::exception& error) {
    std::cerr << "エラー: " << error.what() << '\n';
    return 1;
  }
}
