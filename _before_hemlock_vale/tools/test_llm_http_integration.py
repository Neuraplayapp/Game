#!/usr/bin/env python3
"""P5-8 / L18 integration test: the engine's real WinHTTP request to a local
OpenAI-compatible mock server, plus the offline-fallback path.

Usage:
  python tools/test_llm_http_integration.py [--engine build/windows-x64-release/vk_triangle.exe]
"""
import argparse
import re
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_ENGINE = ROOT / "build" / "windows-x64-release" / "vk_triangle.exe"
TEST_DIR = ROOT / "build" / "tests"
LOG_PATH = TEST_DIR / "phase5_llm_http.log"
FALLBACK_LOG = TEST_DIR / "phase5_llm_http_fallback.log"
MOCK_LOG = TEST_DIR / "llm_mock_requests.log"
SUMMARY = TEST_DIR / "phase5_llm_http_integration.log"
PORT_FILE = TEST_DIR / "llm_mock_port.txt"
BAD_LOG = TEST_DIR / "phase5_llm_http_bad_action.log"
BAD_MOCK_LOG = TEST_DIR / "llm_mock_bad_requests.log"
BAD_PORT_FILE = TEST_DIR / "llm_mock_bad_port.txt"
PNG_MAIN = TEST_DIR / "phase5_llm_http.png"
PNG_FALLBACK = TEST_DIR / "phase5_llm_http_fallback.png"
PNG_BAD = TEST_DIR / "phase5_llm_http_bad_action.png"
CANCEL_LOG = TEST_DIR / "phase5_llm_http_cancel.log"
CANCEL_MOCK_LOG = TEST_DIR / "llm_mock_cancel_requests.log"
CANCEL_PORT_FILE = TEST_DIR / "llm_mock_cancel_port.txt"
PNG_CANCEL = TEST_DIR / "phase5_llm_http_cancel.png"
SPEECH = "The south wall still holds, my lord."
PROMPT = "Steward, report the courtyard status."


def free_port():
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.close()
    return port


def engine_args(engine, endpoint, screenshot, frames=60, timeout_ms=2500, extra=None):
    args = [
        str(engine), "--scene", "sandbox", "--frames", str(frames),
        "--width", "640", "--height", "360", "--max-tex-size", "256",
        "--optics", "launcherEnabled=false,playerMode=fly,showViewmodel=false,dlssPreset=off",
        "--lighting", "llmEnabled=true",
        "--lighting", f"llmEndpoint={endpoint}",
        "--lighting", f"llmPrompt={PROMPT}",
        "--lighting", f"llmTimeoutMs={timeout_ms}",
        "--screenshot", str(screenshot),
    ]
    for item in extra or []:
        args.extend(item)
    return args


def run_engine(engine, endpoint, log_path, screenshot, frames=60, timeout_ms=2500,
               timeout=300, extra=None):
    args = engine_args(engine, endpoint, screenshot, frames, timeout_ms, extra)
    with open(log_path, "w", encoding="utf-8", errors="replace") as logf:
        logf.write("CMD " + " ".join(args) + "\n")
        logf.flush()
        proc = subprocess.run(args, cwd=ROOT, stdout=logf, stderr=subprocess.STDOUT,
                              timeout=timeout)
    return proc.returncode, Path(log_path).read_text(encoding="utf-8", errors="replace")


def run_engine_retry(engine, endpoint, log_path, screenshot, frames=60, timeout_ms=2500,
                     attempts=3, extra=None):
    """Shared build machines sometimes kill vk_triangle at startup; retry those."""
    code, text = -1, ""
    for _ in range(attempts):
        code, text = run_engine(engine, endpoint, log_path, screenshot, frames, timeout_ms,
                                extra=extra)
        if code == 0:
            break
        time.sleep(5)
    return code, text


