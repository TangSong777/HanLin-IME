// Distributed under the BSD License
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <rime/composition.h>
#include <rime/context.h>
#include <rime/key_event.h>
#include <rime/service.h>
#include <rime/gear/translator_commons.h>
#include <rime/gear/correction_decoder.h>

namespace rime {
namespace {
enum Edit { Repeat = 1, Swap = 2, Neighbor = 4, Missing = 8, Extra = 16,
            Boundary = 32, Distant = 64 };
constexpr size_t kBeam = 32;
constexpr size_t kVariantCacheSize = 2048;
constexpr size_t kMaxRecords = 8192;
constexpr int kWindowDays = 45;

struct Preferences {
  bool enabled = true;
  int edits = 63;
  int strength = 1;
  int length = 96;
  int operations = 12;
  bool comments = true;
  bool learn = true;

  void Read(const path& file) {
    *this = Preferences{};
    std::ifstream source(file);
    string line;
    while (std::getline(source, line)) {
      std::istringstream fields(line);
      string key;
      int value;
      if (!(fields >> key >> value)) continue;
      if (key == "enabled:") enabled = value != 0;
      if (key == "edits:") edits = value & 63;
      if (key == "strength:") strength = std::clamp(value, 0, 2);
      if (key == "length:") length = std::clamp(value, 6, 96);
      if (key == "operations:") operations = std::clamp(value, 1, 12);
      if (key == "comments:") comments = value != 0;
      if (key == "learn:") learn = value != 0;
    }
    if (strength == 2 && (edits & Neighbor)) edits |= Distant;
  }
};

struct Counts {
  int yes = 0, no = 0, day = 0;
  double Weight(int today) const {
    return (std::log1p(yes) - std::log1p(no)) *
           std::exp2(-std::max(0, today - day) / double(kWindowDays));
  }
};

int Today() { return int(std::time(nullptr) / 86400); }

// Persist a stable identifier for local collocations, never the composed text.
string Token(const string& text) {
  uint64_t value = 14695981039346656037ULL;
  for (unsigned char c : text) {
    value ^= c;
    value *= 1099511628211ULL;
  }
  return std::to_string(value);
}

bool Adjacent(char a, char b) {
  static const string rows[] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
  for (int i = 0; i < 3; ++i) {
    auto x = rows[i].find(a);
    if (x == string::npos) continue;
    for (int j = 0; j < 3; ++j) {
      auto y = rows[j].find(b);
      if (y != string::npos)
        return std::abs(i - j) <= 1 &&
               std::abs((2 * int(x) + i) - (2 * int(y) + j)) <= 2;
    }
  }
  return false;
}

path IndexPath(const Prism& prism) {
  auto file = prism.file_path();
  file.replace_extension("");
  file.replace_extension(".correction.bin");
  return file;
}
}  // namespace

// The service owns one profile. Session changes share counters and coalesce
// writes, and teardown drains the writer before the DLL is released.
class CorrectionStore {
 public:
  static an<CorrectionStore> Open() {
    static std::weak_ptr<CorrectionStore> shared;
    auto store = shared.lock();
    if (!store) {
      store = New<CorrectionStore>();
      shared = store;
      store->Reload();
    }
    return store;
  }
  ~CorrectionStore() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
    }
    wake_.notify_one();
    if (writer_.joinable()) writer_.join();
  }
  Preferences settings;

  void Reload() {
    std::error_code ec;
    auto stamp = std::filesystem::last_write_time(settings_file_, ec);
    if (stamp != settings_stamp_) {
      settings.Read(settings_file_);
      settings_stamp_ = stamp;
    }
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock || dirty_ || writing_) return;
    stamp = std::filesystem::last_write_time(data_, ec);
    if (stamp == data_stamp_) return;
    if (ec && ec != std::errc::no_such_file_or_directory) return;
    if (!ec && (std::filesystem::file_size(data_, ec) > 1024 * 1024 || ec)) return;
    std::ifstream file(data_);
    if (!file && !ec) return;
    records_.clear();
    string line;
    while (records_.size() < kMaxRecords && std::getline(file, line)) {
      std::istringstream parts(line);
      string key;
      Counts counts;
      if (!(parts >> key >> counts.yes >> counts.no >> counts.day) ||
          key.size() < 4 || key.size() > 72 || key.back() != ':' ||
          counts.yes < 0 || counts.no < 0 || counts.yes > 1000000 ||
          counts.no > 1000000 || counts.day < 0 || counts.day > Today())
        continue;
      key.pop_back();
      if (key.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789") == string::npos)
        records_.emplace(key, counts);
    }
    data_stamp_ = stamp;
  }

  double Weight(const string& key) const {
    auto it = records_.find(key);
    return it == records_.end() ? 0 : it->second.Weight(Today());
  }
  int Positive(const string& key) const {
    auto it = records_.find(key);
    return it == records_.end() ? 0 : it->second.yes;
  }
  void Update(const string& key, int amount, bool undo = false) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!records_.count(key)) {
      if (undo) return;
      if (records_.size() >= kMaxRecords) {
        auto oldest = std::min_element(records_.begin(), records_.end(),
            [](auto& a, auto& b) { return a.second.day < b.second.day; });
        records_.erase(oldest);
      }
    }
    auto& counts = records_[key];
    auto& value = amount > 0 ? counts.yes : counts.no;
    value = std::clamp(value + (undo ? -1 : 1) * std::abs(amount), 0, 1000000);
    counts.day = Today();
    if (!counts.yes && !counts.no) records_.erase(key);
    dirty_ = true;
    if (!writer_.joinable()) writer_ = std::thread([this] { Save(); });
    wake_.notify_one();
  }

 private:
  using Stamp = std::filesystem::file_time_type;
  path data_ = Service::instance().deployer().user_data_dir / "hanlin-habits.yaml";
  path settings_file_ = Service::instance().deployer().user_data_dir / "hanlin-correction.yaml";
  Stamp data_stamp_{}, settings_stamp_{};
  std::mutex mutex_;
  std::condition_variable wake_;
  std::thread writer_;
  bool dirty_ = false, stopping_ = false, writing_ = false;
  map<string, Counts> records_;

  void Save() {
    auto pending = data_;
    pending += ".new";
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
      wake_.wait(lock, [&] { return dirty_ || stopping_; });
      if (!dirty_) break;
      dirty_ = false;
      writing_ = true;
      auto snapshot = records_;
      auto expected = data_stamp_;
      lock.unlock();
      std::ofstream file(pending, std::ios::binary | std::ios::trunc);
      file << "# HanLin habits v1\n";
      for (const auto& item : snapshot)
        file << item.first << ": " << item.second.yes << ' '
             << item.second.no << ' ' << item.second.day << '\n';
      file.close();
      std::error_code ec;
      auto stamp = std::filesystem::last_write_time(data_, ec);
      bool saved = file && stamp == expected;
      if (saved) {
        std::filesystem::rename(pending, data_, ec);
        saved = !ec;
      }
      if (saved) stamp = std::filesystem::last_write_time(data_, ec);
      else std::filesystem::remove(pending, ec);
      lock.lock();
      if (saved) data_stamp_ = stamp;
      writing_ = false;
    }
  }
};

