# 在阿里云服务器上部署信令服务（Ubuntu / Debian + nginx + HTTPS）

信令服务只监听 `127.0.0.1:8787`，通过 nginx 在现有 443/HTTPS 上反代 `/remote-ws`，对外即 `wss://www.hzhblog.com/remote-ws`。**不需要开放新的安全组端口，也不需要把端口转发给本机。**

## 一、一键安装信令服务

```bash
sudo bash install.sh
```

脚本会依次完成：安装 Node.js 20、克隆 `hzh-remote` 到 `/opt/hzh-remote` 并执行 `npm ci`、创建专用用户 `hzhremote`、安装并启动 systemd 服务 `hzh-remote-signaling`、打印健康检查。

如果服务器还没装 git，先 `sudo apt-get update && sudo apt-get install -y git`。

## 二、配置 nginx 反代

在 `www.hzhblog.com` 的 **443（listen ssl）server 块**里加入：

```nginx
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
```

检查并重载：

```bash
sudo nginx -t && sudo systemctl reload nginx
```

## 三、验证

```bash
# 本机服务健康
curl -fsS http://127.0.0.1:8787/health

# 公网 WebSocket 是否通（期望返回 101）
curl -s -o /dev/null -w "%{http_code}\n" --http1.1 \
  -H "Connection: Upgrade" -H "Upgrade: websocket" \
  -H "Sec-WebSocket-Version: 13" \
  -H "Sec-WebSocket-Key: x3JJHMbDL1EzLkh9GBhXDw==" \
  https://www.hzhblog.com/remote-ws
```

返回 `101` 即表示反代与 `wss://` 已就绪。

## 四、客户端使用

1. 两端都下载 [Windows 预编译包](https://github.com/1996hui/hzh-remote/releases/download/v0.1.0/hzh-remote-windows-x64-v0.1.0.zip)（Ubuntu 按 README 源码编译）。
2. 首页「信令服务器地址」填 `wss://www.hzhblog.com/remote-ws` 并保存。
3. 被控端点「允许被控」查看 8 位本机 ID 与随机密钥（或设自定义密码）；控制端点「控制他人」，输入 ID + 密钥/密码连接。

## 运维命令

```bash
systemctl status hzh-remote-signaling   # 查看状态
systemctl restart hzh-remote-signaling  # 重启
journalctl -u hzh-remote-signaling -f   # 看日志
cd /opt/hzh-remote && git pull && systemctl restart hzh-remote-signaling  # 更新代码
```

## 安全说明

- 服务只监听 `127.0.0.1`，公网只能经 nginx 的 `wss://` 访问，不暴露 8787 端口
- 认证采用挑战-应答，信令服务器不接触密钥/密码；连续 5 次失败锁定 60 秒、按 IP 限流
- 建议给 `www.hzhblog.com` 的证书保持自动续期（certbot/阿里云证书），否则 `wss://` 会因证书过期失效
