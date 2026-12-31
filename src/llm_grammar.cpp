#include "llm_grammar.h"

#include <cstdio>
#include <map>
#include <sstream>

namespace llmgrammar {

namespace {

std::string trimText(const std::string& s) {
    size_t a = 0;
    size_t b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n' || s[b - 1] == '\r')) --b;
    return s.substr(a, b - a);
}

std::string quotedLiteral(const std::string& value) {
    return "\"" + value + "\"";
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Parses a JSON string starting at text[i] == '"'; advances i past the closing quote.
bool readJsonString(const std::string& text, size_t& i, std::string& out) {
    if (i >= text.size() || text[i] != '"') return false;
    ++i;
    out.clear();
    while (i < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[i++]);
        if (c == '"') return true;
        if (c < 0x20u) return false;
        if (c != '\\') {
            out += static_cast<char>(c);
            continue;
        }
        if (i >= text.size()) return false;
        const char e = text[i++];
        switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                if (i + 4 > text.size()) return false;
                unsigned code = 0;
                for (int k = 0; k < 4; ++k) {
                    const int h = hexDigit(text[i + static_cast<size_t>(k)]);
                    if (h < 0) return false;
                    code = (code << 4u) | static_cast<unsigned>(h);
                }
                i += 4;
                if (code < 0x80u) {
                    out += static_cast<char>(code);
                } else if (code < 0x800u) {
                    out += static_cast<char>(0xC0u | (code >> 6u));
                    out += static_cast<char>(0x80u | (code & 0x3Fu));
                } else {
                    out += static_cast<char>(0xE0u | (code >> 12u));
                    out += static_cast<char>(0x80u | ((code >> 6u) & 0x3Fu));
                    out += static_cast<char>(0x80u | (code & 0x3Fu));
                }
                break;
            }
            default: return false;
        }
    }
    return false;
}

ActionReply fallbackReply(const std::string& content, const std::string& why) {
    ActionReply out;
    out.schemaOk = false;
    out.rejectReason = why;
    out.action = "talk";
    out.emotion = "calm";
    std::string speech = trimText(content);
    if (!speech.empty() && (speech.front() == '{' || speech.front() == '[' ||
                            speech.front() == '<')) {
        // Never surface raw JSON/HTML fragments in the NPC speech bubble.
        speech.clear();
    }
    if (speech.size() > 160u) speech.resize(160u);
    out.speech = speech.empty() ? "..." : speech;
    return out;
}

} // namespace

const std::vector<std::string>& actions() {
    static const std::vector<std::string> kActions = {
        "move_to", "run_to", "stop", "greet", "talk", "react", "attack", "block",
        "sit", "jump", "shoot", "emote", "duel"};
    return kActions;
}

const std::vector<std::string>& emotions() {
    static const std::vector<std::string> kEmotions = {
        "calm", "warm", "stern", "fierce", "friendly", "neutral", "worried"};
    return kEmotions;
}

bool isAction(const std::string& value) {
    for (const std::string& a : actions()) {
        if (a == value) return true;
    }
    return false;
}

bool isEmotion(const std::string& value) {
    for (const std::string& e : emotions()) {
        if (e == value) return true;
    }
    return false;
}

