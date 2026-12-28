//
// Copyright RIME Developers
// Distributed under the BSD License
//
// Script translator
//
// 2011-07-10 GONG Chen <chen.sst@gmail.com>
//
#include <algorithm>
#include <iterator>
#include <stack>
#include <cmath>
#include <utf8.h>
#include <boost/algorithm/string/join.hpp>
#include <boost/range/adaptor/reversed.hpp>
#include <rime/common.h>
#include <rime/composition.h>
#include <rime/candidate.h>
#include <rime/config.h>
#include <rime/context.h>
#include <rime/engine.h>
#include <rime/key_event.h>
#include <rime/language.h>
#include <rime/schema.h>
#include <rime/translation.h>
#include <rime/algo/syllabifier.h>
#include <rime/algo/strings.h>
#include <rime/dict/corrector.h>
#include <rime/dict/dictionary.h>
#include <rime/dict/user_dictionary.h>
#include <rime/gear/poet.h>
#include <rime/gear/script_translator.h>
#include <rime/gear/translator_commons.h>

// static const char* quote_left = "\xef\xbc\x88";
// static const char* quote_right = "\xef\xbc\x89";

namespace rime {

namespace {

constexpr size_t kMaxAutoPhraseLength = 5;
constexpr size_t kMaxRelearnLength = 7;
constexpr auto kAutoPhraseInterval = std::chrono::seconds(5);

bool IsSingleHanCharacter(const string& text) {
  auto begin = text.begin();
  const auto end = text.end();
  if (begin == end || !utf8::is_valid(begin, end))
    return false;
  const auto ch = utf8::unchecked::next(begin);
  return begin == end &&
         (ch == 0x3007 || (ch >= 0x3400 && ch <= 0x4dbf) ||
          (ch >= 0x4e00 && ch <= 0x9fff) ||
          (ch >= 0xf900 && ch <= 0xfaff) ||
          (ch >= 0x20000 && ch <= 0x2ee5f) ||
          (ch >= 0x2f800 && ch <= 0x2fa1f) ||
          (ch >= 0x30000 && ch <= 0x33fff));
}

struct SyllabifyTask {
  const Code& code;
  const SyllableGraph& graph;
  size_t target_pos;
  function<void(SyllabifyTask* task,
                size_t depth,
                size_t current_pos,
                size_t next_pos)>
      push;
  function<void(SyllabifyTask* task, size_t depth)> pop;
};

static bool syllabify_dfs(SyllabifyTask* task,
                          size_t depth,
                          size_t current_pos) {
  if (depth == task->code.size()) {
    return current_pos == task->target_pos;
  }
  SyllableId syllable_id = task->code.at(depth);
  auto z = task->graph.edges.find(current_pos);
  if (z == task->graph.edges.end())
    return false;
  // favor longer spellings
  for (const auto& y : boost::adaptors::reverse(z->second)) {
    size_t end_vertex_pos = y.first;
    if (end_vertex_pos > task->target_pos)
      continue;
    auto x = y.second.find(syllable_id);
    if (x != y.second.end()) {
      task->push(task, depth, current_pos, end_vertex_pos);
      if (syllabify_dfs(task, depth + 1, end_vertex_pos))
        return true;
      task->pop(task, depth);
    }
  }
  return false;
}

}  // anonymous namespace

class ScriptSyllabifier : public PhraseSyllabifier {
 public:
  ScriptSyllabifier(ScriptTranslator* translator,
                    Corrector* corrector,
                    const string& input,
                    size_t start,
                    bool enable_dynamic_symbols)
      : translator_(translator),
        input_(input),
        start_(start),
        syllabifier_(translator->delimiters(),
                     translator->enable_completion(),
                     translator->strict_spelling()) {
    if (corrector) {
      syllabifier_.EnableCorrection(corrector);
    }
    if (translator->smart_pinyin())
      syllabifier_.PreferFullSpellings();
    if (translator->enable_dynamic_numeric()) {
      syllabifier_.EnableDynamicNumeric();
    }
    if (enable_dynamic_symbols) {
      syllabifier_.EnableDynamicSymbols();
    }
    if (!translator->dynamic_punctuation().empty()) {
      syllabifier_.SetDynamicPunctuation(&translator->dynamic_punctuation());
    }
  }

  virtual Spans Syllabify(const Phrase* phrase);
  size_t BuildSyllableGraph(Prism& prism);
  bool BuildPath(const PinyinPath& path, const Prism& prism) {
    return path.BuildGraph(prism, &syllable_graph_);
  }
  string GetPreeditString(const Phrase& cand) const;
  string GetOriginalSpelling(const Phrase& cand) const;
  bool IsCorrection(const Code& code, size_t code_length) const;

  const SyllableGraph& syllable_graph() const { return syllable_graph_; }