def main():
    global LOG_PATH, FALLBACK_LOG, MOCK_LOG, SUMMARY, PORT_FILE, BAD_LOG, BAD_MOCK_LOG
    global BAD_PORT_FILE, PNG_MAIN, PNG_FALLBACK, PNG_BAD
    global CANCEL_LOG, CANCEL_MOCK_LOG, CANCEL_PORT_FILE, PNG_CANCEL
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(DEFAULT_ENGINE))
    ap.add_argument("--tag", default="", help="suffix for log, mock and capture paths")
    args = ap.parse_args()
    if args.tag:
        tag = re.sub(r"[^A-Za-z0-9_-]", "", args.tag)
        LOG_PATH = TEST_DIR / f"phase5_llm_http_{tag}.log"
        FALLBACK_LOG = TEST_DIR / f"phase5_llm_http_fallback_{tag}.log"
        MOCK_LOG = TEST_DIR / f"llm_mock_requests_{tag}.log"
        SUMMARY = TEST_DIR / f"phase5_llm_http_integration_{tag}.log"
        PORT_FILE = TEST_DIR / f"llm_mock_port_{tag}.txt"
        BAD_LOG = TEST_DIR / f"phase5_llm_http_bad_action_{tag}.log"
        BAD_MOCK_LOG = TEST_DIR / f"llm_mock_bad_requests_{tag}.log"
        BAD_PORT_FILE = TEST_DIR / f"llm_mock_bad_port_{tag}.txt"
        PNG_MAIN = TEST_DIR / f"phase5_llm_http_{tag}.png"
        PNG_FALLBACK = TEST_DIR / f"phase5_llm_http_fallback_{tag}.png"
        PNG_BAD = TEST_DIR / f"phase5_llm_http_bad_action_{tag}.png"
        CANCEL_LOG = TEST_DIR / f"phase5_llm_http_cancel_{tag}.log"
        CANCEL_MOCK_LOG = TEST_DIR / f"llm_mock_cancel_requests_{tag}.log"
        CANCEL_PORT_FILE = TEST_DIR / f"llm_mock_cancel_port_{tag}.txt"
        PNG_CANCEL = TEST_DIR / f"phase5_llm_http_cancel_{tag}.png"
    engine = Path(args.engine)
    failures = []
    if not engine.exists():
        print(f"[llm-http-test] FAIL: engine not found: {engine}")
        return 1
    TEST_DIR.mkdir(parents=True, exist_ok=True)
    for path in (LOG_PATH, FALLBACK_LOG, MOCK_LOG, SUMMARY, PORT_FILE, BAD_LOG,
                 BAD_MOCK_LOG, BAD_PORT_FILE, CANCEL_LOG, CANCEL_MOCK_LOG, CANCEL_PORT_FILE):
        if path.exists():
            path.unlink()

    # 1. Real HTTP path: engine -> local OpenAI-compatible mock server.
    mock = subprocess.Popen(
        [sys.executable, str(ROOT / "tools" / "llm_mock_server.py"),
         "--port", "0", "--port-file", str(PORT_FILE), "--log", str(MOCK_LOG),
         "--speech", SPEECH],
        cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    try:
        port = None
        for _ in range(100):
            if PORT_FILE.exists() and PORT_FILE.read_text(encoding="utf-8").strip():
                port = int(PORT_FILE.read_text(encoding="utf-8").strip())
                break
            time.sleep(0.1)
        if port is None:
            failures.append("mock server did not report a port")
        else:
            endpoint = f"http://127.0.0.1:{port}/v1/chat/completions"
            code, text = run_engine_retry(engine, endpoint, LOG_PATH,
                                          PNG_MAIN, frames=60,
                                          timeout_ms=2500)
            if code != 0:
                failures.append(f"engine exit code {code}")
            for marker in ("VUID-", "Validation Error", "failed to load", "FAIL"):
                if marker in text:
                    failures.append(f"engine log contains {marker}")
            expected_request = f"[llm] request -> {endpoint} model=gemma-3-4b-it prompt=\"{PROMPT}\""
            if expected_request not in text:
                failures.append("missing [llm] request line for the mock endpoint")
            match = re.search(
                r"\[llm\] reply \((gemma|mock), ([0-9.]+) ms, (ok|err)\): speech=\"(.*?)\" "
                r"emotion=(\S+) action=(\S+) target=(\S+)", text)
            if match is None:
                failures.append("missing [llm] reply line")
            else:
                if match.group(1) != "gemma" or match.group(3) != "ok":
                    failures.append(f"expected a real gemma reply, got: {match.group(0)[:90]}")
                if match.group(4) != SPEECH:
                    failures.append(f"reply speech mismatch: {match.group(4)!r}")
                if (match.group(5), match.group(6), match.group(7)) != ("calm", "greet", "player"):
                    failures.append(
                        f"reply fields mismatch: emotion={match.group(5)} action={match.group(6)} "
                        f"target={match.group(7)}")
            mock_text = MOCK_LOG.read_text(encoding="utf-8", errors="replace") if MOCK_LOG.exists() else ""
            if "-> 200" not in mock_text:
                failures.append("mock server did not serve a 200 response")
            if PROMPT not in mock_text:
                failures.append("mock server did not receive the prompt over HTTP")
            if "model=gemma-3-4b-it" not in mock_text:
                failures.append("mock server did not receive the configured model name")
            if "grammar_enum=1" not in mock_text or "grammar_len=0" in mock_text:
                failures.append("request did not carry the GBNF action grammar")
            if "schema=1" not in mock_text:
                failures.append("request did not carry the strict json_schema response_format")
            if "stream=1 chunks=3" not in mock_text:
                failures.append("request did not ask for SSE streaming (stream true)")
            if "schema=1" not in text:
                failures.append("engine did not mark the reply schema-valid")
            if "stream=1" not in text or "chunks=3" not in text:
                failures.append("reply was not received over SSE streaming (expected stream=1 chunks=3)")
            if "first_ms=" not in text:
                failures.append("reply line missing first-token latency")
    finally:
        mock.terminate()
        try:
            mock.wait(timeout=10)
        except Exception:
            mock.kill()
        if PORT_FILE.exists():
            PORT_FILE.unlink()

    # 2. Offline fallback: closed port must still yield the deterministic mock reply.
    dead_port = free_port()
    code2, text2 = run_engine_retry(engine, f"http://127.0.0.1:{dead_port}/v1/chat/completions",
                                    FALLBACK_LOG, PNG_FALLBACK,
                                    frames=1200, timeout_ms=600)
    if code2 != 0:
        failures.append(f"fallback run exit code {code2}")
    fallback_reply = re.search(r"\[llm\] reply \((gemma|mock), ([0-9.]+) ms, (err|ok)\)", text2)
    fallback_ok = fallback_reply is not None and fallback_reply.group(1) == "mock"
    if not fallback_ok:
        failures.append("offline endpoint did not fall back to the deterministic mock reply")

    text1 = LOG_PATH.read_text(encoding="utf-8", errors="replace") if LOG_PATH.exists() else ""
    mock_text = MOCK_LOG.read_text(encoding="utf-8", errors="replace") if MOCK_LOG.exists() else ""

    # 3. Grammar gate: an out-of-enum action from the model must not execute.
    invalid_gated = False
    mock2 = subprocess.Popen(
        [sys.executable, str(ROOT / "tools" / "llm_mock_server.py"),
         "--port", "0", "--port-file", str(BAD_PORT_FILE), "--log", str(BAD_MOCK_LOG),
         "--speech", "Boom.", "--emotion", "fierce", "--action", "explode_all",
         "--target", "keep"],
        cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    try:
        port2 = None
        for _ in range(100):
            if BAD_PORT_FILE.exists() and BAD_PORT_FILE.read_text(encoding="utf-8").strip():
                port2 = int(BAD_PORT_FILE.read_text(encoding="utf-8").strip())
                break
            time.sleep(0.1)
        if port2 is None:
            failures.append("bad-action mock server did not report a port")
        else:
            code3, text3 = run_engine_retry(
                engine, f"http://127.0.0.1:{port2}/v1/chat/completions", BAD_LOG,
                PNG_BAD, frames=200, timeout_ms=2500)
            if code3 != 0:
                failures.append(f"bad-action engine exit code {code3}")
            reply_line = re.search(
                r'\[llm\] reply \((gemma|mock), [0-9.]+ ms, (ok|err)\): speech="(.*?)" '
                r'emotion=(\S+) action=(\S+) target=(\S*) schema=(\d)(.*)', text3)
            if reply_line is None:
                failures.append("bad-action run missing [llm] reply line")
            else:
                if reply_line.group(1) != "gemma" or reply_line.group(2) != "ok":
                    failures.append("bad-action run did not receive the real mock reply")
                if (reply_line.group(4), reply_line.group(5), reply_line.group(6),
                        reply_line.group(7)) != ("calm", "talk", "", "0"):
                    failures.append(
                        "invalid action reply not coerced to safe fallback: " +
                        reply_line.group(0)[:110])
                if "reject=action not in enum: explode_all" not in reply_line.group(8):
                    failures.append("invalid action reply missing enum reject reason")
            gate_log = "[npc] llm schema rejected: action not in enum: explode_all -> safe fallback talk"
            if gate_log not in text3:
                failures.append("invalid action was not reported as schema-rejected")
            if "[npc] llm action=explode_all" in text3:
                failures.append("invalid action reached the NPC action dispatcher")
            if "-> scenario" in text3:
                failures.append("invalid action started an NPC scenario")
            if "[npc] llm action=talk (talk+speak)" not in text3:
                failures.append("safe fallback talk action was not executed")
            invalid_gated = (reply_line is not None and reply_line.group(7) == "0" and
                             gate_log in text3 and
                             "[npc] llm action=talk (talk+speak)" in text3 and
                             "-> scenario" not in text3)
    finally:
        mock2.terminate()
        try:
            mock2.wait(timeout=10)
        except Exception:
            mock2.kill()
        if BAD_PORT_FILE.exists():
            BAD_PORT_FILE.unlink()

    # 4. Streaming cancel: a slow SSE stream is aborted mid-flight and must not
    # fall back to the mock or execute the NPC action.
    stream_cancelled = False
    mock3 = subprocess.Popen(
        [sys.executable, str(ROOT / "tools" / "llm_mock_server.py"),
         "--port", "0", "--port-file", str(CANCEL_PORT_FILE), "--log", str(CANCEL_MOCK_LOG),
         "--speech", SPEECH, "--stream-chunks", "10", "--stream-delay-ms", "400"],
        cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    try:
        port3 = None
        for _ in range(100):
            if CANCEL_PORT_FILE.exists() and CANCEL_PORT_FILE.read_text(encoding="utf-8").strip():
                port3 = int(CANCEL_PORT_FILE.read_text(encoding="utf-8").strip())
                break
            time.sleep(0.1)
        if port3 is None:
            failures.append("cancel mock server did not report a port")
        else:
            code4, text4 = run_engine_retry(
                engine, f"http://127.0.0.1:{port3}/v1/chat/completions", CANCEL_LOG,
                PNG_CANCEL, frames=360, timeout_ms=6000,
                extra=[["--lighting", "llmCancelAfterMs=150"]])
            if code4 != 0:
                failures.append(f"cancel engine exit code {code4}")
            for marker in ("VUID-", "Validation Error", "failed to load", "FAIL"):
                if marker in text4:
                    failures.append(f"cancel log contains {marker}")
            if "[llm] cancel requested after " not in text4:
                failures.append("cancel was not requested after the configured delay")
            cancel_line = re.search(
                r'\[llm\] reply cancelled after ([0-9.]+) ms stream=1 chunks=([1-9][0-9]*) '
                r'partial="(.*)"', text4)
            if cancel_line is None:
                failures.append("missing [llm] reply cancelled line with streamed partial text")
            if "[llm] reply (gemma" in text4:
                failures.append("cancelled stream still produced a completed gemma reply")
            if "[npc] llm action=" in text4:
                failures.append("cancelled reply executed an NPC action")
            if "[llm] worker done ok=0 mock=0 cancelled=1" not in text4:
                failures.append("cancelled stream fell back to the mock or completed")
            stream_cancelled = (cancel_line is not None and
                                "[llm] reply (gemma" not in text4 and
                                "[npc] llm action=" not in text4 and
                                "[llm] worker done ok=0 mock=0 cancelled=1" in text4)
    finally:
        mock3.terminate()
        try:
            mock3.wait(timeout=10)
        except Exception:
            mock3.kill()
        if CANCEL_PORT_FILE.exists():
            CANCEL_PORT_FILE.unlink()

    parts = [
        f"http_request={'1' if '[llm] request ->' in text1 else '0'}",
        f"mock_served={'1' if '-> 200' in mock_text else '0'}",
        f"grammar_sent={'1' if 'grammar_enum=1' in mock_text and 'schema=1' in mock_text else '0'}",
        f"reply_ok={'1' if 'reply (gemma' in text1 else '0'}",
        f"speech={'1' if SPEECH in text1 else '0'}",
        f"schema_valid={'1' if 'schema=1' in text1 else '0'}",
        f"streamed={'1' if 'stream=1' in text1 else '0'}",
        f"invalid_gated={'1' if invalid_gated else '0'}",
        f"stream_cancelled={'1' if stream_cancelled else '0'}",
        f"fallback_mock={'1' if fallback_ok else '0'}",
    ]
    for failure in failures:
        print(f"[llm-http-test] FAIL: {failure}")
    verdict = "PASS" if not failures else "FAIL"
    SUMMARY.write_text(" ".join(parts) + f" -> {verdict}\n", encoding="utf-8")
    print(f"[llm-http-test] {' '.join(parts)} -> {verdict}")
    print(f"[llm-http-test] logs: {LOG_PATH.relative_to(ROOT)}, "
          f"{FALLBACK_LOG.relative_to(ROOT)}, {MOCK_LOG.relative_to(ROOT)}")
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
