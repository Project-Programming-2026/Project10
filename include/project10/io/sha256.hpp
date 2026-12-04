#pragma once

#include <filesystem>
#include <string>

namespace project10::io {

// 通常ファイルの全バイトをハッシュし、小文字の16進表記を返す。
std::string sha256File(const std::filesystem::path& path);

}
