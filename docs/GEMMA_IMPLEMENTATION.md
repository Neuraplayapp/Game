# Gemma NPC implementation (L18 / Step 5)

Status: **prototype, external local server only** (2026-12-31).
This document describes what the Gemma/L18 code in this repository actually
does today, file by file, with the wire contract, the validation rules, the
two call sites, the tests and the open gaps. Defect **D2** in `DEFECTS.md`
("must be a baked-in Gemma model, no server fallback") is still **OPEN**:
the engine does not embed llama.cpp or ship GGUF weights. It talks to a
local OpenAI-compatible server (LM Studio, llama-server, Ollama) and falls
back to a deterministic mock when no server answers.

Related tracker rows: `BACKLOG_STATUS.md` L18 / P5-8, `DEFECTS.md` D2,
`DIAGNOSIS.md` section 4 (baked-in Gemma estimate), `MASTER_PRODUCTION_PLAN.md`
section 8 (Step 5 plan).

---

## 1. What exists and what does not

| Capability | State | Where |
| --- | --- | --- |
| Async OpenAI-compatible chat-completions client (WinHTTP) | Implemented | `src/llm_client.h/.cpp` |
| Background worker thread, queue, non-blocking `poll` | Implemented | `src/llm_client.cpp` |
| Server discovery on LM Studio / llama-server / Ollama ports | Implemented | `findServer()` |
| Model auto-pick (Gemma 4 > Gemma > any) | Implemented | `chooseLlmModel()` |
| Strict JSON reply contract (speech/emotion/action/target) | Implemented | `src/llm_grammar.h/.cpp` |
| OpenAI `response_format` json_schema, strict | Sent on every request | `requestSync()` |
| llama.cpp GBNF grammar generator | Generated and unit-tested, **not sent** | `gbnfGrammar()` |
| Strict reply validator with safe fallback to `talk` | Implemented | `validateReply()` |
| SSE token streaming with partial snapshots | Implemented | `requestSync()` + `partialReply()` |
| In-flight cancel (drops queue, no mock fallback) | Implemented | `cancel()` |
| Deterministic offline mock replies | Implemented | `mockResponse()` |
| Steward debug panel, speech bubble, action dispatch | Implemented | `src/main.cpp` |
| Townspeople dialogue (T key), per-person memory | Implemented | `src/people_life.inl` |
| Embedded llama.cpp + baked GGUF weights | **Not implemented** | D2 |
| /v1/models discovery of GGUF files on disk | **Not implemented** | planned in `DIAGNOSIS.md` |
| TTS / spatial voice | **Not implemented** | L18 open |
| Dialogue camera / DoF mode | **Not implemented** | L18 open |

---

## 2. Architecture

```mermaid
sequenceDiagram
    participant UI as Steward panel or town talk
    participant App as App main loop
    participant Client as LlmClient worker thread
    participant Srv as Local Gemma server
    UI->>App: submitLlmPrompt or askPerson builds system prompt and memory
    App->>Client: submit(system, user)
    Client->>Client: queue push and notify
    Client->>Srv: POST /v1/chat/completions with strict json_schema
    Srv-->>Client: SSE data delta chunks then DONE
    Client-->>Client: append content, publish partialReply snapshot
    App->>Client: partialReply while busy, bubble shows speech so far
    App->>Client: poll result
    Client->>App: LlmResponse with validated fields
    App->>App: executeLlmAction or answerFromModel
```

One `LlmClient` instance lives on `App` (`llmClient_`). All I/O happens on its
single worker thread; the render/physics loops only enqueue, poll and read the
partial-reply snapshot.

---

## 3. Files

