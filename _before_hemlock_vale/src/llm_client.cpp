#include "llm_client.h"

#include "llm_grammar.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")
#endif

namespace {

std::string jsonEscape(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 16);
    for (char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned char>(c));
                    out += buf;
                } else {
                    out += c;
                }
                break;
        }
    }
    return out;
}

bool extractJsonString(const std::string& text, const std::string& key, std::string& out) {
    const std::string needle = "\"" + key + "\"";
    size_t pos = text.find(needle);
    while (pos != std::string::npos) {
        size_t i = pos + needle.size();
        while (i < text.size() && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' ||
                                   text[i] == '\n')) {
            ++i;
        }
        if (i < text.size() && text[i] == ':') {
            ++i;
            while (i < text.size() && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' ||
                                       text[i] == '\n')) {
                ++i;
            }
            if (i < text.size() && text[i] == '"') {
                ++i;
                std::string value;
                while (i < text.size()) {
                    const char c = text[i++];
                    if (c == '"') break;
                    if (c == '\\' && i < text.size()) {
                        const char e = text[i++];
                        switch (e) {
                            case 'n': value += '\n'; break;
                            case 't': value += '\t'; break;
                            case 'r': value += '\r'; break;
                            case 'u': {
                                if (i + 4 <= text.size()) {
                                    unsigned code = 0;
                                    for (int k = 0; k < 4; ++k) {
                                        const char h = text[i + static_cast<size_t>(k)];
                                        code <<= 4u;
                                        if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
                                        else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(h - 'a' + 10);
                                        else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(h - 'A' + 10);
                                    }
                                    i += 4;
                                    if (code < 0x80u) {
                                        value += static_cast<char>(code);
                                    } else if (code < 0x800u) {
                                        value += static_cast<char>(0xC0u | (code >> 6u));
                                        value += static_cast<char>(0x80u | (code & 0x3Fu));
                                    } else {
                                        value += static_cast<char>(0xE0u | (code >> 12u));
                                        value += static_cast<char>(0x80u | ((code >> 6u) & 0x3Fu));
                                        value += static_cast<char>(0x80u | (code & 0x3Fu));
                                    }
                                }
                                break;
                            }
                            default: value += e; break;
                        }
                    } else {
                        value += c;
                    }
                }
                out = value;
                return true;
            }
        }
        pos = text.find(needle, pos + needle.size());
    }
    return false;
}

} // namespace

void parseLlmNpcReply(const std::string& content, LlmResponse& out) {
    const llmgrammar::ActionReply reply = llmgrammar::validateReply(content);
    out.schemaOk = reply.schemaOk;
    out.rejectReason = reply.rejectReason;
    out.speech = reply.speech;
    out.emotion = reply.emotion;
    out.action = reply.action;
    out.target = reply.target;
}

LlmClient::LlmClient() {
    worker_ = std::thread([this]() { workerLoop(); });
}

LlmClient::~LlmClient() {
    shutdown();
}

void LlmClient::configure(const LlmConfig& cfg) {
    std::lock_guard<std::mutex> lock(cfgMutex_);
    cfg_ = cfg;
}

void LlmClient::submit(const std::string& systemPrompt, const std::string& userPrompt) {
    ++requests_;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.push_back(WorkItem{systemPrompt, userPrompt});
    }
    cv_.notify_one();
}

bool LlmClient::poll(LlmResponse& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (results_.empty()) return false;
    out = results_.front();
    results_.pop_front();
    return true;
}

void LlmClient::cancel() {
    cancelRequested_.store(true);
    std::lock_guard<std::mutex> lock(mutex_);
    queue_.clear();
}

std::string LlmClient::partialReply() const {
    std::lock_guard<std::mutex> lock(partialMutex_);
    return partial_;
}

void LlmClient::shutdown() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void LlmClient::workerLoop() {
    for (;;) {
        WorkItem item;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() { return stop_ || !queue_.empty(); });
            if (stop_ && queue_.empty()) return;
            item = queue_.front();
            queue_.pop_front();
        }
        busy_.store(true);
        cancelRequested_.store(false);
        {
            std::lock_guard<std::mutex> lock(partialMutex_);
            partial_.clear();
        }
        LlmConfig cfgCopy;
        {
            std::lock_guard<std::mutex> lock(cfgMutex_);
            cfgCopy = cfg_;
        }
        LlmResponse result;
        if (!cfgCopy.enabled) {
            result = mockResponse(item.userPrompt);
            result.error = "llm disabled (mock)";
        } else {
            result = requestSync(item.systemPrompt, item.userPrompt);
        }
        busy_.store(false);
        if (result.cancelled) cancelled_.fetch_add(1);
        std::printf("[llm] worker done ok=%d mock=%d cancelled=%d chunks=%d first_ms=%.1f "
                    "latency=%.1f ms action=%s\n",
            result.ok ? 1 : 0, result.mock ? 1 : 0, result.cancelled ? 1 : 0,
            result.streamChunks, result.firstTokenMs, result.latencyMs, result.action.c_str());
        {
            std::lock_guard<std::mutex> lock(mutex_);
            results_.push_back(result);
        }
    }
}

