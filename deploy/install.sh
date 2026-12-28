#!/usr/bin/env bash
# Hzh Remote signaling server installer (Ubuntu / Debian, nginx + HTTPS already configured)
# Run as root: sudo bash install.sh
set -euo pipefail

INSTALL_DIR="/opt/hzh-remote"
PORT="8787"
SERVICE_USER="hzhremote"
REPO="https://github.com/1996hui/hzh-remote.git"

if [ "$(id -u)" -ne 0 ]; then
  echo "请用 root 运行：sudo bash install.sh" >&2
  exit 1
fi

echo "==> 1/5 安装 Node.js 20（如已装 >=18 则跳过）"
if ! command -v node >/dev/null 2>&1 || [ "$(node -v | cut -d. -f1 | tr -d v)" -lt 18 ]; then
  apt-get update
  apt-get install -y curl ca-certificates gnupg
  curl -fsSL https://deb.nodesource.com/setup_20.x | bash -
  apt-get install -y nodejs
fi
NODE_BIN="$(command -v node)"
echo "Node: $NODE_BIN ($(node -v))"

echo "==> 2/5 获取代码"
if [ ! -d "$INSTALL_DIR" ]; then
  git clone "$REPO" "$INSTALL_DIR"
else
  git -C "$INSTALL_DIR" pull --ff-only
fi
cd "$INSTALL_DIR/signaling"
npm ci --omit=dev

echo "==> 3/5 创建专用运行用户"
id -u "$SERVICE_USER" >/dev/null 2>&1 || useradd -r -s /usr/sbin/nologin "$SERVICE_USER"
chown -R "$SERVICE_USER":"$SERVICE_USER" "$INSTALL_DIR"

echo "==> 4/5 安装 systemd 服务（只监听 127.0.0.1:$PORT）"
cat > /etc/systemd/system/hzh-remote-signaling.service <<EOF
[Unit]
Description=Hzh Remote Signaling Server
After=network.target

[Service]
Type=simple
User=$SERVICE_USER
WorkingDirectory=$INSTALL_DIR/signaling
Environment=PORT=$PORT
Environment=HOST=127.0.0.1
Environment=WS_PATH=/ws
ExecStart=$NODE_BIN server.mjs
Restart=always
RestartSec=3

[Install]
WantedBy=multi-user.target
EOF

systemctl daemon-reload
systemctl enable --now hzh-remote-signaling
sleep 1
systemctl --no-pager status hzh-remote-signaling || true
echo "健康检查："
curl -fsS "http://127.0.0.1:$PORT/health"; echo

echo "==> 5/5 完成"
cat <<'EOF'

------------------------------------------------------------
下一步：在 www.hzhblog.com 的 443 server 块里加入反代：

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

然后执行： nginx -t && systemctl reload nginx

验证（期望返回 101）：
curl -s -o /dev/null -w "%{http_code}\n" --http1.1 \
  -H "Connection: Upgrade" -H "Upgrade: websocket" \
  -H "Sec-WebSocket-Version: 13" \
  -H "Sec-WebSocket-Key: x3JJHMbDL1EzLkh9GBhXDw==" \
  https://www.hzhblog.com/remote-ws

客户端信令地址填写：wss://www.hzhblog.com/remote-ws
------------------------------------------------------------
EOF