| File | Role |
| --- | --- |
| `src/llm_client.h` | `LlmConfig`, `LlmResponse`, `LlmClient`, `parseLlmNpcReply`, `chooseLlmModel` |
| `src/llm_client.cpp` | WinHTTP POST/GET, SSE parsing, discovery, model pick, mock, worker loop |
| `src/llm_grammar.h` | Action/emotion lists, `gbnfGrammar`, `jsonSchema`, `validateReply`, `selfTest` |
| `src/llm_grammar.cpp` | Single-sourced enum lists, GBNF text, JSON schema text, strict parser |
| `src/main.cpp` | `submitLlmPrompt`, `llmBubbleText`, `executeLlmAction`, panel UI, poll loop, `--lighting llm*` keys |
| `src/people_life.inl` | `askPerson`, `plainAnswer`, `answerFromModel`, per-person `talkMemory_` |
| `src/meshlet.h` | Default `llm*` settings fields on the render settings struct |
| `CMakeLists.txt` | `llm_grammar_test` target; `llm_client.cpp` in the engine target |
| `tests/llm_grammar_test.cpp` | Standalone unit test of grammar/schema/validator (11 cases) |
| `tools/llm_mock_server.py` | Stdlib OpenAI-compatible mock server with SSE streaming and request logging |
| `tools/test_llm_http_integration.py` | End-to-end Release integration test against the mock server |

---

## 4. Configuration

Defaults live on the render settings struct in `src/meshlet.h` and are mirrored
in `LlmConfig` in `src/llm_client.h`.

| Setting key | Field | Default | Notes |
| --- | --- | --- | --- |
| `llmEnabled` | `llmEnabled` | `true` | `false` returns the mock with note `llm disabled (mock)` |
| `llmEndpoint` | `llmEndpoint` | `http://127.0.0.1:1234/v1/chat/completions` | LM Studio default |
| `llmModel` | `llmModel` | `auto` | First Gemma the server offers, Gemma 4 preferred |
| `llmTemperature` | `llmTemperature` | `0.7` | sent as `temperature` |
| `llmMaxTokens` | `llmMaxTokens` | `160` | clamped to at least 16 in the body |
| `llmTimeoutMs` | `llmTimeoutMs` | `30000` | clamped 250..60000; connect/send/receive timeouts 1500/1500/timeout |
| `llmPrompt` | `llmPrompt` | empty | One-shot prompt submitted automatically after 2 presented frames |
| `llmCancelAfterMs` | global `gLlmCancelAfterMs` | `0` | Test hook, cancels the in-flight stream after N ms |

They are settable from the command line as lighting keys, for example
`--lighting llmEnabled=true --lighting llmEndpoint=http://127.0.0.1:PORT/v1/chat/completions --lighting llmPrompt="..."`.
The same values are edited in the NPC AI panel (endpoint, model, temperature,
max tokens, timeout, Clear Memory, Send, Cancel).

---

## 5. HTTP wire contract

### 5.1 Request

`POST` to the configured chat-completions endpoint. Headers:

| Header | Value |
| --- | --- |
| `Content-Type` | `application/json` |
| `Accept` | `text/event-stream, application/json` |

Body fields (built as escaped text in `requestSync`):

| Field | Value |
| --- | --- |
| `model` | discovered model id, or the configured name |
| `temperature` | configured temperature |
| `max_tokens` | `max(16, llmMaxTokens)` |
| `chat_template_kwargs.enable_thinking` | `false` (keeps Gemma from emitting a reasoning block) |
| `response_format` | `{type: json_schema, json_schema: {name: steward_action, strict: true, schema: <jsonSchema()>}}` |
| `stream` | `true` when `LlmConfig::stream` is on (default on) |
| `messages` | `[system, user]`, single-shot, no server-side history |

Only the JSON schema is sent. The GBNF grammar text is built and tested in
`llm_grammar.cpp`, but the request comment records that llama-server refuses a
request that carries both a grammar and a response_format, so the schema is
the one on the wire. The mock server and the integration test assert
`schema=1` and `grammar_len=0`.

### 5.2 Response handling

* Non-SSE `application/json`: the first `"content"` string in the body is
  extracted with a small substring scanner (`extractJsonString`) and passed to
  the validator. Missing content returns the mock with
  `response missing message content`.
