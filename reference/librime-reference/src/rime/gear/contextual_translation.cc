#include <algorithm>
#include <iterator>
#include <rime/gear/contextual_translation.h>
#include <rime/gear/grammar.h>
#include <rime/gear/translator_commons.h>

namespace rime {

const int kContextualSearchLimit = 32;

bool ContextualTranslation::Replenish() {
  vector<of<Phrase>> queue;
  size_t end_pos = 0;
  std::string last_type;
  while (!translation_->exhausted() &&
         cache_.size() + queue.size() < kContextualSearchLimit) {
    auto cand = translation_->Peek();
    DLOG(INFO) << cand->text() << " cache/queue: " << cache_.size() << "/"
               << queue.size();
    if (cand->type() == "phrase" || cand->type() == "user_phrase" ||
        cand->type() == "table" || cand->type() == "user_table" ||
        cand->type() == "completion") {
      if (end_pos != cand->end() || last_type != cand->type()) {
        end_pos = cand->end();
        last_type = cand->type();
        AppendToCache(queue);
      }
      queue.push_back(Evaluate(As<Phrase>(cand)));
    } else {
      AppendToCache(queue);
      cache_.push_back(cand);
    }
    if (!translation_->Next()) {
      break;
    }
  }
  AppendToCache(queue);
  if (first_batch_) {
    first_batch_ = false;
    PromoteContextMatch();
  }
  return !cache_.empty();
}

void ContextualTranslation::PromoteContextMatch() {
  // Each source is already ranked. Only the leading user block can hide a
  // stronger dictionary match. Keep all remaining entries in their old order.
  if (!grammar_ || cache_.empty() || cache_.front()->type() != "user_phrase")
    return;
  const auto user = As<Phrase>(cache_.front());
  if (user->start() != 0 || user->end() != input_.size() ||
      user->entry().quality_len != input_.size())
    return;
  auto first_system = std::find_if(cache_.begin(), cache_.end(), [](const auto& cand) {
    return cand->type() != "user_phrase";
  });
  if (first_system == cache_.end() || (*first_system)->type() != "phrase")
    return;
  const auto word = As<Phrase>(*first_system);
  if (word->start() != user->start() || word->end() != user->end() ||
      word->entry().quality_len != user->entry().quality_len ||
      word->code().size() != user->code().size())
    return;

  // Require both a clear combined lead and independent evidence from the
  // preceding text. Frequency alone or an end-of-sentence bonus cannot win.
  constexpr double kMinLogLead = 0.5;
  if (word->weight() <= user->weight() + kMinLogLead)
    return;
  const double match = grammar_->Query(preceding_text_, word->text(), false);
  if (match <= 0)
    return;
  const double previous = grammar_->Query(preceding_text_, user->text(), false);
  if (match > previous + kMinLogLead)
    cache_.splice(cache_.begin(), cache_, first_system);
}

an<Phrase> ContextualTranslation::Evaluate(an<Phrase> phrase) {
  bool is_rear = phrase->end() == input_.length();
  double weight = Grammar::Evaluate(preceding_text_, phrase->text(),
                                    phrase->weight(), is_rear, grammar_);
  phrase->set_weight(weight);
  DLOG(INFO) << "contextual suggestion: " << phrase->text()
             << " weight: " << phrase->weight();
  return phrase;
}

static bool compare_by_weight_desc(const an<Phrase>& a, const an<Phrase>& b) {
  return a->weight() > b->weight();
}

void ContextualTranslation::AppendToCache(vector<of<Phrase>>& queue) {
  if (queue.empty())
    return;
  DLOG(INFO) << "appending to cache " << queue.size() << " candidates.";
  std::sort(queue.begin(), queue.end(), compare_by_weight_desc);
  std::copy(queue.begin(), queue.end(), std::back_inserter(cache_));
  queue.clear();
}

}  // namespace rime
