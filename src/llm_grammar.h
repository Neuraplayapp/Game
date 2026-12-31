// L18 / Step 5: GBNF grammar-constrained steward action JSON. Single source for
// the allowed action and emotion sets shared by the llama.cpp GBNF grammar,
// the OpenAI json_schema response_format and the strict reply validator.
#pragma once

#include <string>
#include <vector>

namespace llmgrammar {

const std::vector<std::string>& actions();
const std::vector<std::string>& emotions();
bool isAction(const std::string& value);
bool isEmotion(const std::string& value);

// llama.cpp GBNF root grammar constraining the reply to the steward object.
std::string gbnfGrammar();
// OpenAI-compatible response_format json_schema for the same object.
std::string jsonSchema();

struct ActionReply {
    bool schemaOk = false;
    std::string speech;
    std::string emotion;
    std::string action;
    std::string target;
    std::string rejectReason;
};

// Strict validator for the model reply content. Anything that is not a single
// JSON object with string fields speech/emotion/action/target, an enum emotion
// and an enum action is rejected with a reason and replaced by the safe
// fallback action "talk".
ActionReply validateReply(const std::string& content);

bool selfTest(std::string& report);

} // namespace llmgrammar