* SSE `text/event-stream`: events are split on blank lines (`\n\n` or
  `\r\n\r\n`); each `data:` line is trimmed; `[DONE]` ends the stream; a
  non-empty `content` field in any other payload counts as a stream chunk and
  is appended to the accumulated content.
* Status other than 200, empty body or an unusable stream returns the mock
  with `server unavailable (status=N)` or `stream unavailable (status=N)` and
  clears the discovery cache so the next request probes again.
* Total buffered bytes (body + SSE buffer + streamed content) are capped at
  4 MiB.

---

## 6. Server discovery and model selection

`findServer()` runs on every real request before sending:

1. If the cache key `endpoint|model` is unchanged from the last successful
   lookup, the cached endpoint/model are reused.
2. Candidate bases: the configured endpoint truncated at `/v1/`, and, when the
   endpoint points at `127.0.0.1` or `localhost`, the bases
   `http://127.0.0.1:1234`, `:8080` (llama-server), `:11434` (Ollama).
   Note port 8080 is hard-coded on `127.0.0.1` even if the configured host is
   `localhost` or a LAN address.
3. Each base is probed with `GET <base>/v1/models` (500/500/1500/1500 ms
   timeouts, 1 MiB read cap). The first base answering 200 wins; the endpoint
   becomes `<base>/v1/chat/completions` and the model is chosen by
   `chooseLlmModel`.
4. A custom endpoint that is not the default and does not answer the probe is
   still asked with the configured (or default) model name.
5. When nothing answers, the request falls back to the mock with
   `no local model server found (ports 1234, 8080, 11434)`.

`chooseLlmModel()` scans `"id"` strings in the models JSON and scores them on
an alphanumeric-lowercased copy:

| Condition | Score |
| --- | --- |
| exact match with the configured name | 100 |
| contains `embed`, `assistant` or `mmproj` | 0 (never chosen) |
| contains `gemma4` (also matches `gemma-4`, `Gemma_4`) | 50 |
| contains `gemma` | 30 |
| anything else | 10 |

When no id scores, the result is `gemma-4-e4b-it` if the setting is `auto`,
otherwise the configured name.

---

## 7. Reply contract

### 7.1 Actions and emotions

Single source: `llmgrammar::actions()` and `llmgrammar::emotions()` in
`src/llm_grammar.cpp`.

* Actions (13): `move_to`, `run_to`, `stop`, `greet`, `talk`, `react`,
  `attack`, `block`, `sit`, `jump`, `shoot`, `emote`, `duel`.
* Emotions (7): `calm`, `warm`, `stern`, `fierce`, `friendly`, `neutral`,
  `worried`.

### 7.2 Generated grammar and schema

`gbnfGrammar()` builds a llama.cpp GBNF root with `speech`/`emotion`/`action`/
`target` in fixed order, an `action` and `emotion` alternation over the lists
above, JSON string rules with escapes and `\uXXXX`, and `ws ::= [ \t\n]*`.

`jsonSchema()` builds the OpenAI schema: object, `additionalProperties:false`,
required `speech`, `emotion`, `action`, `target`; `speech` string 1..240;
`emotion` and `action` enums; `target` string up to 96.

### 7.3 Strict validator

`validateReply(content)` accepts only one JSON object with trimmed edges,
string values, the four known keys, no duplicates, no unknown keys, no
trailing characters, an enum emotion and an enum action. `target` may be
missing (empty) but not longer than 96.

On any failure the reply is replaced by the safe fallback: `schemaOk=false`,
`action="talk"`, `emotion="calm"`, `speech` is the trimmed raw content limited
to 160 characters (cleared to `"..."` if it starts with `{`, `[` or `<` so raw
JSON/HTML never reaches a speech bubble), and `rejectReason` names the failure
(for example `action not in enum: explode_all`, `prose is not a JSON object`,
`non-string value for action`, `unknown field code`, `duplicate field speech`,
`trailing characters after JSON object`).

