// Distributed under the BSD License
#ifndef RIME_CORRECTION_DECODER_H_
#define RIME_CORRECTION_DECODER_H_

#include <rime/common.h>
#include <rime/dict/corrector.h>
#include <rime/translation.h>

namespace rime {

class Config;
class Context;
class CorrectionStore;
class Phrase;
struct SyllableGraph;

struct PinyinStep {
  string spelling;
  size_t end;
};

struct PinyinPath {
  vector<PinyinStep> steps;
  vector<string> edits;
  double cost = 0;
  size_t operations = 0;
  bool BuildGraph(const Prism& prism, SyllableGraph* graph) const;
};

// One decoder per composing session. Only aggregate feedback is shared.
class CorrectionDecoder {
 public:
  CorrectionDecoder(Context* context, Config* config, const Prism& prism);
  ~CorrectionDecoder();
  using Decode = function<an<Phrase>(const PinyinPath&)>;
  an<Translation> Rank(const string& input, size_t start,
                       an<Translation> original, const Decode& decode);
  void Commit(Context* context);
  int ObservePhrase(const string& text, bool relearning);
  void ResetPhrase(const string& text, int observations = 0);
  void Undo();

 private:
  struct Variant {
    string spelling;
    double cost;
    unsigned mask;
    int count;
  };
  struct Suggestion {
    an<Phrase> candidate;
    PinyinPath path;
    double score;
  };
  vector<Variant> Variants(const string& raw);
  bool Canonical(const string& code);
  bool Unfinished(const string& tail);
  vector<PinyinPath> Search(const string& input);
  void Feedback(const PinyinPath& path, bool accepted, int amount);
  void Control(const string& action);
  double ContextScore(const string& text);
  an<Translation> Personalize(an<Translation> original, size_t end);
  void Observe(const string& key, int amount);
  void Reset();

  Context* context_;
  EditDistanceCorrector index_;
  an<CorrectionStore> store_;
  bool ready_ = false;
  int length_limit_ = 96;
  int operation_limit_ = 12;
  string raw_;
  string ignored_;
  string previous_, earlier_;
  hash_set<string> prefixes_;
  hash_map<string, vector<Variant>> cache_;
  deque<string> cache_order_;
  vector<Suggestion> offers_;
  vector<pair<string, int>> transaction_;
  string old_previous_, old_earlier_;
  boost::signals2::scoped_connection action_, clear_, boundary_, abort_, option_;
};

}  // namespace rime
#endif