 protected:
  ScriptTranslator* translator_;
  string input_;
  size_t start_;
  Syllabifier syllabifier_;
  SyllableGraph syllable_graph_;
};

class ScriptTranslation : public Translation {
 public:
  ScriptTranslation(ScriptTranslator* translator,
                    Corrector* corrector,
                    Poet* poet,
                    const string& input,
                    size_t start,
                    size_t end_of_input,
                    int max_sentences,
                    double sentence_cutoff_threshold,
                    bool enable_dynamic_symbols)
      : translator_(translator),
        poet_(poet),
        start_(start),
        end_of_input_(end_of_input),
        syllabifier_(
            New<ScriptSyllabifier>(translator, corrector, input, start,
                                   enable_dynamic_symbols)),
        enable_correction_(corrector),
        max_sentences_(max_sentences),
        sentence_cutoff_threshold_(sentence_cutoff_threshold) {
    set_exhausted(true);
  }
  bool Evaluate(Dictionary* dict, UserDictionary* user_dict,
                const PinyinPath* path = nullptr);
  virtual bool Next();
  virtual an<Candidate> Peek();

 protected:
  bool CheckEmpty();
  bool IsNormalSpelling() const;
  bool PrepareCandidate();
  template <class QueryResult>
  void EnrollEntries(map<int, DictEntryList>& entries_by_end_pos,
                     const an<QueryResult>& query_result);
  WordGraph PrepareForMakingSentence(Dictionary* dict,
                                     UserDictionary* user_dict);
  an<Sentence> MakeSentence(Dictionary* dict, UserDictionary* user_dict);
  deque<an<Sentence>> MakeSentences(Dictionary* dict,
                                    UserDictionary* user_dict);

  ScriptTranslator* translator_;
  Poet* poet_;
  size_t start_;
  size_t end_of_input_;
  an<ScriptSyllabifier> syllabifier_;

  an<DictEntryCollector> phrase_;
  an<UserDictEntryCollector> user_phrase_;
  deque<an<Sentence>> sentences_;

  an<Phrase> candidate_ = nullptr;
  size_t candidate_index_ = 0;
  enum CandidateSource {
    kUninitialized,
    kUserPhrase,
    kSysPhrase,
    kSentence,
  };
  CandidateSource candidate_source_ = kUninitialized;

  DictEntryCollector::reverse_iterator phrase_iter_;
  UserDictEntryCollector::reverse_iterator user_phrase_iter_;

  size_t correction_count_ = 0;
  int max_sentences_ = 1;
  double sentence_cutoff_threshold_ = 0.1;

