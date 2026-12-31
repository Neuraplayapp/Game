#!/usr/bin/env python3
"""Local OpenAI-compatible mock server for the vk_triangle LLM client (L18 / P5-8).

Serves POST /v1/chat/completions with a deterministic JSON NPC reply so the real
WinHTTP request/response path can be integration-tested without a model.

Usage:
  python tools/llm_mock_server.py --port 0 --port-file build/tests/llm_mock_port.txt
"""
import argparse
import json
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path


def make_handler(args, log_path):
    lock = threading.Lock()
    counter = {"n": 0}

    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, format, *a):
            pass

        def _log(self, line):
            print(line, flush=True)
            if log_path:
                with lock:
                    with open(log_path, "a", encoding="utf-8") as f:
                        f.write(line + "\n")

        def do_GET(self):
            body = b"ok" if self.path.startswith("/health") else b""
            if self.path.startswith("/v1/models"):
                body = b'{"object":"list","data":[{"id":"nomic-embed-text"},{"id":"gemma-4-e4b-it"}]}'
            self.send_response(200 if body else 404)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            if body:
                self.wfile.write(body)

        def do_POST(self):
            length = int(self.headers.get("Content-Length", "0") or "0")
            raw = self.rfile.read(length) if length > 0 else b""
            model = ""
            user = ""
            messages = 0
            grammar_len = 0
            grammar_has_enum = 0
            schema = 0
            stream = False
            try:
                data = json.loads(raw.decode("utf-8"))
                model = str(data.get("model", ""))
                msgs = data.get("messages") or []
                messages = len(msgs)
                for m in msgs:
                    if m.get("role") == "user":
                        user = str(m.get("content", ""))
                grammar = str(data.get("grammar", ""))
                grammar_len = len(grammar)
                grammar_has_enum = 1 if ("action ::=" in grammar and "emotion ::=" in grammar) else 0
                rf = data.get("response_format") or {}
                js = rf.get("json_schema") or {}
                sch = js.get("schema") or {}
                schema = 1 if (rf.get("type") == "json_schema" and js.get("strict") is True
                               and "action" in (sch.get("properties") or {})) else 0
                stream = bool(data.get("stream", False))
            except Exception as exc:
                self._log(f"[llm-mock] bad request body: {exc}")
            with lock:
                counter["n"] += 1
                n = counter["n"]
            content = json.dumps({
                "speech": args.speech,
                "emotion": args.emotion,
                "action": args.action,
                "target": args.target,
            })
            if stream:
                n_parts = max(1, args.stream_chunks)
                size = max(1, (len(content) + n_parts - 1) // n_parts)
                parts = [content[k:k + size] for k in range(0, len(content), size)] or [""]
                self.close_connection = True
                self.send_response(200)
                self.send_header("Content-Type", "text/event-stream")
                self.send_header("Cache-Control", "no-cache")
                self.send_header("Connection", "close")
                self.end_headers()

                def send_event(payload):
                    self.wfile.write(("data: " + payload + "\n\n").encode("utf-8"))
                    self.wfile.flush()

                try:
                    for idx, part in enumerate(parts):
                        if args.stream_delay_ms > 0:
                            time.sleep(args.stream_delay_ms / 1000.0)
                        delta = {"content": part}
                        if idx == 0:
                            delta["role"] = "assistant"
                        send_event(json.dumps({
                            "id": f"llm-mock-{n}",
                            "object": "chat.completion.chunk",
                            "model": model or "mock",
                            "choices": [{"index": 0, "delta": delta, "finish_reason": None}],
                        }))
                    send_event(json.dumps({
                        "id": f"llm-mock-{n}",
                        "object": "chat.completion.chunk",
                        "model": model or "mock",
                        "choices": [{"index": 0, "delta": {}, "finish_reason": "stop"}],
                    }))
                    send_event("[DONE]")
                except (BrokenPipeError, ConnectionResetError):
                    pass
                self._log(f"[llm-mock] POST {self.path} model={model} messages={messages} "
                          f"stream=1 chunks={len(parts)} grammar_len={grammar_len} "
                          f"grammar_enum={grammar_has_enum} schema={schema} "
                          f"user=\"{user}\" -> 200 (request {n})")
                return
            body = json.dumps({
                "id": f"llm-mock-{n}",
                "object": "chat.completion",
                "model": model or "mock",
                "choices": [{
                    "index": 0,
                    "message": {"role": "assistant", "content": content},
                    "finish_reason": "stop",
                }],
            }).encode("utf-8")
            self._log(f"[llm-mock] POST {self.path} model={model} messages={messages} "
                      f"grammar_len={grammar_len} grammar_enum={grammar_has_enum} schema={schema} "
                      f"user=\"{user}\" -> 200 (request {n})")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    return Handler


def main():
    ap = argparse.ArgumentParser(description="OpenAI-compatible mock LLM server")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--port-file", default="")
    ap.add_argument("--log", default="")
    ap.add_argument("--speech", default="The south wall still holds, my lord.")
    ap.add_argument("--emotion", default="calm")
    ap.add_argument("--action", default="greet")
    ap.add_argument("--target", default="player")
    ap.add_argument("--stream-chunks", type=int, default=3)
    ap.add_argument("--stream-delay-ms", type=int, default=0)
    args = ap.parse_args()
    log_path = Path(args.log) if args.log else None
    if log_path is not None:
        log_path.parent.mkdir(parents=True, exist_ok=True)
        log_path.write_text("", encoding="utf-8")
    server = ThreadingHTTPServer((args.host, args.port), make_handler(args, log_path))
    port = server.server_address[1]
    if args.port_file:
        port_file = Path(args.port_file)
        port_file.parent.mkdir(parents=True, exist_ok=True)
        port_file.write_text(str(port), encoding="utf-8")
    print(f"[llm-mock] listening {args.host}:{port}", flush=True)
    try:
        server.serve_forever(poll_interval=0.1)
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
