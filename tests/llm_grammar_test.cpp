// L18 / Step 5 unit test: GBNF action grammar, json_schema and strict reply
// validation (unknown actions, prose and malformed JSON fall back to "talk").
#include "llm_grammar.h"

#include <cstdio>
#include <string>

int main() {
    std::string report;
    const bool ok = llmgrammar::selfTest(report);
    std::printf("[llm-grammar-unit] %s\n", report.c_str());
    std::printf("[llm-grammar-unit] cases=11 failures=%d -> %s\n", ok ? 0 : 1,
        ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