bool PinyinPath::BuildGraph(const Prism& prism, SyllableGraph* graph) const {
  size_t pos = 0;
  graph->vertices[0] = kNormalSpelling;
  for (auto& step : steps) {
    int spelling;
    if (step.end <= pos || !prism.GetValue(step.spelling, &spelling))
      return false;
    auto& edge = graph->edges[pos][step.end];
    for (auto a = prism.QuerySpelling(spelling); !a.exhausted(); a.Next()) {
      auto props = a.properties();
      if (props.type != kNormalSpelling || props.is_correction) continue;
      props.end_pos = step.end;
      edge.emplace(a.syllable_id(), props);
    }
    if (edge.empty()) return false;
    for (const auto& item : edge)
      graph->indices[pos][item.first].push_back(&item.second);
    pos = step.end;
    graph->vertices[pos] = kNormalSpelling;
  }
  graph->input_length = graph->interpreted_length = pos;
  return pos != 0;
}

CorrectionDecoder::CorrectionDecoder(Context* context, Config* config, const Prism& prism)
    : context_(context), index_(IndexPath(prism)), store_(CorrectionStore::Open()) {
  ready_ = index_.Exists() && index_.Load() &&
           prism.schema_file_checksum() == index_.schema_file_checksum() &&
           prism.dict_file_checksum() == index_.dict_file_checksum();
  config->GetInt("hanlin_correction/max_input_length", &length_limit_);
  config->GetInt("hanlin_correction/max_operations_per_sentence", &operation_limit_);
  length_limit_ = std::clamp(length_limit_, 6, 96);
  operation_limit_ = std::clamp(operation_limit_, 1, 12);
  action_ = context_->property_update_notifier().connect(
      [this](Context* ctx, const string& name) {
        if (name == "hanlin_action") Control(ctx->get_property(name));
      });
  clear_ = context_->update_notifier().connect([this](Context* ctx) {
    if (ctx->input().empty()) {
      Reset();
      ignored_.clear();
    }
  });
  abort_ = context_->abort_notifier().connect([this](Context*) { Control("boundary"); });
  option_ = context_->option_update_notifier().connect(
      [this](Context*, const string& option) {
        if (option == "ascii_mode" || option == "dumb") Control("boundary");
      });
  boundary_ = context_->unhandled_key_notifier().connect(
      [this](Context*, const KeyEvent& key) {
        if (key.release()) return;
        transaction_.clear();
        previous_.clear();
        earlier_.clear();
      });
}
CorrectionDecoder::~CorrectionDecoder() = default;