  bool enable_correction_;
};

// ScriptTranslator implementation

ScriptTranslator::ScriptTranslator(const Ticket& ticket)
    : Translator(ticket), Memory(ticket), TranslatorOptions(ticket) {
  if (!engine_)
    return;
  if (Config* config = engine_->schema()->config()) {
    config->GetInt(name_space_ + "/spelling_hints", &spelling_hints_);
    config->GetInt(name_space_ + "/max_word_length", &max_word_length_);
    config->GetInt(name_space_ + "/core_word_length", &core_word_length_);
    config->GetBool(name_space_ + "/always_show_comments",
                    &always_show_comments_);
    config->GetBool(name_space_ + "/enable_correction", &enable_correction_);
    bool hanlin = false;
    if (name_space_ == "translator" && dict_ && dict_->loaded() &&
        config->GetBool("hanlin_correction/enabled", &hanlin) && hanlin) {
      decoder_.reset(new CorrectionDecoder(engine_->context(), config, *dict_->prism()));
      enable_correction_ = false;
    }
    config->GetBool(name_space_ + "/enable_dynamic_numeric",
                    &enable_dynamic_numeric_);
    config->GetBool(name_space_ + "/enable_auto_phrase", &enable_auto_phrase_);
    config->GetBool("speller/enable_dynamic_symbols", &enable_dynamic_symbols_);
    string punctuation;
    if (config->GetString(name_space_ + "/dynamic_punctuation", &punctuation)) {
      dynamic_punctuation_ =
          strings::split(punctuation, " ", strings::SplitBehavior::SkipToken);
    }
    if (!config->GetBool(name_space_ + "/enable_word_completion",
                         &enable_word_completion_)) {
      enable_word_completion_ = enable_completion_;
    }
    config->GetInt(name_space_ + "/max_homophones", &max_homophones_);
    config->GetInt(name_space_ + "/max_corrections", &max_corrections_);
    config->GetInt("hanlin_correction/max_input_length", &max_correction_input_length_);
    max_corrections_ = std::clamp(max_corrections_, 1, 64);
    max_correction_input_length_ = std::clamp(max_correction_input_length_, 16, 256);
    poet_.reset(new Poet(language(), config));
  }
  if (enable_correction_) {
    if (auto* corrector = Corrector::Require("corrector")) {
      corrector_.reset(corrector->Create(ticket));
    }
  }
  if (name_space_ == "translator") {
    candidate_reset_connection_ = engine_->context()->property_update_notifier().connect(
        [this](Context* ctx, const string& name) {
          if (name == "hanlin_reset_candidate") ResetCandidate(ctx);
        });
  }
  if (enable_auto_phrase_ && user_dict_) {
    auto* ctx = engine_->context();
    auto_phrase_update_connection_ = ctx->update_notifier().connect(
        [this](Context* ctx) {
          if (!ctx->input().empty())
            return;
          // Context clears after a commit as well as after cancellation.
          if (!keep_auto_phrase_on_clear_)
            auto_phrase_characters_.clear();
          keep_auto_phrase_on_clear_ = false;
        });
    auto_phrase_key_connection_ = ctx->unhandled_key_notifier().connect(
        [this](Context*, const KeyEvent& key) {
          if (!key.release())
            auto_phrase_characters_.clear();
        });
    auto_phrase_option_connection_ = ctx->option_update_notifier().connect(
        [this](Context*, const string& option) {
          if (option == "ascii_mode" || option == "dumb" ||
              option == "traditionalization")
            auto_phrase_characters_.clear();
        });
  }
}

an<Translation> ScriptTranslator::Query(const string& input,
                                        const Segment& segment) {
  if (!dict_ || !dict_->loaded())
    return nullptr;
  if (!segment.HasAnyTagIn(tags_))
    return nullptr;
  DLOG(INFO) << "input = '" << input << "', [" << segment.start << ", "
             << segment.end << ")";

  FinishSession();

  bool enable_user_dict =
      user_dict_ && user_dict_->loaded() && !IsUserDictDisabledFor(input);

  size_t end_of_input = engine_->context()->input().length();
  // the translator should survive translations it creates
  const bool allow_symbols =
      enable_dynamic_symbols_ && !segment.HasTag("calculator");
  Corrector* correction = corrector_.get();
  if (correction && input.size() > static_cast<size_t>(max_correction_input_length_))
    correction = nullptr;
  auto result = New<ScriptTranslation>(
      this, correction, poet_.get(), input, segment.start, end_of_input,
      max_sentences_, sentence_cutoff_threshold_, allow_symbols);
  if (!result || !result->Evaluate(
                     dict_.get(), enable_user_dict ? user_dict_.get() : NULL)) {
    return nullptr;
  }
  an<Translation> original = New<DistinctTranslation>(result);
  if (contextual_suggestions_)
    original = poet_->ContextualWeighted(original, input, segment.start, this);
  if (!decoder_ || segment.HasTag("calculator") || engine_->context()->get_option("dumb"))
    return original;

  return decoder_->Rank(input, segment.start, original, [&](const PinyinPath& path) -> an<Phrase> {
    auto corrected = New<ScriptTranslation>(
        this, nullptr, poet_.get(), input, segment.start, end_of_input,
        1, sentence_cutoff_threshold_, false);
    if (!corrected->Evaluate(dict_.get(), enable_user_dict ? user_dict_.get() : nullptr, &path))
      return nullptr;
    return As<Phrase>(corrected->Peek());
  });
}

int ScriptTranslator::core_word_length() const {
  if (max_word_length_ <= 0) {
    return core_word_length_;
  }
  return (std::min)(core_word_length_, max_word_length_);
}

static bool exceed_upperlimit(int length, int upper_limit) {
  return upper_limit > 0 && length > upper_limit;
}

bool ScriptTranslator::SaveCommitEntry(CommitEntry& commit_entry) {
  if (exceed_upperlimit(commit_entry.Length(), max_word_length())) {
    UpdateElements(commit_entry);
  } else {
    commit_entry.Save();
  }
  return true;
}

bool ScriptTranslator::ConcatenatePhrases(CommitEntry& commit_entry,
                                          const vector<an<Phrase>>& phrases) {
  const int kCoreWordLength = core_word_length();
  const int n = phrases.size();
  for (int i = 0; i < n; ++i) {
    int cur_len = 0;
    int j = i;
    for (; j < n; ++j) {
      commit_entry.AppendPhrase(phrases.at(j));
      cur_len += phrases.at(j)->code().size();
      if (kCoreWordLength <= 0 || cur_len > kCoreWordLength) {
        break;
      }
      SaveCommitEntry(commit_entry);
    }
    if (kCoreWordLength > 0) {
      if (j == i) {
        SaveCommitEntry(commit_entry);
      }
      commit_entry.Clear();
    }
  }
  SaveCommitEntry(commit_entry);
  commit_entry.Clear();

  return true;
}

bool ScriptTranslator::ProcessSegmentOnCommit(CommitEntry& commit_entry,
                                              const Segment& seg) {
  auto phrase =
      As<Phrase>(Candidate::GetGenuineCandidate(seg.GetSelectedCandidate()));
  bool recognized = Language::intelligible(phrase, this);
  if (recognized) {
    queue_.push_back(phrase);
  }

  if (!recognized || seg.status >= Segment::kConfirmed) {
    ConcatenatePhrases(commit_entry, queue_);
    queue_.clear();
  }

  return true;
}

string ScriptTranslator::FormatPreedit(const string& preedit) {
  string result = preedit;
  preedit_formatter_.Apply(&result);
  return result;
}

string ScriptTranslator::Spell(const Code& code, const SyllableGraph* graph) {
  string result;
  vector<string> syllables;
  if (!dict_ || !dict_->Decode(code, &syllables, graph) || syllables.empty())
    return result;
  result = boost::algorithm::join(syllables, string(1, delimiters_.at(0)));
  comment_formatter_.Apply(&result);
  return result;
}

string ScriptTranslator::GetPrecedingText(size_t start) const {
  if (!contextual_suggestions_) return {};
  auto* context = engine_->context();
  if (start > 0) return context->composition().GetTextBefore(start);
  const auto& history = context->commit_history();
  if (history.empty()) return {};
  const auto& last = history.back();
  if (decoder_ && (last.type == "punct" || last.type == "raw" || last.type == "thru"))
    return {};
  return last.text;
}

bool ScriptTranslator::DiscardSession() {
  if (!Memory::DiscardSession()) return false;
  if (decoder_) decoder_->Undo();
  return true;
}

void ScriptTranslator::ResetCandidate(Context* ctx) {
  const auto word = ctx->get_property("hanlin_reset_candidate");
  const auto selected = ctx->GetSelectedCandidate();
  if (!selected || selected->text() != word) return;
  auto_phrase_characters_.clear();
  if (decoder_) decoder_->ResetPhrase(word);
  const auto phrase = As<Phrase>(Candidate::GetGenuineCandidate(selected));
  // Don't forget the underlying Chinese phrase when removing a derived
  // emoji, an alternative representation or a different translator's item.
  if (!user_dict_ || !Language::intelligible(phrase, this) || phrase->text() != word)
    return;
  FinishSession();
  user_dict_->ResetEntry(phrase->entry());
}

bool ScriptTranslator::WaitingFor(const string& text) const {
  return !waiting_words_.empty() && !text.empty() &&
      text.find_first_of("\t\r\n") == string::npos &&
      waiting_words_.find("\t" + text + "\t") != string::npos;
}

bool ScriptTranslator::LearnEntry(const DictEntry& entry, bool inferred, bool provisional) {
  if (!WaitingFor(entry.text))
    return inferred ? user_dict_->AddEntry(entry, provisional)
                    : user_dict_->UpdateEntry(entry, 1);
  // Memorize also visits subphrases of a longer sentence and the source
  // phrase of a transformed candidate. Only the actual output is explicit.
  if (!inferred && entry.text != engine_->context()->GetCommitText()) return false;
  if (!user_dict_->RelearnEntry(entry, provisional)) return false;
  if (decoder_) decoder_->ResetPhrase(entry.text, provisional ? 2 : 0);
  if (!relearned_words_.empty()) relearned_words_ += '\t';
  relearned_words_ += entry.text;
  return true;
}

void ScriptTranslator::OnCommit(Context* ctx) {
  if (name_space_ == "translator") waiting_words_ = ctx->get_property("hanlin_waiting");
  relearned_words_.clear();
  if (decoder_ && user_dict_ && user_dict_->loaded() && !user_dict_->readonly() &&
      !IsUserDictDisabledFor(ctx->input()))
    decoder_->Commit(ctx);
  Memory::OnCommit(ctx);
  // A directly chosen symbol or a long phrase may have no user dictionary
  // entry. Its visible form can still be selected through another spelling.
  if (!waiting_words_.empty() && relearned_words_.empty() &&
      ctx->composition().size() == 1 &&
      ctx->composition().front().status >= Segment::kSelected) {
    const auto selected = ctx->GetSelectedCandidate();
    if (selected && WaitingFor(selected->text()) && selected->text() == ctx->GetCommitText()) {
      relearned_words_ = selected->text();
      if (decoder_) decoder_->ResetPhrase(relearned_words_);
    }
  }
  if (enable_auto_phrase_ && user_dict_ && user_dict_->loaded() && !user_dict_->readonly()) {
    // Keep inferred entries in the regular commit transaction for undo.
    keep_auto_phrase_on_clear_ = LearnAutoPhrase(ctx);
    if (!keep_auto_phrase_on_clear_)
      auto_phrase_characters_.clear();
  }
  if (!relearned_words_.empty())
    ctx->set_property("hanlin_relearned", relearned_words_);
}

bool ScriptTranslator::LearnAutoPhrase(Context* ctx) {
  const auto& input = ctx->input();
  const auto& composition = ctx->composition();
  if (composition.size() != 1 || ctx->get_option("ascii_mode") ||
      ctx->get_option("dumb") || IsUserDictDisabledFor(input))
    return false;

  const auto& segment = composition.front();
  if (segment.status < Segment::kSelected || segment.start != 0 ||
      segment.end != input.size() || segment.HasTag("calculator"))
    return false;
  const auto candidate = segment.GetSelectedCandidate();
  const auto phrase = As<Phrase>(Candidate::GetGenuineCandidate(candidate));
  if (!Language::intelligible(phrase, this) || phrase->code().size() != 1 ||
      phrase->code().front() < 0 || phrase->type() == "completion" ||
      !IsSingleHanCharacter(phrase->text()) ||
      !IsSingleHanCharacter(candidate->text()))
    return false;

  const auto now = std::chrono::steady_clock::now();
  const auto& history = ctx->commit_history();
  if (!auto_phrase_characters_.empty()) {
    // Direct engine commits (for example a keypad digit) bypass Context::Commit.
    if (now - last_character_commit_time_ > kAutoPhraseInterval ||
        history.size() < 2) {
      auto_phrase_characters_.clear();
    } else {
      const auto& previous = *std::prev(history.end(), 2);
      if (previous.text != last_character_text_ ||
          previous.type != last_character_type_)
        auto_phrase_characters_.clear();
    }
  }
  // A repeated tap or a run of sentence particles must not seed longer
  // inferred words either. An explicit dictionary selection still learns.
  if (decoder_ && !auto_phrase_characters_.empty()) {
    static const set<string> particles = {"吗", "啊", "呀", "吧", "呢", "啦", "嘛", "哦", "哎"};
    const auto& previous = auto_phrase_characters_.back().text;
    if (previous == phrase->text() ||
        (particles.count(previous) && particles.count(phrase->text())))
      auto_phrase_characters_.clear();
  }
  // Only known removals can use the wider dictionary window. Never infer
  // unrelated longer phrases from an ordinary run of character selections.
  size_t window = kMaxAutoPhraseLength;
  if (!waiting_words_.empty() && max_word_length_ > 0)
    window = std::clamp(static_cast<size_t>(max_word_length_), kMaxAutoPhraseLength,
                        kMaxRelearnLength);
  while (auto_phrase_characters_.size() >= window)
    auto_phrase_characters_.erase(auto_phrase_characters_.begin());
  auto_phrase_characters_.push_back({phrase->text(), phrase->code().front()});
  last_character_commit_time_ = now;
  last_character_text_ = candidate->text();
  last_character_type_ = candidate->type();

  DictEntry entry;
  // A new word can start partway through a run of individual selections.
  for (auto it = auto_phrase_characters_.rbegin();
       it != auto_phrase_characters_.rend(); ++it) {
    entry.text.insert(0, it->text);
    entry.code.insert(entry.code.begin(), it->syllable);
    if (entry.code.size() <= 1) continue;
    const bool waiting = WaitingFor(entry.text);
    if (entry.code.size() > kMaxAutoPhraseLength && !waiting) continue;
    if (!decoder_) {
      LearnEntry(entry, true);
      continue;
    }
    const int observations = decoder_->ObservePhrase(entry.text, waiting);
    if (observations >= 2)
      LearnEntry(entry, true, observations == 2);
  }
  return true;
}

bool ScriptTranslator::UpdateElements(const CommitEntry& commit_entry) {
  bool update_elements = false;
  // avoid updating single character entries within a phrase which is
  // composed with single characters only
  if (commit_entry.elements.size() > 1) {
    for (const DictEntry* e : commit_entry.elements) {
      if (e->code.size() > 1) {
        update_elements = true;
        break;
      }
    }
  }
  if (update_elements) {
    for (const DictEntry* e : commit_entry.elements) {
      user_dict_->UpdateEntry(*e, 0);
    }
  }
  return true;
}

bool ScriptTranslator::Memorize(const CommitEntry& commit_entry) {
  UpdateElements(commit_entry);
  if (std::any_of(commit_entry.code.begin(), commit_entry.code.end(),
                  [](SyllableId id) { return id < 0; })) {
    // Store canonical spellings so graph-local syllable IDs never reach the DB.
    DictEntry entry = commit_entry;
    for (const DictEntry* element : commit_entry.elements) {
      if (!element->custom_code.empty()) {
        entry.custom_code += element->custom_code;
        continue;
      }
      vector<string> syllables;
      if (!dict_->Decode(element->code, &syllables))
        return false;
      for (const auto& syllable : syllables) {
        entry.custom_code += syllable;
        entry.custom_code += ' ';
      }
    }
    return LearnEntry(entry, false);
  }
  return LearnEntry(commit_entry, false);
}

// ScriptSyllabifier implementation

Spans ScriptSyllabifier::Syllabify(const Phrase* phrase) {
  Spans result;
  vector<size_t> vertices;
  vertices.push_back(start_);
  SyllabifyTask task{
      phrase->code(), syllable_graph_, phrase->end() - start_,
      [&](SyllabifyTask* task, size_t depth, size_t current_pos,
          size_t next_pos) { vertices.push_back(start_ + next_pos); },
      [&](SyllabifyTask* task, size_t depth) { vertices.pop_back(); }};
  if (syllabify_dfs(&task, 0, phrase->start() - start_)) {
    result.set_vertices(std::move(vertices));
  }
  return result;
}

size_t ScriptSyllabifier::BuildSyllableGraph(Prism& prism) {
  return (size_t)syllabifier_.BuildSyllableGraph(input_, prism,
                                                 &syllable_graph_);
}

bool ScriptSyllabifier::IsCorrection(const Code& code,
                                     size_t code_length) const {
  vector<bool> path_attributes;
  path_attributes.reserve(8);

  SyllabifyTask task{
      code, syllable_graph_, code_length,
      // push
      [&](SyllabifyTask* task, size_t depth, size_t current_pos,
          size_t next_pos) {
        auto id = task->code[depth];

        auto start_iter = syllable_graph_.edges.find(current_pos);
        if (start_iter != syllable_graph_.edges.end()) {
          auto end_iter = start_iter->second.find(next_pos);
          if (end_iter != start_iter->second.end()) {
            auto prop_iter = end_iter->second.find(id);
            if (prop_iter != end_iter->second.end()) {
              path_attributes.push_back(prop_iter->second.is_correction);
              return;
            }
          }
        }
        // edge not found
        path_attributes.push_back(false);
      },
      // pop
      [&](SyllabifyTask* task, size_t depth) { path_attributes.pop_back(); }};

  if (syllabify_dfs(&task, 0, 0)) {
    for (bool is_correction : path_attributes) {
      if (is_correction)
        return true;
    }
  }
  return false;
}

string ScriptSyllabifier::GetPreeditString(const Phrase& cand) const {
  const auto& delimiters = translator_->delimiters();
  std::stack<size_t> lengths;
  string output;
  SyllabifyTask task{cand.matching_code(), syllable_graph_, cand.end() - start_,
                     [&](SyllabifyTask* task, size_t depth, size_t current_pos,
                         size_t next_pos) {
                       size_t len = output.length();
                       if (depth > 0 && len > 0 &&
                           delimiters.find(output[len - 1]) == string::npos) {
                         output += delimiters.at(0);
                       }
                       output +=
                           input_.substr(current_pos, next_pos - current_pos);
                       lengths.push(len);
                     },
                     [&](SyllabifyTask* task, size_t depth) {
                       output.resize(lengths.top());
                       lengths.pop();
                     }};
  if (syllabify_dfs(&task, 0, cand.start() - start_)) {
    return translator_->FormatPreedit(output);
  } else {
    return string();
  }
}

string ScriptSyllabifier::GetOriginalSpelling(const Phrase& cand) const {
  if (translator_ &&
      static_cast<int>(cand.code().size()) <= translator_->spelling_hints()) {
    return translator_->Spell(cand.code(), &syllable_graph_);
  }
  return string();
}

template <class Ptr, class Iter>
static bool has_exact_match_phrase(Ptr ptr, Iter iter, size_t consumed) {
  return ptr && iter->first == consumed && !iter->second.exhausted() &&
         iter->second.Peek()->IsExactMatch();
}

// ScriptTranslation implementation

bool ScriptTranslation::Evaluate(Dictionary* dict, UserDictionary* user_dict,
                                 const PinyinPath* path) {
  if (path && !syllabifier_->BuildPath(*path, *dict->prism())) return false;
  size_t consumed = path ? syllabifier_->syllable_graph().interpreted_length
                         : syllabifier_->BuildSyllableGraph(*dict->prism());
  const auto& syllable_graph = syllabifier_->syllable_graph();
  bool predict_word = !path && translator_->enable_word_completion() &&
                      start_ + consumed == end_of_input_;

  phrase_ =
      dict->Lookup(syllable_graph, 0, &translator_->blacklist(), predict_word);
  if (user_dict) {
    const size_t kUnlimitedDepth = 0;
    const size_t kNumSyllablesToPredictWord = 4;
    user_phrase_ =
        user_dict->Lookup(syllable_graph, 0, kUnlimitedDepth,
                          predict_word ? kNumSyllablesToPredictWord : 0);
  }
  if (!phrase_ && !user_phrase_)
    return false;

  if (phrase_)
    phrase_iter_ = phrase_->rbegin();
  if (user_phrase_)
    user_phrase_iter_ = user_phrase_->rbegin();

  auto is_correction_match = [&](auto& iter_pair, size_t len) {
    if (iter_pair.first != len || iter_pair.second.exhausted())
      return false;
    return syllabifier_->IsCorrection(iter_pair.second.Peek()->code, len);
  };

  bool has_reliable_phrase =
      has_exact_match_phrase(phrase_, phrase_iter_, consumed) &&
      !is_correction_match(*phrase_iter_, consumed);

  bool has_reliable_user_phrase =
      has_exact_match_phrase(user_phrase_, user_phrase_iter_, consumed) &&
      !is_correction_match(*user_phrase_iter_, consumed);

  bool has_at_least_two_syllables = syllable_graph.edges.size() >= 2;
  DLOG(INFO) << "consumed: " << consumed
             << ", has_reliable_phrase: " << has_reliable_phrase
             << ", has_reliable_user_phrase: " << has_reliable_user_phrase
             << ", has_at_least_two_syllables: " << has_at_least_two_syllables;
  // make sentences when there is no exact-matching phrase candidate
  if (has_at_least_two_syllables && !has_reliable_phrase &&
      !has_reliable_user_phrase) {
    if (max_sentences_ > 1)
      sentences_ = MakeSentences(dict, user_dict);
    else if (max_sentences_) {
      auto sentence = MakeSentence(dict, user_dict);
      if (sentence)
        sentences_ = {sentence};
      else
        sentences_.clear();
    }
  }

  return !CheckEmpty();
}

bool ScriptTranslation::Next() {
  do {
    if (exhausted())
      return false;
    if (candidate_source_ == kUninitialized) {
      PrepareCandidate();  // to determine candidate_source_
    }
    switch (candidate_source_) {
      case kUninitialized:
        break;
      case kSentence:
        if (!sentences_.empty())
          sentences_.pop_front();
        break;
      case kUserPhrase: {
        UserDictEntryIterator& uter(user_phrase_iter_->second);
        if (!uter.Next()) {
          ++user_phrase_iter_;
        }
      } break;
      case kSysPhrase: {
        DictEntryIterator& iter(phrase_iter_->second);
        if (!iter.Next()) {
          ++phrase_iter_;
        }
      } break;
    }
    candidate_.reset();
    candidate_source_ = kUninitialized;
    if (enable_correction_) {
      // populate next candidate and skip it if it's a correction beyond max
      // numbers.
      if (!PrepareCandidate()) {
        break;
      }
    }
  } while (enable_correction_ &&
           syllabifier_->IsCorrection(candidate_->code(),
                                      candidate_->end() - start_) &&
           // limit the number of correction candidates
           ++correction_count_ > translator_->max_corrections());
  if (!CheckEmpty()) {
    ++candidate_index_;
    return true;
  }
  return false;
}

an<Candidate> ScriptTranslation::Peek() {
  if (candidate_source_ == kUninitialized && !PrepareCandidate()) {
    return nullptr;
  }
  if (candidate_->preedit().empty()) {
    candidate_->set_preedit(syllabifier_->GetPreeditString(*candidate_));
  }
  if (candidate_->comment().empty()) {
    auto spelling = syllabifier_->GetOriginalSpelling(*candidate_);
    if (!spelling.empty() && (translator_->always_show_comments() ||
                              spelling != candidate_->preedit())) {
      candidate_->set_comment(/*quote_left + */ spelling /* + quote_right*/);
    }
  }
  candidate_->set_syllabifier(syllabifier_);
  return candidate_;
}

static bool always_true() {
  return true;
}

template <typename T>
inline static bool prefer_user_phrase(
    T user_phrase_weight,
    T sys_phrase_weight,
    function<bool()> compare_on_tie = always_true) {
  return user_phrase_weight > sys_phrase_weight ||
         (user_phrase_weight == sys_phrase_weight && compare_on_tie());
}

bool ScriptTranslation::PrepareCandidate() {
iter_incremented:
  if (exhausted()) {
    candidate_source_ = kUninitialized;
    candidate_ = nullptr;
    return false;
  }
  if (!sentences_.empty()) {
    candidate_source_ = kSentence;
    candidate_ = sentences_[0];
    return true;
  }
  const size_t full_code_length = end_of_input_ - start_;
  size_t user_phrase_code_length = 0;
  if (user_phrase_ && user_phrase_iter_ != user_phrase_->rend()) {
    user_phrase_code_length = user_phrase_iter_->first;
  }
  size_t phrase_code_length = 0;
  if (phrase_ && phrase_iter_ != phrase_->rend()) {
    phrase_code_length = phrase_iter_->first;
  }
  if (user_phrase_code_length > 0 &&
      prefer_user_phrase(
          user_phrase_code_length, phrase_code_length,
          // 編碼長度相同時, 用戶詞優先
          [this, full_code_length, phrase_code_length]() {
            UserDictEntryIterator& uter = user_phrase_iter_->second;
            DictEntryIterator& iter = phrase_iter_->second;
            // 但若用戶詞爲糾錯結果, 則免去優先權, 回歸權重比較
            bool user_is_correction = syllabifier_->IsCorrection(
                uter.Peek()->code, phrase_code_length);
            if (user_is_correction) {
              // 因對糾錯候選施加了較大懲罰, 通常結果爲 系統原文 > 用戶糾錯
              // 兩者皆糾錯時, 用戶詞的動態權重有助達成 用戶糾錯 > 系統糾錯
              return uter.Peek()->weight >= iter.Peek()->weight;
            }
            // 長詞聯想之前須至少出一個嚴格匹配的候選
            // 故確定首選之際, 系統嚴格匹配 > 用戶長詞聯想
            const int kNumExactMatchOnTop = 1;
            return candidate_index_ >= kNumExactMatchOnTop ||
                   prefer_user_phrase(
                       has_exact_match_phrase(user_phrase_, user_phrase_iter_,
                                              full_code_length),
                       has_exact_match_phrase(phrase_, phrase_iter_,
                                              full_code_length));
          })) {
    UserDictEntryIterator& uter = user_phrase_iter_->second;
    const auto& entry = uter.Peek();
    DLOG(INFO) << "user phrase '" << entry->text
               << "', code length: " << user_phrase_code_length;
    candidate_source_ = kUserPhrase;
    candidate_ =
        New<Phrase>(translator_->language(),
                    entry->IsPredictiveMatch() ? "completion" : "user_phrase",
                    start_, start_ + user_phrase_code_length, entry);
    candidate_->set_quality(std::exp(entry->weight) +
                            translator_->initial_quality() +
                            (entry->quality_len / full_code_length));
    return true;
  } else if (phrase_code_length > 0) {
    DictEntryIterator& iter = phrase_iter_->second;
    if (iter.exhausted()) {
      ++phrase_iter_;
      goto iter_incremented;
    }
    const auto& entry = iter.Peek();
    DLOG(INFO) << "phrase '" << entry->text
               << "', code length: " << phrase_code_length;
    candidate_source_ = kSysPhrase;
    candidate_ =
        New<Phrase>(translator_->language(),
                    entry->IsPredictiveMatch() ? "completion" : "phrase",
                    start_, start_ + phrase_code_length, entry);
    candidate_->set_quality(std::exp(entry->weight) +
                            translator_->initial_quality() +
                            (entry->quality_len / full_code_length));
    return true;
  } else {
    candidate_source_ = kUninitialized;
    candidate_ = nullptr;
    return false;
  }
}

bool ScriptTranslation::CheckEmpty() {
  set_exhausted((!phrase_ || phrase_iter_ == phrase_->rend()) &&
                (!user_phrase_ || user_phrase_iter_ == user_phrase_->rend()));
  return exhausted();
}

template <class QueryResult>
void ScriptTranslation::EnrollEntries(
    map<int, DictEntryList>& entries_by_end_pos,
    const an<QueryResult>& query_result) {
  if (query_result) {
    for (auto& y : *query_result) {
      DictEntryList& homophones = entries_by_end_pos[y.first];
      while (homophones.size() < translator_->max_homophones() &&
             !y.second.exhausted()) {
        homophones.push_back(y.second.Peek());
        if (!y.second.Next())
          break;
      }
    }
  }
}

WordGraph ScriptTranslation::PrepareForMakingSentence(
    Dictionary* dict,
    UserDictionary* user_dict) {
  const int kMaxSyllablesForUserPhraseQuery = 5;
  const auto& syllable_graph = syllabifier_->syllable_graph();
  WordGraph graph;
  for (const auto& x : syllable_graph.edges) {
    auto& same_start_pos = graph[x.first];
    if (user_dict) {
      EnrollEntries(same_start_pos,
                    user_dict->Lookup(syllable_graph, x.first,
                                      kMaxSyllablesForUserPhraseQuery));
    }
    // merge lookup results
    EnrollEntries(same_start_pos, dict->Lookup(syllable_graph, x.first,
                                               &translator_->blacklist()));
  }
  return graph;
}

deque<an<Sentence>> ScriptTranslation::MakeSentences(
    Dictionary* dict,
    UserDictionary* user_dict) {
  const auto& syllable_graph = syllabifier_->syllable_graph();
  WordGraph graph = PrepareForMakingSentence(dict, user_dict);
  auto sentences =
      poet_->MakeSentences(graph, syllable_graph.interpreted_length,
                           translator_->GetPrecedingText(start_),
                           max_sentences_, sentence_cutoff_threshold_);
  for (auto& sentence : sentences) {
    sentence->Offset(start_);
    sentence->set_syllabifier(syllabifier_);
  }
  return sentences;
}

an<Sentence> ScriptTranslation::MakeSentence(Dictionary* dict,
                                             UserDictionary* user_dict) {
  const auto& syllable_graph = syllabifier_->syllable_graph();
  WordGraph graph = PrepareForMakingSentence(dict, user_dict);
  if (auto sentence =
          poet_->MakeSentence(graph, syllable_graph.interpreted_length,
                              translator_->GetPrecedingText(start_))) {
    sentence->Offset(start_);
    sentence->set_syllabifier(syllabifier_);
    return sentence;
  }
  return nullptr;
}

}  // namespace rime