`parseLlmNpcReply()` in `src/llm_client.cpp` is the thin bridge that copies
these fields into `LlmResponse` (`schemaOk`, `rejectReason`, `speech`,
`emotion`, `action`, `target`). `llmgrammar::selfTest()` covers 11 cases:
grammar, schema, accept, reorder, prose, action, missing, type, extra,
emotion, trailing.

---

## 8. Streaming and cancel

While the worker reads the response in chunks:

* The request loops on `WinHttpQueryDataAvailable` / `WinHttpReadData`.
* On SSE content type, chunks are appended to an SSE buffer and complete
  events are parsed immediately, so `partial_` (guarded by `partialMutex_`) is
  updated as tokens arrive.
* `firstTokenMs` is the elapsed time at the first non-empty content piece;
  `streamChunks` counts content pieces.
* `LlmClient::partialReply()` is a thread-safe snapshot used to type the
  speech bubble before the reply finishes.
* If the socket closes before `[DONE]` but content already arrived, the partial
  content is still validated and returned with `streamed=true`.
* `cancel()` sets an atomic flag and clears the queued work. The read loop
  checks the flag between chunk reads, closes the handles and returns a
  response with `ok=false`, `cancelled=true`, the partial text in `speech`,
  and never calls the mock. The worker increments `cancelled_` and logs the
  cancelled completion. Queued items are dropped, not deferred.
* Cancel granularity is one socket read; while the local server is loading the
  model and has sent nothing, the cancel takes effect when the next read or
  the timeout completes.

---

## 9. Threading and lifecycle

| Member | Purpose |
| --- | --- |
| `worker_` | single thread running `workerLoop` |
| `queue_` / `results_` | work items in, responses out, guarded by `mutex_` |
| `cv_` | wakes the worker on `submit` and `shutdown` |
| `cfgMutex_` | copies `LlmConfig` for `configure()` and per-request snapshots |
| `busy_` | true while a request is in flight |
| `requests_`, `mocks_`, `cancelled_` | counters (`requestCount`, `mockCount`, `cancelledCount`) |
| `partial_` / `partialMutex_` | latest streamed text |
| `foundFor_`, `foundEndpoint_`, `foundModel_` | discovery cache |

`shutdown()` (also called by the destructor) sets `stop_`, notifies, and joins
the worker; the worker drains the queue before exiting. `poll()` returns false
when no result is queued. Each finished item logs one
`[llm] worker done ...` line.

---

## 10. Offline mock

`mockResponse()` is deterministic and keyword-based on the lowercased user
prompt:

| Prompt contains | Speech | Emotion | Action | Target |
| --- | --- | --- | --- | --- |
| `lantern` or `light` | lanterns still burn by the keep door | warm | talk | lantern |
| `wall` or `build` | strike the lower course, upper stones tumble | stern | talk | wall |
| `attack` or `break` | the hammer waits, break the footing | fierce | attack | keep |
| `hello`, `hi` or `greet` | Hail, I am the keep steward | friendly | greet | player |
| anything else | Welcome to the keep, traveller | calm | greet | player |

The mock reply is built as a JSON object string and passed through
`parseLlmNpcReply`, so it is always schema-valid. It is used when: LLM is
disabled, the build is not Windows (WinHTTP unavailable), no server is found,
the URL is invalid, any WinHTTP call fails, the status is not 200, the body is
empty or lacks content, or an SSE stream produced nothing. `mockCount()`
increments each time. The logged reply line labels `mock` versus `gemma`, and
the panel shows `mock fallback` with the note, but the UI still renders the
mock speech as if it were an answer (this is the behaviour D2 objects to).

---

## 11. Integration points

### 11.1 Steward panel and one-shot prompt (`src/main.cpp`)

* `submitLlmPrompt(text)` configures the client from the render settings,
  reads `meshlet_.npcPosition()`, and builds a system prompt containing the
  persona sentence, the allowed action and emotion lists, the last 8 turns of
  `llmMemory_`, and a scene context snapshot dumped into a 320-character
  buffer: terrain preset, player tool, break tool, structure body count,
  active chunk count, NPC active flag, NPC position, NPC path waypoint count.
