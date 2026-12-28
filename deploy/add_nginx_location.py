#!/usr/bin/env python3
"""Insert `location = /remote-ws` into the HTTPS server block of www.hzhblog.com.
Idempotent: creates a .bak backup, skips if already present, reports the target file.
"""
import glob
import os
import re
import shutil
import sys

SNIPPET = """
    # Hzh Remote signaling websocket
    location = /remote-ws {
        proxy_pass http://127.0.0.1:8787/ws;
        proxy_http_version 1.1;
        proxy_set_header Upgrade $http_upgrade;
        proxy_set_header Connection "upgrade";
        proxy_set_header Host $host;
        proxy_set_header X-Real-IP $remote_addr;
        proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
        proxy_read_timeout 3600s;
        proxy_send_timeout 3600s;
    }
"""

SEARCH_DIRS = ["/etc/nginx/sites-enabled", "/etc/nginx/conf.d"]


def find_server_blocks(text):
    """Yield (start, end, body) for each top-level `server { ... }` block using brace matching."""
    for m in re.finditer(r"(?m)^\s*server\s*\{", text):
        start = m.start()
        depth = 0
        i = m.end() - 1
        while i < len(text):
            if text[i] == "{":
                depth += 1
            elif text[i] == "}":
                depth -= 1
                if depth == 0:
                    yield start, i + 1, text[start:i + 1]
                    break
            i += 1


def main():
    candidates = []
    for d in SEARCH_DIRS:
        candidates += sorted(glob.glob(os.path.join(d, "*")))
    candidates = [f for f in candidates if os.path.isfile(f)]

    target = None
    for path in candidates:
        text = open(path, "r", encoding="utf-8", errors="replace").read()
        for start, end, body in find_server_blocks(text):
            if "hzhblog.com" in body and re.search(r"(?m)^\s*listen\s+[^;]*\b443\b", body):
                target = (path, text, start, end, body)
                break
        if target:
            break

    if not target:
        print("NOT_FOUND: no server block with listen 443 + hzhblog.com")
        sys.exit(1)

    path, text, start, end, body = target
    if "location = /remote-ws" in text or "location /remote-ws" in text:
        print("ALREADY_PRESENT:", path)
        return

    # Store backup OUTSIDE the include glob, otherwise nginx loads it as a second
    # vhost and fails with "duplicate listen options".
    backup = os.path.join("/root", os.path.basename(path) + ".bak.hzhremote")
    if not os.path.exists(backup):
        shutil.copy2(path, backup)

    # Insert snippet just before the closing brace of the matched server block
    new_text = text[:end - 1] + SNIPPET + "\n" + text[end - 1:]
    with open(path, "w", encoding="utf-8") as f:
        f.write(new_text)
    print("INSERTED:", path)
    print("BACKUP:", backup)


if __name__ == "__main__":
    main()
