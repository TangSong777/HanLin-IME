#include "WanxiangLexicon.h"

#include <windows.h>

#include <cmath>
#include <cstdlib>
#include <sstream>
#include <tuple>

namespace hanlin {
namespace {

std::wstring Wide(std::string_view text) {
  const auto size = static_cast<int>(text.size());
  const auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, nullptr, 0);
  std::wstring result(length, L'\0');
  if (length) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, result.data(), length);
  return result;
}

std::string Utf8(std::wstring_view text) {
  const auto size = static_cast<int>(text.size());
  const auto length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, nullptr, 0, nullptr, nullptr);
  std::string result(length, '\0');
  if (length) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, result.data(), length, nullptr, nullptr);
  return result;
}

std::wstring PlainPinyin(std::wstring code) {
  constexpr std::wstring_view marked = L"āáǎàēéěèīíǐìōóǒòūúǔùüǖǘǚǜńňǹḿ";
  constexpr std::wstring_view plain =  L"aaaaeeeeiiiioooouuuuvvvvvnnnm";
  for (auto& ch : code) {
    const auto index = marked.find(ch);
    if (index != marked.npos) ch = plain[index];
  }
  if (code.size() > 1 && std::wstring_view(L"jqxy").find(code.front()) != marked.npos && code[1] == L'v')
    code[1] = L'u';
  return code;
}

void TrimNewline(std::string& line) {
  if (!line.empty() && line.back() == '\r') line.pop_back();
}

// Rime snapshots may contain multiple tone variants of the same committed
// word. Prefer the strongest recorded entry when conversion makes keys equal.
std::tuple<long long, double, unsigned long> Strength(const std::string& value) {
  int count = 0;
  double weight = 0;
  unsigned long tick = 0;
  if (sscanf_s(value.c_str(), "c=%d d=%lf t=%lu", &count, &weight, &tick) != 3 ||
      !std::isfinite(weight)) return {};
  return {std::abs(static_cast<long long>(count)), weight, tick};
}

}  // namespace

WanxiangLexicon::WanxiangLexicon(const std::filesystem::path& syllables) {
  std::ifstream input(syllables, std::ios::binary);
  std::string line;
  while (std::getline(input, line)) {
    const auto first_tab = line.find('\t');
    if (first_tab == line.npos || line.empty() || line.front() == '#') continue;
    const auto second_tab = line.find('\t', first_tab + 1);
    if (second_tab == line.npos) continue;
    const auto word = Wide(std::string_view(line).substr(0, first_tab));
    const auto code = Wide(std::string_view(line).substr(first_tab + 1, second_tab - first_tab - 1));
    if (word.empty() || code.empty()) continue;
    const auto key = word + L"\t" + PlainPinyin(code);
    const auto weight = atoi(line.c_str() + second_tab + 1);
    auto [entry, inserted] = readings_.try_emplace(key, weight, code);
    if (!inserted && weight > entry->second.first) entry->second = {weight, code};
  }
}

std::string WanxiangLexicon::ConvertCode(std::string_view code, std::string_view word) const {
  const auto text = Wide(word);
  std::wistringstream syllables{Wide(code)};
  std::wstring token;
  std::wstring result;
  size_t offset = 0;
  while (syllables >> token) {
    if (offset >= text.size()) return std::string(code);
    const bool literal = offset + token.size() <= text.size() &&
        CompareStringOrdinal(text.data() + offset, static_cast<int>(token.size()),
                             token.data(), static_cast<int>(token.size()), TRUE) == CSTR_EQUAL;
    if (literal) {
      result += token + L' ';
      offset += token.size();
      continue;
    }
    const size_t units = IS_HIGH_SURROGATE(text[offset]) && offset + 1 < text.size() ? 2 : 1;
    const auto plain = PlainPinyin(token);
    const auto reading = readings_.find(text.substr(offset, units) + L"\t" + plain);
    // Already accented entries keep their original reading.
    result += (reading != readings_.end() && token == plain ? reading->second.second : token) + L' ';
    offset += units;
  }
  return offset == text.size() && !result.empty() ? Utf8(result) : std::string(code);
}

bool WanxiangLexicon::Convert(const std::filesystem::path& source,
                             const std::filesystem::path& destination) const {
  if (readings_.empty()) return false;
  std::ifstream input(source, std::ios::binary);
  if (!input) return false;
  constexpr std::string_view key = "#@/db_name\t";
  std::string line, header;
  bool named = false;
  std::map<std::string, std::string> entries;
  while (std::getline(input, line)) {
    TrimNewline(line);
    if (line.rfind(key, 0) == 0) {
      if (named || (line.substr(key.size()) != "rime_ice" && line.substr(key.size()) != "wanxiang"))
        return false;
      header += "#@/db_name\twanxiang\n";
      named = true;
    } else if (line.empty() || line.front() == '#') {
      header += line + '\n';
    } else {
      const auto first_tab = line.find('\t');
      const auto last_tab = line.rfind('\t');
      if (!first_tab || first_tab == last_tab || last_tab + 1 >= line.size()) return false;
      const auto word = std::string_view(line).substr(first_tab + 1, last_tab - first_tab - 1);
      const auto code = ConvertCode(std::string_view(line).substr(0, first_tab), word);
      const auto value = line.substr(last_tab + 1);
      const auto entry_key = code + '\t' + std::string(word);
      auto [entry, inserted] = entries.try_emplace(entry_key, value);
      if (!inserted && Strength(value) > Strength(entry->second)) entry->second = value;
    }
  }
  if (!input.eof() || !named) return false;
  std::ofstream output(destination, std::ios::binary | std::ios::trunc);
  output << header;
  for (const auto& [entry, weight] : entries) output << entry << '\t' << weight << '\n';
  output.close();
  return static_cast<bool>(output);
}

}  // namespace hanlin