* It submits, records `llmSubmitAt_`, appends `Player: ...` to `llmMemory_`
  (capped at 8) and logs `[llm] request -> endpoint model=... prompt="..."`.
* Every frame the main loop calls `llmClient_.poll(resp)` in a loop:
  * `cancelled` replies are logged (`[llm] reply cancelled after ...`,
    `partial=...`), stored with `ok=false`, the bubble timer is cleared, and
    `executeLlmAction` is skipped.
  * Other replies are logged (`[llm] reply (gemma|mock, N ms, ok|err): ...`
    with `schema`, `stream`, `chunks`, `first_ms`, optional `note=` and
    `reject=`). `answerFromModel(resp)` gets first refusal (townspeople talk);
    otherwise the bubble timer is set to 10 s, the steward speech is appended
    to `llmMemory_` as `Steward: ...`, and `executeLlmAction(resp)` runs.
* `llmBubbleText()` reads the partial JSON so far and extracts the string value
  of the `speech` field (unescaping `\n`, `\t`, others) for the world-space
  bubble; when idle it returns the last completed speech.
* `gLlmCancelAfterMs` (set by `llmCancelAfterMs=...`) triggers a one-time
  `cancel()` once the elapsed time since submit passes the threshold and logs
  `[llm] cancel requested after N ms (busy=1)`.
* `llmPrompt` triggers exactly one automatic `submitLlmPrompt` after two
  presented frames (used by headless captures and the integration test).
* If `llmEnabled` is false the worker still replies with the mock.

**Panel UI** (drawn when not in a town talk): endpoint/model text buffers that
write back to the settings on edit, LLM Enabled checkbox, temperature slider
0..1.5, max tokens slider 32..512, timeout slider 500..15000, memory turn
count and Clear Memory, Cancel while busy, a Say input with Send, and the last
reply: source label (gemma / mock fallback), speech, emotion, action, target,
latency in ms, optional note, and the raw JSON preview. `T` toggles the
steward chat panel when the town talk is not active; `LlmSend` and
`LlmClearMemory` are editor command ids.

### 11.2 Townspeople dialogue (`src/people_life.inl`)

* Talking to a person sets `talkTo_`, opens the chat and seeds "Well met. What
  can I do for you?" on the first talk.
