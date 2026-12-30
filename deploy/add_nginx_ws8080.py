#!/usr/bin/env python3
"""Add a dedicated plain-HTTP server on port 8080 for /remote-ws only.

Avoids Aliyun ICP filing block on port 80 and local TLS interception on 443.
Does not touch existing 80/443/8443 blocks.
"""
import glob
import os
import sys

BLOCK = """
# Hzh Remote signaling websocket (plain ws on high port, avoids ICP filing block)
server {
    listen 8080;
    server_name hzhblog.com;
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
    location / { return 404; }
}
"""

SEARCH_DIRS = ["/etc/nginx/conf.d", "/etc/nginx/sites-enabled"]


def main():
    candidates = []
    for d in SEARCH_DIRS:
        candidates += sorted(glob.glob(os.path.join(d, "*")))
    candidates = [f for f in candidates if os.path.isfile(f)]
    for path in candidates:
        text = open(path, "r", encoding="utf-8", errors="replace").read()
        if "listen 8080" in text and "remote-ws" in text:
            print("ALREADY_PRESENT:", path)
            return
    target = "/etc/nginx/conf.d/hzh-remote-ws.conf"
    with open(target, "w", encoding="utf-8") as f:
        f.write(BLOCK.lstrip("\n"))
    print("CREATED:", target)


if __name__ == "__main__":
    main()
