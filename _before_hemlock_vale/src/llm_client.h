#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

struct LlmConfig {
    bool enabled = true;
    bool stream = true;
    std::string endpoint = "http://127.0.0.1:1234/v1/chat/completions";
    std::string model = "gemma-3-4b-it";
    float temperature = 0.7f;
    int maxTokens = 160;
    int timeoutMs = 4000;
};

struct LlmResponse {
    bool ok = false;
    bool mock = false;
    // Set by the strict GBNF/json_schema validator (src/llm_grammar.h).
    bool schemaOk = false;
    std::string rejectReason;
    // Server-sent event streaming stats; cancelled replies carry partial text.
    bool streamed = false;
    bool cancelled = false;
    int streamChunks = 0;
    double firstTokenMs = 0.0;
    std::string speech;
    std::string emotion;
    std::string action;
    std::string target;
    std::string rawJson;
    double latencyMs = 0.0;
    std::string error;
};

// Async OpenAI-compatible chat-completions client for a local Gemma server
// (LM Studio / llama.cpp on 127.0.0.1). Requests are queued to a background
// worker thread; on connection failure a deterministic offline mock reply is
// returned so the NPC brain always produces a schema-valid response.
class LlmClient {
public:
    LlmClient();
    ~LlmClient();
    LlmClient(const LlmClient&) = delete;
    LlmClient& operator=(const LlmClient&) = delete;

    void configure(const LlmConfig& cfg);
    const LlmConfig& config() const { return cfg_; }
    bool busy() const { return busy_.load(); }
    void submit(const std::string& systemPrompt, const std::string& userPrompt);
    bool poll(LlmResponse& out);
    // Aborts the in-flight streamed request and drops queued ones; the worker
    // reports a cancelled reply and never falls back to the mock.
    void cancel();
    // Thread-safe snapshot of the text streamed so far for the speech bubble.
    std::string partialReply() const;
    void shutdown();
    uint64_t requestCount() const { return requests_.load(); }
    uint64_t mockCount() const { return mocks_.load(); }
    uint64_t cancelledCount() const { return cancelled_.load(); }

private:
    struct WorkItem {
        std::string systemPrompt;
        std::string userPrompt;
    };
    void workerLoop();
    LlmResponse requestSync(const std::string& systemPrompt, const std::string& userPrompt);
    LlmResponse mockResponse(const std::string& userPrompt) const;

    LlmConfig cfg_;
    std::thread worker_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<WorkItem> queue_;
    std::deque<LlmResponse> results_;
    bool stop_ = false;
    mutable std::mutex cfgMutex_;
    std::atomic<bool> busy_{false};
    std::atomic<uint64_t> requests_{0};
    mutable std::atomic<uint64_t> mocks_{0};
    std::atomic<bool> cancelRequested_{false};
    std::atomic<uint64_t> cancelled_{0};
    mutable std::mutex partialMutex_;
    std::string partial_;
};

// Validates content against the strict steward JSON schema (speech/emotion/
// action/target strings, enum action and emotion, no prose) and fills `out`.
// Non-conforming content falls back to action "talk" with a reject reason.
void parseLlmNpcReply(const std::string& content, LlmResponse& out);