* `askPerson(text)` refuses when the client is busy. It builds a per-person
  system prompt: name, `decl.about` (or "a steward who looks after this
  place"), scene name with underscores turned into spaces, up to 160 chars of
  other people's names, count of living bandits, the traveller's held item and
  health band (badly hurt / hurt / well), the same action and emotion lists,
  and the last 10 turns of `talkMemory_[person id]`. It submits, records
  `asked_` (person id) and `askedText_`, appends `Traveller: ...` to memory,
  and caps memory at 10.
* `answerFromModel(resp)` returns false when no townsperson question is
  pending (so the steward path handles it). Otherwise it takes the pending
  person, and if the reply is mock, not ok, or has empty speech, replaces it
  with `plainAnswer()` (a small keyword responder covering follow/stay/bandit/
  library/castle/sea/help in English and Swedish, returning `move_to` for
  follow and `stop` for stay). It records the speech with a duration of
  `clamp(3 + 0.07 * length, 5, 14)` seconds, appends `You: ...` to memory,
  sets `follow=true` on `move_to`/`run_to`, `follow=false` on `stop`, and logs
  `[people] Name: "speech" action=...` with `(no language model running)`
  when the mock was used.
* While a person's answer is pending, their head bubble shows
  `llmBubbleText()` (or `...` before the first speech text arrives).

---

## 12. Steward action dispatch

`executeLlmAction(resp)` runs only after the validator, and re-checks
`llmgrammar::isAction(action)`. Unknown actions log
`[npc] llm action=... rejected by grammar` and fall back to talk plus a short
speak. Non-schema replies log `[npc] llm schema rejected: <reason> -> safe
fallback talk` first.

| Action | Effect |
| --- | --- |
| `duel` | `meshlet_.npcStartScenario("duel")` |
| `attack` | `meshlet_.npcStartScenario("brawl")` |
| `sit` | `meshlet_.npcStartScenario("sit")` |
| `jump` | `meshlet_.npcStartScenario("jump")` |
| `shoot` | `meshlet_.npcStartScenario("archer")` |
| `emote` | `meshlet_.npcStartScenario("emote")` |
| `block` | plays `swordBlock` or `block` clip once, not looping |
| `move_to` / `run_to` | `meshlet_.npcMoveTo(grounded target, run)` |
| `stop` | `meshlet_.npcStop()` |
| `greet` / `talk` | `npcReact("talk")` + `npcSpeak(3 s)` |
| `react` | `npcReact("react")` |

Target parsing for `move_to` / `run_to`:

1. `x,y,z` via `sscanf` when three floats parse.
2. Contains `player` or `you`: a point 2.2 m in front of the active camera on
   the horizontal plane (forward from camera position toward look target).
3. Contains `fire`, `keep` or `door`: the fixed point `(-5, 0, 1)`.
4. Otherwise: 2.5 m to the side of the NPC's current position.

The chosen point's Y is snapped with `meshlet_.sandboxTerrainHeightAt(x, z)`
before `npcMoveTo`.

---

## 13. Log lines to grep

| Line | When |
| --- | --- |
| `[llm] server at <base>, model <id>` | discovery succeeded |
| `[llm] request -> <endpoint> model=<m> prompt="..."` | any submit |
| `[llm] worker done ok=.. mock=.. cancelled=.. chunks=.. first_ms=.. latency=.. ms action=..` | every finished work item |
| `[llm] reply (gemma, N ms, ok): speech="..." emotion=.. action=.. target=.. schema=1 stream=1 chunks=3 first_ms=..` | polled reply |
| `[llm] reply cancelled after N ms stream=.. chunks=.. partial="..."` | cancelled reply |
| `[llm] cancel requested after N ms (busy=1)` | test hook or panel Cancel |
| `[npc] llm schema rejected: <reason> -> safe fallback talk` | invalid reply |
| `[npc] llm action=<a> -> scenario <s>` / `-> block` / `-> talk+speak` | dispatched action |
| `[npc] llm action=move_to run=0 target=(x, y, z) ok=1` | movement action |
| `[people] <Name>: "..." action=... (no language model running)` | townsperson answer |

---

## 14. Tests and evidence

| Test | Command / target | What it proves |
| --- | --- | --- |
| Grammar unit test | target `llm_grammar_test` (`tests/llm_grammar_test.cpp`) | grammar text, schema text, 11 validator cases; log `build/tests/l18_grammar_unit.log` |
| Mock server | `python tools/llm_mock_server.py --port 0 --port-file <file>` | stdlib OpenAI-compatible `/v1/chat/completions` and `/v1/models` (offers `nomic-embed-text`, `gemma-4-e4b-it`), optional SSE chunking and delay, logs each POST with model, stream flag, chunk count, grammar length, schema flag and user text |
| HTTP integration | `python tools/test_llm_http_integration.py [--engine <exe>]` | Release engine against the mock: request line, model pick, schema carried and grammar absent, parsed reply, speech, streaming, strict action gating (`explode_all` rejected to talk), in-flight cancel with partial text and no action, and offline fallback on a closed port; summary `build/tests/phase5_llm_http_integration.log` (`http_request=1 mock_served=1 grammar_sent=1 reply_ok=1 speech=1 schema_valid=1 streamed=1 invalid_gated=1 stream_cancelled=1 fallback_mock=1 -> PASS`) |
| Captures | `build/tests/phase5_llm_http.png`, `_fallback.png`, `_bad_action.png`, `_cancel.png` | panel and bubble states with the mock model |
| Debug validation | integration test with the Debug engine | validation layers on, 0 VUID (`phase5_llm_http_debug.log`, `_cancel_debug.log`, `_bad_action_debug.log`) |
| Older live run | `build/npc_llm_test.log` | a real LM Studio `gemma-3-4b-it` reply before the grammar work |

Note: the summary field named `grammar_sent` is computed from the mock seeing
`schema=1`; the same check requires `grammar_len=0`, because only the JSON
schema is sent on the wire.

---

## 15. Limits and known gaps (honest rows)

1. **No baked-in model (D2).** No llama.cpp sources, no GGUF weights, no
   in-process inference. The engine only uses an external local HTTP server,
   and the mock fallback keeps NPCs "working" when that server is absent, which
   hides the outage in the speech text. `DEFECTS.md` D2 and the L18 gate both
   require the reverse: an embedded model, and tests that do not accept a
   server fallback as a pass.
2. **GBNF not on the wire.** `gbnfGrammar()` exists, is single-sourced with
   the schema and is unit tested, but the HTTP body sends `response_format`
   only (llama-server rejects grammar plus response_format). When the embedded
   path lands, the GBNF text is the intended sampler-side constraint.
3. **No /v1/models-less servers.** A server that does not implement
   `/v1/models` on the probed bases is only reached when the endpoint is not
   the default one, and then with the configured name (`auto` becomes
   `gemma-4-e4b-it`).
4. **Windows only.** WinHTTP is used under `#ifdef _WIN32`; other platforms
   always return the mock.
5. **Hard-coded alternative ports.** The fallback probes always target
   `127.0.0.1` on 1234, 8080 and 11434 once the endpoint mentions loopback,
   even if the endpoint host is different.
6. **Loose response parsing.** Non-SSE replies take the first `"content"`
   substring from the body rather than parsing the JSON envelope; the reply
   validator then handles only the inner content string.
7. **Cooperative cancel and timeout.** Cancel is observed between blocking
   reads; with a cold local model the first read can wait up to the timeout
   (default 30 s, clamped 60 s).
8. **No persistence.** `llmMemory_` (8 turns) and `talkMemory_` (10 turns per
   person) live in RAM and are cleared on scene reset.
9. **Context is a fixed snapshot.** The steward context is a 320-byte scene
   dump, not perception of the scene graph, NavGrid or recent break events.
   Persona is one fixed steward for the panel; townspeople get persona only
   from `decl.about` and the names of other people.
10. **No speech output.** No TTS, no spatial voice, no dialogue camera or DoF;
    speech is drawn as world-space bubbles only.
11. **Unknown targets and actions.** `move_to` with an unrecognised target
    walks beside the NPC; `block` is a one-shot clip, not a held guard state.

---

## 16. Path to the embedded model (planned, not implemented)

Taken from `DIAGNOSIS.md` section 4 and `MASTER_PRODUCTION_PLAN.md` section 8;
recorded here so the next work item has one seam to target:

* Vendor llama.cpp into the build and link it into the engine; add a GGUF
  lookup that checks `assets_src/llm/` and the LM Studio cache directories
  (`%USERPROFILE%\.lmstudio\models`, `%USERPROFILE%\.cache\lm-studio\models`)
  and logs the chosen file.
* Defaults per the plan: `llmGpuLayers=0` (CPU), `llmThreads=8`,
  `llmContextSize=4096`, `llmMaxTokens=160`, model file
  `gemma-4-4b-q4.gguf`.
* Replace the body of `LlmClient::requestSync` with an in-process llama.cpp
  generation loop; keep the queue, worker thread, `LlmResponse` shape,
  `partialReply()`, `cancel()`, validator and both call sites unchanged. The
  GBNF from `llmgrammar::gbnfGrammar()` becomes the sampler grammar, which
  removes the need for `response_format`.
* Remove or gate the mock fallback for the steward path so a missing model is
  a reported failure, not a fake "gemma" reply, and update
  `tools/test_llm_http_integration.py` plus add a baked-model test that fails
  when the weights or library are absent.
* Follow-ups still open in L18: CPU TTS, dialogue camera/DoF, per-archetype
  voices.