void CorrectionDecoder::Reset() {
  offers_.clear();
  raw_.clear();
  if (!context_->get_property("hanlin_paths").empty())
    context_->set_property("hanlin_paths", "");
}

bool CorrectionDecoder::Canonical(const string& code) {
  int index;
  if (code.empty() || !index_.GetValue(code, &index)) return false;
  for (auto a = index_.QuerySpelling(index); !a.exhausted(); a.Next())
    if (a.properties().tips == code) return true;
  return false;
}

vector<CorrectionDecoder::Variant> CorrectionDecoder::Variants(const string& raw) {
  vector<Variant> variants;
  auto add = [&](const string& spelling, double cost, unsigned mask, int count = 1) {
    for (auto& v : variants) {
      if (v.spelling != spelling) continue;
      if (v.cost > cost) v = {spelling, cost, mask, count};
      return;
    }
    variants.push_back({spelling, cost, mask, count});
  };
  int id;
  if (index_.GetValue(raw, &id)) {
    for (auto a = index_.QuerySpelling(id); !a.exhausted(); a.Next()) {
      const auto canonical = a.properties().tips;
      if (raw == canonical) add(raw, 0, 0, 0);
      else if (canonical.size() == raw.size() + 1)
        add(canonical, 0.75, Missing);
    }
  }
  if (raw.size() < 2) return variants;
  for (size_t i = 0; i < raw.size(); ++i) {
    if (i && raw[i] == raw[i - 1]) continue;
    const string shorter = raw.substr(0, i) + raw.substr(i + 1);
    if (!index_.GetValue(shorter, &id)) continue;
    for (auto a = index_.QuerySpelling(id); !a.exhausted(); a.Next()) {
      const auto canonical = a.properties().tips;
      if (canonical == shorter) {
        bool repeated = i + 1 < raw.size() && raw[i] == raw[i + 1];
        if (repeated || raw.size() >= 3)
          add(shorter, repeated ? 0.30 : 1.0, repeated ? Repeat : Extra);
      } else if (canonical.size() == raw.size() && canonical != raw) {
        auto trial = raw;
        trial[i] = canonical[i];
        if (trial == canonical) {
          const bool near = Adjacent(raw[i], canonical[i]);
          if (near || raw.size() >= 3)
            add(canonical, near ? 0.85 : 1.8, near ? Neighbor : Distant);
        } else if (i + 1 < raw.size()) {
          trial = raw;
          std::swap(trial[i], trial[i + 1]);
          if (trial == canonical) add(canonical, 0.45, Swap);
        }
      }
    }
  }
  if (raw.size() >= 4 && raw.size() <= 6) {
    for (size_t i = 0; i + 1 < raw.size(); ++i) {
      string trial = raw;
      std::swap(trial[i], trial[i + 1]);
      for (size_t j = 0; j + 1 < raw.size(); ++j) {
        if (i == j) continue;
        std::swap(trial[j], trial[j + 1]);
        if (trial != raw && Canonical(trial)) add(trial, 0.95, Swap, 2);
        std::swap(trial[j], trial[j + 1]);
      }
    }
  }
  std::stable_sort(variants.begin(), variants.end(),
                   [](auto& a, auto& b) { return a.cost < b.cost; });
  if (variants.size() > 12) variants.resize(12);
  return variants;
}