std::string gbnfGrammar() {
    std::string g = R"(root ::= "{" ws "\"speech\"" ws ":" ws string "," ws "\"emotion\"" ws ":" ws emotion "," ws "\"action\"" ws ":" ws action "," ws "\"target\"" ws ":" ws string ws "}")";
    g += "\n";
    g += "action ::= ";
    for (size_t i = 0; i < actions().size(); ++i) {
        if (i > 0) g += " | ";
        g += quotedLiteral(actions()[i]);
    }
    g += "\n";
    g += "emotion ::= ";
    for (size_t i = 0; i < emotions().size(); ++i) {
        if (i > 0) g += " | ";
        g += quotedLiteral(emotions()[i]);
    }
    g += "\n";
    g += R"(ws ::= [ \t\n]*)";
    g += "\n";
    g += R"(string ::= "\"" char* "\"")";
    g += "\n";
    g += R"(char ::= [^"\\\x7F\x00-\x1F] | "\\" (["\\/bfnrt] | "u" [0-9a-fA-F] [0-9a-fA-F] [0-9a-fA-F] [0-9a-fA-F]))";
    g += "\n";
    return g;
}

std::string jsonSchema() {
    std::string s = R"({"type":"object","additionalProperties":false,"required":["speech","emotion","action","target"],"properties":{"speech":{"type":"string","minLength":1,"maxLength":240},"emotion":{"type":"string","enum":[)";
    for (size_t i = 0; i < emotions().size(); ++i) {
        if (i > 0) s += ",";
        s += "\"" + emotions()[i] + "\"";
    }
    s += R"(]},"action":{"type":"string","enum":[)";
    for (size_t i = 0; i < actions().size(); ++i) {
        if (i > 0) s += ",";
        s += "\"" + actions()[i] + "\"";
    }
    s += R"(]},"target":{"type":"string","maxLength":96}}})";
    return s;
}

ActionReply validateReply(const std::string& content) {
    const std::string text = trimText(content);
    if (text.empty()) return fallbackReply(content, "empty reply");
    if (text.front() != '{' || text.back() != '}') {
        return fallbackReply(content, "reply is not a JSON object");
    }
    std::map<std::string, std::string> fields;
    size_t i = 1;
    auto skipWs = [&]() {
        while (i < text.size() && (text[i] == ' ' || text[i] == '\t' || text[i] == '\n' ||
                                   text[i] == '\r')) {
            ++i;
        }
    };
    skipWs();
    bool first = true;
    while (i < text.size() && text[i] != '}') {
        if (!first) {
            if (text[i] != ',') return fallbackReply(content, "expected comma between fields");
            ++i;
            skipWs();
        }
        first = false;
        std::string key;
        if (!readJsonString(text, i, key) || key.empty()) {
            return fallbackReply(content, "invalid field name");
        }
        skipWs();
        if (i >= text.size() || text[i] != ':') {
            return fallbackReply(content, "missing colon after " + key);
        }
        ++i;
        skipWs();
        std::string value;
        if (!readJsonString(text, i, value)) {
            return fallbackReply(content, "non-string value for " + key);
        }
        if (fields.find(key) != fields.end()) {
            return fallbackReply(content, "duplicate field " + key);
        }
        fields.emplace(key, value);
        skipWs();
    }
    if (i >= text.size() || text[i] != '}') {
        return fallbackReply(content, "unterminated JSON object");
    }
    ++i;
    skipWs();
    if (i != text.size()) {
        return fallbackReply(content, "trailing characters after JSON object");
    }
    for (const auto& kv : fields) {
        if (kv.first != "speech" && kv.first != "emotion" && kv.first != "action" &&
            kv.first != "target") {
            return fallbackReply(content, "unknown field " + kv.first);
        }
    }
    const auto speechIt = fields.find("speech");
    const auto emotionIt = fields.find("emotion");
    const auto actionIt = fields.find("action");
    const auto targetIt = fields.find("target");
    if (speechIt == fields.end() || speechIt->second.empty()) {
        return fallbackReply(content, "missing speech");
    }
    if (emotionIt == fields.end()) return fallbackReply(content, "missing emotion");
    if (actionIt == fields.end()) return fallbackReply(content, "missing action");
    if (!isEmotion(emotionIt->second)) {
        return fallbackReply(content, "emotion not in enum: " + emotionIt->second);
    }
    if (!isAction(actionIt->second)) {
        return fallbackReply(content, "action not in enum: " + actionIt->second);
    }
    const std::string target = targetIt == fields.end() ? std::string() : targetIt->second;
    if (target.size() > 96u) return fallbackReply(content, "target too long");
    ActionReply out;
    out.schemaOk = true;
    out.speech = speechIt->second;
    out.emotion = emotionIt->second;
    out.action = actionIt->second;
    out.target = target;
    return out;
}

bool selfTest(std::string& report) {
    std::ostringstream out;
    bool pass = true;
    auto check = [&](const char* name, bool ok) {
        out << name << "=" << (ok ? 1 : 0) << " ";
        pass = pass && ok;
    };
    const std::string grammar = gbnfGrammar();
    bool allActions = grammar.find("action ::=") != std::string::npos;
    for (const std::string& a : actions()) {
        allActions = allActions && grammar.find(quotedLiteral(a)) != std::string::npos;
    }
    bool allEmotions = grammar.find("emotion ::=") != std::string::npos;
    for (const std::string& e : emotions()) {
        allEmotions = allEmotions && grammar.find(quotedLiteral(e)) != std::string::npos;
    }
    check("grammar", grammar.rfind("root ::=", 0) == 0 &&
        grammar.find("string ::=") != std::string::npos &&
        grammar.find("char ::=") != std::string::npos && allActions && allEmotions);
    const std::string schema = jsonSchema();
    bool schemaOk = schema.find("\"additionalProperties\":false") != std::string::npos &&
        schema.find("\"required\":[\"speech\",\"emotion\",\"action\",\"target\"]") != std::string::npos;
    for (const std::string& a : actions()) {
        schemaOk = schemaOk && schema.find("\"" + a + "\"") != std::string::npos;
    }
    for (const std::string& e : emotions()) {
        schemaOk = schemaOk && schema.find("\"" + e + "\"") != std::string::npos;
    }
    check("schema", schemaOk);
    const ActionReply ok = validateReply(
        "{\"speech\":\"The south wall still holds, my lord.\",\"emotion\":\"calm\","
        "\"action\":\"greet\",\"target\":\"player\"}");
    check("accept", ok.schemaOk && ok.action == "greet" && ok.emotion == "calm" &&
        ok.speech == "The south wall still holds, my lord." && ok.target == "player" &&
        ok.rejectReason.empty());
    const ActionReply reordered = validateReply(
        " { \"target\" : \"player\" , \"action\" : \"move_to\" , \"emotion\" : \"stern\" , "
        "\"speech\" : \"A \\\"warning\\\" \\n heeded.\" } ");
    check("reorder", reordered.schemaOk && reordered.action == "move_to" &&
        reordered.emotion == "stern" && reordered.target == "player" &&
        reordered.speech == "A \"warning\" \n heeded.");
    const ActionReply prose = validateReply("I think the steward should greet the player.");
    check("prose", !prose.schemaOk && prose.action == "talk" && prose.emotion == "calm" &&
        !prose.speech.empty() && !prose.rejectReason.empty());
    const ActionReply badAction = validateReply(
        "{\"speech\":\"Boom\",\"emotion\":\"fierce\",\"action\":\"explode_all\",\"target\":\"keep\"}");
    check("action", !badAction.schemaOk && badAction.action == "talk" &&
        badAction.speech == "..." &&
        badAction.rejectReason.find("action not in enum") != std::string::npos);
    const ActionReply missing = validateReply(
        "{\"speech\":\"Hi\",\"emotion\":\"calm\",\"target\":\"player\"}");
    check("missing", !missing.schemaOk &&
        missing.rejectReason.find("missing action") != std::string::npos);
    const ActionReply badType = validateReply(
        "{\"speech\":\"Hi\",\"emotion\":\"calm\",\"action\":7,\"target\":\"player\"}");
    check("type", !badType.schemaOk && badType.action == "talk" &&
        badType.rejectReason.find("non-string value") != std::string::npos);
    const ActionReply extra = validateReply(
        "{\"speech\":\"Hi\",\"emotion\":\"calm\",\"action\":\"talk\",\"target\":\"player\","
        "\"code\":\"drop table\"}");
    check("extra", !extra.schemaOk &&
        extra.rejectReason.find("unknown field") != std::string::npos);
    const ActionReply badEmotion = validateReply(
        "{\"speech\":\"Hi\",\"emotion\":\"smug\",\"action\":\"talk\",\"target\":\"player\"}");
    check("emotion", !badEmotion.schemaOk &&
        badEmotion.rejectReason.find("emotion not in enum") != std::string::npos);
    const ActionReply trailing = validateReply(
        "{\"speech\":\"Hi\",\"emotion\":\"calm\",\"action\":\"talk\",\"target\":\"player\"} and more");
    check("trailing", !trailing.schemaOk && trailing.action == "talk" &&
        trailing.rejectReason.find("not a JSON object") != std::string::npos);
    out << "-> " << (pass ? "PASS" : "FAIL");
    report = out.str();
    return pass;
}

} // namespace llmgrammar
