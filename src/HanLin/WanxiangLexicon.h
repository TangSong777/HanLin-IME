#pragma once

#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>

namespace hanlin {

// The old database stores atonal syllables. Normalize them against the Wanxiang
// character table so that the new prism can look up the migrated entries.
class WanxiangLexicon {
 public:
  explicit WanxiangLexicon(const std::filesystem::path& syllables);
  bool Convert(const std::filesystem::path& source,
               const std::filesystem::path& destination) const;

 private:
  std::string ConvertCode(std::string_view code, std::string_view word) const;

  std::map<std::wstring, std::pair<int, std::wstring>> readings_;
};

}  // namespace hanlin