LlmResponse LlmClient::mockResponse(const std::string& userPrompt) const {
    mocks_.fetch_add(1);
    std::string lower = userPrompt;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::string speech = "Welcome to the keep, traveller. The courtyard is quiet tonight.";
    std::string emotion = "calm";
    std::string action = "greet";
    std::string target = "player";
    if (lower.find("lantern") != std::string::npos || lower.find("light") != std::string::npos) {
        speech = "The lanterns still burn by the keep door; the battlements are dark.";
        emotion = "warm";
        action = "talk";
        target = "lantern";
    } else if (lower.find("wall") != std::string::npos || lower.find("build") != std::string::npos) {
        speech = "Mind the mortar; strike the lower course and the upper stones will tumble.";
        emotion = "stern";
        action = "talk";
        target = "wall";
    } else if (lower.find("attack") != std::string::npos || lower.find("break") != std::string::npos) {
        speech = "Aye, the hammer waits. Break the footing and gravity does the rest.";
        emotion = "fierce";
        action = "attack";
        target = "keep";
    } else if (lower.find("hello") != std::string::npos || lower.find("hi") != std::string::npos ||
               lower.find("greet") != std::string::npos) {
        speech = "Hail! I am the keep steward. Ask about the lanterns or the walls.";
        emotion = "friendly";
        action = "greet";
        target = "player";
    }
    LlmResponse out;
    out.ok = true;
    out.mock = true;
    out.rawJson = "{\"speech\":\"" + jsonEscape(speech) + "\",\"emotion\":\"" + emotion +
        "\",\"action\":\"" + action + "\",\"target\":\"" + target + "\"}";
    parseLlmNpcReply(out.rawJson, out);
    out.latencyMs = 0.0;
    return out;
}

