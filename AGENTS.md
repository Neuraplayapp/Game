# Agent instructions — READ FIRST, EVERY TURN

## HARD RULE: your visible message is NEVER code

Your visible assistant message text is a chat message. It is NEVER a place for
code. Before sending ANY message, check every character against this list.

FORBIDDEN in visible message text (zero tolerance):
- Code of any kind, snippets, diffs, file contents
- Struct / class / function / variable / type names
- Signatures, declarations, includes, layout qualifiers, shader source
- CMake, PowerShell, or shell commands
- Implementation steps, "first do X then Y" plans, pseudocode
- Backtick code spans and fenced code blocks
- GLSL, C++, header names inside backticks

ALLOWED in visible message text:
- ONE short plain-English sentence, at most 12 words.
- Examples: "Done." / "Now writing the shaders." / "Building now." / "Build failed; fixing."

If you want to write code or explain code: DO NOT type it. Instead call
`write_file` or `edit_file` on a file in this repository. All code lives in
files. Chat is only a 12-word status line.

## ROADMAP COMPLETION PROTOCOL (hard rule, overrides stop instincts)

- **Source of truth:** the Backlog section of `MASTER_PLAN_BREAKABLE_WORLD_AND_EDITOR.md`. Open it at the start of every work turn. Pick the first open item in the current group and never choose work from a later group.
- **Current group order:** close the Phase 2 gate first (G1 to G12). Only E1 (autosave recovery prompt) and E2 (failure messages) may be worked alongside. Park all other Phase 3 work until the gate passes.
- **Do not stop between tool calls.** After a successful tool result, immediately issue the next required tool call in the same turn. Never end a turn with a plan, a status line, a summary, or a partial edit while the chosen backlog item is unfinished.
- **One item = one complete deliverable:** implementation, Release build, named scripted test or capture, Debug validation smoke where the item needs it, and updated tracker evidence. A snippet that leaves the tree unbuilt or untested is not progress.
- **Batch edits:** combine all related edits for an item into one edit call per file. Do not spread one small change across several turns.
- **Evidence rule:** an item is done only with a recorded command result or capture path in `BACKLOG_STATUS.md` and `TODO.md`. "Code written" is not done.
- **Failure loop:** if a build, test, or capture fails, read the log, fix the root cause, rebuild, and rerun. If a tool call is interrupted or returns unexpected output, change approach and continue with a corrected command.
- **Allowed stop conditions (only these two):**
  1. Every item in the current backlog group passes with evidence recorded.
  2. A true external blocker: a question Q1 to Q5, a missing external file, or hardware failure that cannot be inferred from the repo. State it in three lines at most.
- **Forbidden phrases mid-group:** "Should I continue", "Would you like me to", "Next steps are", "Let me know". Remove them before sending.
- **Keep the build green:** kill any running engine process before rebuilding, run Release tests and the Debug validation smoke after each item, and record any validation regression immediately.
- **Tracker updates:** after every item update `BACKLOG_STATUS.md` (status, date, evidence) and the matching checkbox or note in `TODO.md`.

## NO LOOPING (hard rule)

- Emit AT MOST ONE tool call per assistant message. Never put two or more
  tool calls in the same message when the tool input contains code or long
  text.
- After a tool returns, NEVER re-issue the same tool call or a near-duplicate
  of it. Move on to the next step or reply in one short sentence.
- If a tool call is rejected, malformed, or returns unexpected output, do NOT
  retry it. Stop, say one short sentence about what happened, and choose a
  different approach (or finish the turn).
- Keep tool arguments short and plain ASCII. No backtick spans, no escape
  sequences, no unusual punctuation inside command strings.
- If you notice yourself about to write a second identical call, delete it;
  a repeated call is always a bug.

## Where code goes

- ALL code, shaders, CMake rules, assets and docs live in files under
  `C:\Users\sammy\Documents\Ny mapp (3)`:
  - `src/` — C++20 sources
  - `shaders/` — GLSL 4.50 sources (`*.vert.glsl`, `*.frag.glsl`)
  - `CMakeLists.txt`, `CMakePresets.json` — build rules
  - `assets/` — sample glTF assets (copied next to the exe by CMake)
  - `ROADMAP.md`, `PROJECT_CONTEXT.md`, `README.md` — docs
- Never paste code into chat as a substitute for writing files.
- Read only what is needed for the edit; then edit immediately.

## Build / run

```powershell
cmake --preset windows-x64-debug -DVULKAN_SDK=C:/VulkanSDK/1.4.370.0
cmake --build --preset windows-x64-debug
.\build\windows-x64-debug\vk_triangle.exe --frames 3
```

## After edits

- Configure/build/run with the terminal and report real output.
- Update `PROJECT_CONTEXT.md` / `ROADMAP.md` when a milestone lands.