bool CorrectionDecoder::Unfinished(const string& tail) {
  // The correction index also contains deletions. Cache only verified
  // prefixes of canonical syllables, a finite set for this loaded index.
  if (prefixes_.count(tail)) return true;
  vector<Prism::Match> matches;
  index_.ExpandSearch(tail, &matches, 0);
  for (const auto& match : matches) {
    for (auto a = index_.QuerySpelling(match.value); !a.exhausted(); a.Next()) {
      const auto spelling = a.properties().tips;
      if (spelling.size() > tail.size() && spelling.compare(0, tail.size(), tail) == 0) {
        prefixes_.insert(tail);
        return true;
      }
    }
  }
  return false;
}

vector<PinyinPath> CorrectionDecoder::Search(const string& input) {
  const auto& settings = store_->settings;
  const size_t size = input.size();
  // No expensive word lookups for a fully spelled input, even if the
  // original translator chooses an alternate split or a custom phrase.
  vector<bool> exact(size + 1);
  exact[0] = true;
  for (size_t pos = 0; pos < size; ++pos) {
    if (!exact[pos]) continue;
    for (size_t len = 1; len <= 6 && pos + len <= size; ++len)
      if (Canonical(input.substr(pos, len))) exact[pos + len] = true;
  }
  if (exact.back()) return {};

  // The last syllable may still be in progress.
  vector<bool> unfinished(size);
  for (size_t len = 1; len < 6 && len <= size; ++len) {
    const size_t pos = size - len;
    unfinished[pos] = Unfinished(input.substr(pos));
    if (exact[pos] && unfinished[pos]) return {};
  }

  // An extension can enter many paths. Keep its strings once, outside
  // the sorted beam, so pruning and insertion only move small records.
  struct Edge {
    PinyinStep step;
    string edit;
    size_t split;
  };
  vector<Edge> edges;
  struct Node {
    const Node* previous = nullptr;
    size_t edge = 0;
    double cost = 0;
    double score = 0;
    int operations = 0;
  };
  // All edges go forward. Once a position is expanded, its entries cannot
  // move again. Only unfold complete paths after the beam has been pruned.
  vector<vector<Node>> beams(size + 1);
  beams[0].emplace_back();
  const int limit = std::min(settings.operations, operation_limit_);
  for (size_t pos = 0; pos < size; ++pos) {
    if (beams[pos].empty()) continue;
    auto extend = [&](size_t end, const Variant& variant, size_t split) {
      if ((settings.edits & variant.mask) != variant.mask) return;
      double cost = variant.cost;
      string edit;
      if (variant.count) {
        edit = "e_" + input.substr(pos, end - pos) + "_" + variant.spelling;
        if (settings.learn)
          cost *= 1.0 - std::clamp(store_->Weight(edit) * 0.13, -0.6, 0.45);
      }
      const double penalty = (split ? 0.90 : 0.45) +
                             (variant.spelling.size() == 1 ? 0.4 : 0.0);
      auto& target = beams[end];
      const size_t edge = edges.size();
      for (const auto& prior : beams[pos]) {
        const int count = prior.operations + variant.count;
        if (count > limit || prior.cost + cost > 8.0) continue;
        const double rank = prior.score + cost + penalty;
        if (target.size() == kBeam && rank >= target.back().score) break;
        auto at = std::upper_bound(target.begin(), target.end(), rank,
            [](double score, const Node& node) { return score < node.score; });
        if (edge == edges.size())
          edges.push_back({{variant.spelling, end}, std::move(edit), split});
        target.insert(at, {&prior, edge, prior.cost + cost, rank, count});
        if (target.size() > kBeam) target.pop_back();
      }
    };
    for (size_t len = 1; len <= 7 && pos + len <= size; ++len) {
      string raw = input.substr(pos, len);
      auto it = cache_.find(raw);
      if (it == cache_.end()) {
        // Evict a single spelling. A full reset makes the next long input
        // rebuild every previously seen substring on the same keystroke.
        if (cache_.size() == kVariantCacheSize) {
          cache_.erase(cache_order_.front());
          cache_order_.pop_front();
        }
        cache_order_.push_back(raw);
        it = cache_.emplace(raw, Variants(raw)).first;
      }
      for (const auto& variant : it->second) {
        if (len == 1 && variant.count && (!exact[pos] || pos + 1 == size)) continue;
        if (variant.count && pos + len == size && unfinished[pos]) {
          // A genuine earlier typo can coexist with a partial final syllable.
          // Its completion carries no error or learning signal of its own.
          if (variant.spelling.compare(0, len, raw) == 0)
            extend(size, {variant.spelling, 0.0, 0, 0}, 0);
          continue;
        }
        extend(pos + len, variant, 0);
      }
    }
    if (!(settings.edits & Boundary)) continue;
    for (size_t left = 2; left <= 6 && pos + left + 2 <= size; ++left) {
      auto middle = pos + left;
      string first = input.substr(pos, left);
      if (first.back() == input[middle]) continue;
      first.back() = input[middle];
      if (!Canonical(first)) continue;
      for (size_t right = 2; right <= 6 && middle + right <= size; ++right) {
        auto second = input.substr(middle, right);
        second[0] = input[middle - 1];
        if (Canonical(second))
          extend(middle + right, {first + second, 1.2, Boundary, 1}, left);
      }
    }
  }
  vector<PinyinPath> paths;
  set<string> unique;
  for (const auto& tail : beams.back()) {
    if (tail.operations == 0 || tail.operations * 3 > size) continue;
    PinyinPath path;
    path.cost = tail.cost;
    path.operations = tail.operations;
    string spelling;
    for (const Node* n = &tail; n->previous; n = n->previous) {
      const auto& edge = edges[n->edge];
      if (!edge.edit.empty()) path.edits.push_back(edge.edit);
      if (edge.split) {
        path.steps.push_back({edge.step.spelling.substr(edge.split), edge.step.end});
        // A boundary swap preserves the combined length of both syllables.
        const size_t start = edge.step.end - edge.step.spelling.size();
        path.steps.push_back({edge.step.spelling.substr(0, edge.split), start + edge.split});
      } else {
        path.steps.push_back(edge.step);
      }
      spelling = edge.step.spelling + spelling;
    }
    if (path.steps.size() < 2 || !unique.insert(spelling).second) continue;
    std::reverse(path.steps.begin(), path.steps.end());
    std::reverse(path.edits.begin(), path.edits.end());
    paths.push_back(std::move(path));
    if (paths.size() >= (size > 48 ? 3 : 6)) break;
  }
  return paths;
}