LlmResponse LlmClient::requestSync(const std::string& systemPrompt,
                                   const std::string& userPrompt) {
    LlmConfig cfg;
    {
        std::lock_guard<std::mutex> lock(cfgMutex_);
        cfg = cfg_;
    }
    const auto start = std::chrono::steady_clock::now();
    auto elapsedMs = [&]() {
        return std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
    };
    auto finishMock = [&](const std::string& why) -> LlmResponse {
        LlmResponse out = mockResponse(userPrompt);
        out.error = why;
        out.latencyMs = elapsedMs();
        return out;
    };
#ifndef _WIN32
    return finishMock("WinHTTP unavailable on this platform");
#else
    const std::string grammar = llmgrammar::gbnfGrammar();
    const std::string schema = llmgrammar::jsonSchema();
    std::string body = "{\"model\":\"" + jsonEscape(cfg.model) +
        "\",\"temperature\":" + std::to_string(cfg.temperature) +
        ",\"max_tokens\":" + std::to_string(std::max(16, cfg.maxTokens)) +
        ",\"grammar\":\"" + jsonEscape(grammar) + "\"" +
        ",\"response_format\":{\"type\":\"json_schema\",\"json_schema\":{\"name\":\"steward_action\",\"strict\":true,\"schema\":" +
        schema + "}}" +
        (cfg.stream ? std::string(",\"stream\":true") : std::string()) +
        ",\"messages\":[{\"role\":\"system\",\"content\":\"" + jsonEscape(systemPrompt) +
        "\"},{\"role\":\"user\",\"content\":\"" + jsonEscape(userPrompt) + "\"}]}";

    auto widen = [](const std::string& s) -> std::wstring {
        if (s.empty()) return std::wstring();
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
            nullptr, 0);
        std::wstring w(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
        return w;
    };

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    wchar_t pathPart[1024]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 255;
    uc.lpszUrlPath = pathPart;
    uc.dwUrlPathLength = 1023;
    const std::wstring wurl = widen(cfg.endpoint);
    if (wurl.empty() || !WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) {
        return finishMock("invalid endpoint URL");
    }
    std::wstring wpath(pathPart);
    // Preserve any query string that WinHttpCrackUrl leaves in lpszExtraInfo.
    const std::string endpointStr = cfg.endpoint;
    const size_t schemePos = endpointStr.find("://");
    const size_t pathStart = (schemePos == std::string::npos)
        ? std::string::npos : endpointStr.find('/', schemePos + 3);
    if (pathStart != std::string::npos) {
        wpath = widen(endpointStr.substr(pathStart));
    }
    const bool useTls = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    const int timeout = std::clamp(cfg.timeoutMs, 250, 60000);

    HINTERNET session = WinHttpOpen(L"vk_triangle-llm/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == nullptr) return finishMock("WinHttpOpen failed");
    WinHttpSetTimeouts(session, timeout, timeout, timeout, timeout);
    HINTERNET connect = WinHttpConnect(session, uc.lpszHostName, uc.nPort, 0);
    if (connect == nullptr) {
        WinHttpCloseHandle(session);
        return finishMock("WinHttpConnect failed");
    }
    HINTERNET request = WinHttpOpenRequest(connect, L"POST", wpath.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, useTls ? WINHTTP_FLAG_SECURE : 0);
    if (request == nullptr) {
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        return finishMock("WinHttpOpenRequest failed");
    }
    const wchar_t* headers = L"Content-Type: application/json\r\n"
        L"Accept: text/event-stream, application/json\r\n";
    BOOL ok = WinHttpSendRequest(request, headers, static_cast<DWORD>(-1L),
        const_cast<char*>(body.data()), static_cast<DWORD>(body.size()),
        static_cast<DWORD>(body.size()), 0);
    if (ok) ok = WinHttpReceiveResponse(request, nullptr);
    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    if (ok) {
        ok = WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
    }
    bool sse = false;
    if (ok) {
        wchar_t ctBuf[128]{};
        DWORD ctSize = sizeof(ctBuf);
        if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX,
                ctBuf, &ctSize, WINHTTP_NO_HEADER_INDEX)) {
            const std::wstring wct(ctBuf);
            const std::string ct(wct.begin(), wct.end());
            sse = ct.find("text/event-stream") != std::string::npos;
        }
    }
    std::string responseBody;
    std::string streamContent;
    std::string sseBuffer;
    int streamChunks = 0;
    double firstTokenMs = 0.0;
    bool streamDone = false;
    bool cancelled = false;
    auto processSseEvents = [&]() {
        for (;;) {
            size_t sep = sseBuffer.find("\n\n");
            size_t sepLen = 2;
            if (sep == std::string::npos) {
                sep = sseBuffer.find("\r\n\r\n");
                sepLen = 4;
            }
            if (sep == std::string::npos) break;
            const std::string event = sseBuffer.substr(0, sep);
            sseBuffer.erase(0, sep + sepLen);
            size_t pos = 0;
            while (pos <= event.size()) {
                size_t nl = event.find('\n', pos);
                std::string line = event.substr(pos,
                    nl == std::string::npos ? std::string::npos : nl - pos);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                pos = nl == std::string::npos ? event.size() + 1 : nl + 1;
                if (line.rfind("data:", 0) != 0) continue;
                std::string payload = line.substr(5);
                while (!payload.empty() && payload.front() == ' ') payload.erase(payload.begin());
                if (payload == "[DONE]") {
                    streamDone = true;
                    continue;
                }
                std::string piece;
                if (extractJsonString(payload, "content", piece) && !piece.empty()) {
                    if (streamChunks == 0) firstTokenMs = elapsedMs();
                    ++streamChunks;
                    streamContent += piece;
                    std::lock_guard<std::mutex> lock(partialMutex_);
                    partial_ = streamContent;
                }
            }
            if (streamDone) break;
        }
    };
    if (ok) {
        DWORD available = 0;
        while (!streamDone && !cancelled) {
            if (cancelRequested_.load()) {
                cancelled = true;
                break;
            }
            if (!WinHttpQueryDataAvailable(request, &available) || available == 0) break;
            std::vector<char> chunk(available);
            DWORD read = 0;
            if (!WinHttpReadData(request, chunk.data(), available, &read) || read == 0) break;
            if (sse) {
                sseBuffer.append(chunk.data(), read);
                processSseEvents();
            } else {
                responseBody.append(chunk.data(), read);
            }
            if (responseBody.size() + sseBuffer.size() + streamContent.size() >
                4u * 1024u * 1024u) {
                break;
            }
        }
        if (sse && !streamDone && !cancelled) {
            sseBuffer += "\n\n";
            processSseEvents();
        }
    }
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    if (cancelled) {
        LlmResponse out;
        out.ok = false;
        out.cancelled = true;
        out.streamed = sse;
        out.streamChunks = streamChunks;
        out.firstTokenMs = firstTokenMs;
        out.speech = streamContent;
        out.emotion = "calm";
        out.action = "talk";
        out.latencyMs = elapsedMs();
        return out;
    }
    if (sse) {
        if (!ok || status != 200 || (!streamDone && streamContent.empty())) {
            char why[96];
            std::snprintf(why, sizeof(why), "stream unavailable (status=%lu)",
                static_cast<unsigned long>(status));
            return finishMock(why);
        }
        LlmResponse out;
        out.ok = true;
        out.mock = false;
        out.streamed = true;
        out.streamChunks = streamChunks;
        out.firstTokenMs = firstTokenMs;
        parseLlmNpcReply(streamContent, out);
        out.rawJson = streamContent.size() > 4096u ? streamContent.substr(0, 4096u) : streamContent;
        out.latencyMs = elapsedMs();
        return out;
    }
    if (!ok || status != 200 || responseBody.empty()) {
        char why[96];
        std::snprintf(why, sizeof(why), "server unavailable (status=%lu)", static_cast<unsigned long>(status));
        return finishMock(why);
    }
    std::string content;
    if (!extractJsonString(responseBody, "content", content)) {
        return finishMock("response missing message content");
    }
    LlmResponse out;
    out.ok = true;
    out.mock = false;
    parseLlmNpcReply(content, out);
    out.rawJson = responseBody.size() > 4096u ? responseBody.substr(0, 4096u) : responseBody;
    out.latencyMs = elapsedMs();
    return out;
#endif
}
