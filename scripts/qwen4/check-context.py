"""Measure a local llama-server request and verify context at both ends."""

import argparse
import json
import time
from urllib.request import Request, urlopen


SERVER = "http://127.0.0.1:8080"
EARLY_MARKER = "cedar-4927"
LATE_MARKER = "maple-8173"


def request(endpoint, body=None):
    data = None if body is None else json.dumps(body).encode("utf-8")
    req = Request(SERVER + endpoint, data=data, headers={"Content-Type": "application/json"})
    return urlopen(req, timeout=3600)


def read_json(endpoint, body=None):
    with request(endpoint, body) as response:
        return json.load(response)


def build_prompt(row_count):
    rows = "\n".join(
        f"Record {i:06d} describes warehouse inventory, status, and scheduling."
        for i in range(row_count)
    )
    text = (
        f"First reference code: {EARLY_MARKER}. Remember this exact code.\n"
        f"{rows}\n"
        f"Last reference code: {LATE_MARKER}.\n"
        "Return the first reference code and the last reference code in order, "
        "on one line, with a space between them."
    )
    return read_json(
        "/apply-template",
        {
            "messages": [{"role": "user", "content": text}],
            "chat_template_kwargs": {"enable_thinking": False, "reasoning_effort": "off"},
        },
    )["prompt"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tokens", type=int, required=True, help="Minimum input tokens")
    args = parser.parse_args()
    context = read_json("/props")["default_generation_settings"]["n_ctx"]
    if not 1 <= args.tokens <= context - 1024:
        parser.error(f"input must fit in {context} tokens with 1,024 tokens of headroom")

    rows = max(0, args.tokens // 14)
    for _ in range(6):
        prompt = build_prompt(rows)
        tokens = read_json("/tokenize", {"content": prompt, "add_special": True})["tokens"]
        if args.tokens <= len(tokens) <= max(args.tokens + 128, int(args.tokens * 1.015)):
            break
        rows = max(0, rows + round((args.tokens - len(tokens) + 24) / 14))
    else:
        raise SystemExit(f"Could not build {args.tokens} input tokens. Last count: {len(tokens)}")

    print(f"Testing {len(tokens)} input tokens with context {context}", flush=True)
    start = time.monotonic()
    first_token = None
    content = []
    final = None
    with request(
        "/completion",
        {"prompt": tokens, "stream": True, "cache_prompt": False, "temperature": 0, "n_predict": 512},
    ) as response:
        for line in response:
            if not line.startswith(b"data: "):
                continue
            payload = line[6:].strip()
            if payload == b"[DONE]":
                break
            event = json.loads(payload)
            if event.get("content"):
                if first_token is None:
                    first_token = time.monotonic() - start
                content.append(event["content"])
            if event.get("stop"):
                final = event

    answer = "".join(content)
    marker_positions = [answer.rfind(marker) for marker in (EARLY_MARKER, LATE_MARKER)]
    result = {
        "configured_context": context,
        "input_tokens": len(tokens),
        "tokens_evaluated": final.get("tokens_evaluated") if final else None,
        "truncated": final.get("truncated") if final else None,
        "first_token_seconds": round(first_token, 3) if first_token is not None else None,
        "total_seconds": round(time.monotonic() - start, 3),
        "timings": final.get("timings") if final else None,
        "both_markers_in_order": 0 <= marker_positions[0] < marker_positions[1],
    }
    print(json.dumps(result, indent=2))
    return 0 if (
        result["both_markers_in_order"]
        and result["truncated"] is False
        and result["tokens_evaluated"] is not None
        and result["tokens_evaluated"] >= args.tokens
    ) else 1


if __name__ == "__main__":
    raise SystemExit(main())
