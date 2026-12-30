#!/usr/bin/env python3
"""Enable plain ws:// on port 80 for Hzh Remote without breaking the HTTP->HTTPS redirect.

The server-level `return 301 https://...` in the HTTP block must be moved into
`location /`, otherwise it overrides `location = /remote-ws` and redirects away.
"""
import glob
import os
import re
import shutil
import sys

WS_LOCATION = """
    # Hzh Remote signaling websocket (plain ws on port 80)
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
            if "hzhblog.com" in body and re.search(r"(?m)^\s*listen\s+80\s*;", body):
                target = (path, text, start, end, body)
                break
        if target:
            break
    if not target:
        print("NOT_FOUND: no HTTP server block with listen 80 + hzhblog.com")
        sys.exit(1)
    path, text, start, end, body = target
    if "location = /remote-ws" in body:
        print("ALREADY_PRESENT:", path)
        return

    backup_dir = os.environ.get("HZH_BACKUP_DIR", "/root")
    os.makedirs(backup_dir, exist_ok=True)
    backup = os.path.join(backup_dir, os.path.basename(path) + ".bak.ws80")
    if not os.path.exists(backup):
        shutil.copy2(path, backup)

    # Move server-level `return 301 https://...` into `location /`
    redirect = re.search(r"(?m)^([ \t]*)return\s+301\s+https://\$host\$request_uri\s*;", body)
    new_body = body
    if redirect:
        indent = redirect.group(1)
        replacement = f"{indent}location / {{\n{indent}    return 301 https://$host$request_uri;\n{indent}}}"
        new_body = new_body[:redirect.start()] + replacement + new_body[redirect.end():]

    # Insert ws location before the closing brace of the 80 server block
    new_body = new_body[:-1] + WS_LOCATION + "\n" + new_body[-1]
    new_text = text[:start] + new_body + text[end:]
    with open(path, "w", encoding="utf-8") as f:
        f.write(new_text)
    print("INSERTED:", path)
    print("BACKUP:", backup)


if __name__ == "__main__":
    main()