double CorrectionDecoder::ContextScore(const string& text) {
  if (previous_.empty() || !store_->settings.learn) return 0;
  const auto token = previous_ + "_" + Token(text);
  double bonus = store_->Weight("b_" + token);
  if (!earlier_.empty()) bonus += store_->Weight("t_" + earlier_ + "_" + token);
  return std::min(2.5, bonus * 0.5);
}

an<Translation> CorrectionDecoder::Personalize(an<Translation> original, size_t end) {
  if (!original || previous_.empty() || !store_->settings.learn || original->exhausted())
    return original;
  vector<an<Phrase>> prefix;
  auto first = As<Phrase>(original->Peek());
  if (!first || first->end() != end || first->type() == "sentence") return original;
  while (!original->exhausted() && prefix.size() < 8) {
    auto item = As<Phrase>(original->Peek());
    if (!item || item->end() != end || item->type() != first->type()) break;
    prefix.push_back(item);
    original->Next();
  }
  size_t best = 0;
  double score = first->weight() + ContextScore(first->text());
  for (size_t i = 1; i < prefix.size(); ++i) {
    double bonus = ContextScore(prefix[i]->text());
    if (bonus > 0 && prefix[i]->weight() + bonus > score + 0.25) {
      best = i;
      score = prefix[i]->weight() + bonus;
    }
  }
  auto ordered = New<FifoTranslation>();
  ordered->Append(prefix[best]);
  for (size_t i = 0; i < prefix.size(); ++i)
    if (i != best) ordered->Append(prefix[i]);
  return ordered + original;
}

