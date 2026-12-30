# 在阿里云服务器上部署信令服务（Ubuntu / Debian + nginx + HTTPS）

信令服务只监听 `127.0.0.1:8787`，通过 nginx 在现有 443/HTTPS 上反代 `/remote-ws`，对外即 `wss://hzhblog.com/remote-ws`（证书 SAN 为 `hzhblog.com`，请勿用 `www.` 前缀）。**不需要开放新的安全组端口，也不需要把端口转发给本机。**

> ICP 备案期间 80 端口会被阿里云拦截（`403 Server: Beaver / Non-compliance ICP Filing`）。443 通常不受影响；若本地网络对 443 的 TLS 握手被重置，客户端会弹窗提示改用明文 `ws://hzhblog.com:8080/remote-ws`，此时按「五、明文回退（8080）」在服务器上开放 8080 反代即可。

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
  https://hzhblog.com/remote-ws
```

返回 `101` 即表示反代与 `wss://` 已就绪。

## 四、客户端使用

1. 两端都下载 [Windows 预编译包](https://github.com/1996hui/hzh-remote/releases/download/v0.2.0/hzh-remote-windows-x64-v0.2.0.zip)（Ubuntu 按 README 源码编译）。
2. 首页「信令服务器地址」填 `wss://hzhblog.com/remote-ws` 并保存。
3. 被控端点「允许被控」查看 8 位本机 ID 与随机密钥（或设自定义密码）；控制端点「控制他人」，输入 ID + 密钥/密码连接。
4. 连接成功后即可看到远端画面、听到被控端系统声音并操作键鼠；控制端可随时切换分辨率 / 帧率 / 画质并点「应用画质」。

## 五、明文回退（8080）

当 `wss://` 握手被本地网络或代理拦截时，客户端弹窗提示切换到 `ws://hzhblog.com:8080/remote-ws`。服务器端需要：

```bash
sudo python3 add_nginx_ws8080.py   # 新增 8080 独立明文 server 块，反代 /remote-ws → 127.0.0.1:8787/ws
sudo nginx -t && sudo systemctl reload nginx
```

并在阿里云安全组放行 TCP **8080**。验证：

```bash
curl -s -o /dev/null -w "%{http_code}\n" --http1.1 \
  -H "Connection: Upgrade" -H "Upgrade: websocket" \
  -H "Sec-WebSocket-Version: 13" \
  -H "Sec-WebSocket-Key: x3JJHMbDL1EzLkh9GBhXDw==" \
  http://hzhblog.com:8080/remote-ws
```

注意：明文模式下画面、声音与键鼠指令不加密（认证握手仍为挑战-应答，密钥/密码不会明文传输），仅建议在备案期间或受信网络临时使用，备案通过后请切回 `wss://`。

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