an<Translation> CorrectionDecoder::Rank(const string& input, size_t start,
                                        an<Translation> original, const Decode& decode) {
  if (raw_.empty()) {
    store_->Reload();
    // Direct commits (e.g. a keypad digit) can bypass the phrase notifier.
    // Do not associate the next word with a token from before the boundary.
    if (!previous_.empty() && Token(context_->commit_history().latest_text()) != previous_) {
      earlier_.clear();
      previous_.clear();
    }
  }
  if (input != raw_) {
    transaction_.clear();
    if (!ignored_.empty() && ignored_ != input) ignored_.clear();
  }
  Reset();
  raw_ = input;
  const auto& settings = store_->settings;
  original = Personalize(original, start + input.size());
  if (!original || original->exhausted() || !ready_ || !settings.enabled || input.size() < 6 ||
      input.size() > std::min(length_limit_, settings.length) ||
      input.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != string::npos ||
      ignored_ == input || start + input.size() != context_->input().size() ||
      input.find_first_of("aeiouv") == string::npos)
    return original;
  auto top = As<Phrase>(original->Peek());
  if (!top) return original;
  const bool complete = top->end() == start + input.size();
  const bool exact_word = complete && top->is_exact_match() && top->type() != "sentence";
  if (exact_word && top->entry().quality_len == input.size()) return original;
  const double scale[] = {9.0, 6.0, 4.0};
  const double margin[] = {5.0, 2.0, 0.5};
  const double baseline = complete ? top->weight() : -1e9;
  for (auto& path : Search(input)) {
    auto phrase = decode(path);
    if (!phrase || !phrase->is_exact_match() || phrase->end() != start + input.size() ||
        phrase->code().size() != path.steps.size()) continue;
    double score = phrase->weight() - path.cost * scale[settings.strength]
                   + ContextScore(phrase->text());
    if (phrase->type() != "sentence" && top->type() == "sentence")
      score -= 5.0;
    // A single missing vowel can split one syllable into several initials.
    // Reward the repaired segmentation only for an internal omission in a
    // generated sentence. Exact words and ordinary abbreviations stay ahead.
    if (complete && top->type() == "sentence" && path.operations == 1 &&
        top->code().size() > path.steps.size()) {
      size_t pos = 0;
      for (const auto& step : path.steps) {
        const auto raw = input.substr(pos, step.end - pos);
        pos = step.end;
        if (raw.size() >= 2 && step.spelling.size() == raw.size() + 1 &&
            raw.front() == step.spelling.front() && raw.back() == step.spelling.back() &&
            !Canonical(raw)) {
          score += 1.6 * std::min<size_t>(2, top->code().size() - path.steps.size());
          break;
        }
      }
    }
    offers_.push_back({phrase, std::move(path), score});
  }
  if (offers_.empty()) return original;
  std::stable_sort(offers_.begin(), offers_.end(),
                   [](auto& a, auto& b) { return a.score > b.score; });
  auto prefix = New<FifoTranslation>();
  std::ostringstream details;
  set<string> seen;
  bool kept = false;
  for (const auto& offer : offers_) {
    auto& cand = offer.candidate;
    // Do not crowd the menu with speculative variants of an already strong
    // result. The untouched stream below always contains the original choice.
    if (offer.score < offers_.front().score - 7.0) break;
    if (!seen.insert(cand->text()).second) continue;
    if (cand->text() == top->text()) {
      if (!kept) prefix->Append(top);
      kept = true;
    } else {
      if (seen.size() > 3) break;
      if (!kept && (exact_word || offer.score <= baseline + margin[settings.strength])) {
        prefix->Append(top);
        kept = true;
      }
      cand->set_quality(top->quality());
      prefix->Append(cand);
    }
    if (cand->text() == top->text() && offer.path.edits.size() == 1 &&
        offer.path.edits.front().find('_', 2) == 3) continue;
    details << cand->text() << '\t' << offer.path.cost << '\t';
    for (auto& edit : offer.path.edits) {
      auto join = edit.find('_', 2);
      details << edit.substr(2, join - 2) << "→" << edit.substr(join + 1) << ' ';
    }
    details << '\t' << settings.comments << '\n';
  }
  context_->set_property("hanlin_paths", details.str());
  return New<DistinctTranslation>(prefix + original);
}

void CorrectionDecoder::Observe(const string& key, int amount) {
  store_->Update(key, amount);
  transaction_.emplace_back(key, amount);
}
void CorrectionDecoder::Feedback(const PinyinPath& path, bool accepted, int amount) {
  for (const auto& edit : path.edits)
    Observe(edit, accepted ? amount : -amount);
}

void CorrectionDecoder::Commit(Context* context) {
  transaction_.clear();
  old_previous_ = previous_;
  old_earlier_ = earlier_;
  auto selected = context->GetSelectedCandidate();
  auto genuine = selected ? Candidate::GetGenuineCandidate(selected) : nullptr;
  auto phrase = As<Phrase>(genuine);
  if (!store_->settings.learn || !phrase || context->get_option("ascii_mode") ||
      context->get_option("dumb") || phrase->end() != context->input().size()) {
    previous_.clear();
    earlier_.clear();
    return;
  }
  if (!offers_.empty() && raw_ == context->input().substr(phrase->start())) {
    auto it = std::find_if(offers_.begin(), offers_.end(),
        [&](auto& item) { return item.candidate->text() == phrase->text(); });
    const auto shown = context->get_property("hanlin_paths");
    if (it != offers_.end() &&
        ("\n" + shown).find("\n" + phrase->text() + "\t") != string::npos)
      Feedback(it->path, true, 1);
    else if (it == offers_.end() && !shown.empty())
      Feedback(offers_.front().path, false, 1);
  }
  if (phrase->code().size() > 5 || phrase->start() != 0 ||
      phrase->text().find_first_of("0123456789abcdefghijklmnopqrstuvwxyz") != string::npos) {
    previous_.clear();
    earlier_.clear();
    return;
  }
  auto token = Token(phrase->text());
  if (!previous_.empty()) {
    Observe("b_" + previous_ + "_" + token, 1);
    if (!earlier_.empty()) Observe("t_" + earlier_ + "_" + previous_ + "_" + token, 1);
  }
  earlier_ = previous_;
  previous_ = token;
}

int CorrectionDecoder::ObservePhrase(const string& text, bool relearning) {
  if (!store_->settings.learn) return 0;
  // Older exclusions and edits from the settings window may still have a
  // high p_ count. Only observations made after removal qualify for re-entry.
  const auto key = (relearning ? "r_" : "p_") + Token(text);
  Observe(key, 1);
  return store_->Positive(key);
}
void CorrectionDecoder::Undo() {
  if (transaction_.empty()) return;
  for (auto& item : transaction_) store_->Update(item.first, item.second, true);
  transaction_.clear();
  previous_ = old_previous_;
  earlier_ = old_earlier_;
}
void CorrectionDecoder::ResetPhrase(const string& text, int observations) {
  const auto token = Token(text);
  for (const auto& key : {"p_" + token, "r_" + token}) {
    const int count = store_->Positive(key);
    if (count) store_->Update(key, count, true);
    auto remove = [&](const auto& item) { return item.first == key; };
    transaction_.erase(std::remove_if(transaction_.begin(), transaction_.end(), remove),
                       transaction_.end());
  }
  // A provisional word still needs one more observation to be promoted.
  if (observations) Observe("p_" + token, observations);
}

void CorrectionDecoder::Control(const string& action) {
  if (action == "boundary") {
    Reset();
    transaction_.clear();
    earlier_.clear();
    previous_.clear();
    ignored_.clear();
    return;
  }
  if (action.size() < 2 || raw_.empty()) return;
  for (const auto& item : offers_) {
    if (item.candidate->text() != action.substr(1)) continue;
    if (action[0] == '-') ignored_ = raw_;
    else if (action[0] == '+') {
      for (auto& edit : item.path.edits) store_->Update(edit, 4);
    }
    return;
  }
}
}  // namespace rime
