# Hzh Remote

单程序双角色的网页远程控制方案（A 方案）：**控制端与被控端集成在同一个程序里**，被控端常驻在线、支持多个控制端同时接入，通过一次性密码挑战认证，WebRTC 加密直连传输屏幕与键鼠（视频/输入模块开发中，当前为阶段 1：注册 + 认证 + 信令通道）。

站点入口：https://1996hui.github.io/remote.html

## 当前进度（阶段 1，已可用）

- 被控端启动即注册到信令服务并保持在线（断线自动重连），显示固定的 **8 位本机 ID** 与 **8 位随机密钥**（每次启动或点“刷新密钥”变化）
- 控制端输入「本机 ID + 随机密钥 / 自定义密码」即可连接，支持**多个控制端同时在线**
- 认证采用挑战-应答：`HMAC-SHA256(derivedKey, nonce)`，其中 `derivedKey = PBKDF2-HMAC-SHA256(password, salt, 120000)`；**信令服务器看不到密钥或密码**，连续 5 次认证失败锁定 60 秒
- 信令服务只转发注册、认证挑战与 WebRTC SDP/ICE，可选 `wss://` TLS；媒体与控制流在认证后由两端 WebRTC 直连（NAT 穿透失败走 TURN）
- 双端 Qt 6 图形界面，Windows / Ubuntu 同一套代码

> 阶段 2 将接入屏幕采集（Windows DXGI / Ubuntu X11 + Wayland）、H.264 编解码、键鼠注入（SendInput / XTest / uinput）；文件传输、剪贴板、音频后续再做。

## 架构

```
被控端程序 (Windows/Ubuntu) ──WSS 注册/挑战/SDP-ICE──┐
                                                       ├─ 信令服务（Node.js + ws，可部署在你的域名）
控制端程序 (Windows/Ubuntu) ──WSS 查询/挑战/SDP-ICE──┘
        │                                                   │
        └──────── WebRTC 直连：H.264 视频 + DataChannel 键鼠 ─┘
              （对称 NAT 时经 TURN 中继兜底）
```

## 环境要求

- 信令服务：Node.js 18+（`npm ci && npm start`），有公网 IP / 域名的服务器（如阿里云），建议用 nginx 反代并配置 TLS 证书（wss://）
- 客户端构建：Qt 6.8（Widgets + Network + WebSockets）、C++17、CMake 3.24+、Ninja
- 客户端运行：Windows 10/11 x64、Ubuntu 22.04/24.04 x64

## 部署信令服务

在 `signaling/` 目录：

```bash
npm ci
PORT=8787 HOST=0.0.0.0 WS_PATH=/ws node server.mjs
```

HTTPS/WSS（推荐，用你的 `www.hzhblog.com` 证书）：

```bash
PORT=8787 TLS_CERT=/etc/letsencrypt/live/www.hzhblog.com/fullchain.pem \
  TLS_KEY=/etc/letsencrypt/live/www.hzhblog.com/privkey.pem \
  node server.mjs
```

nginx 反代示例（把 `wss://www.hzhblog.com/remote-ws` 指到本服务）：

```nginx
location /remote-ws {
    proxy_pass http://127.0.0.1:8787/ws;
    proxy_http_version 1.1;
    proxy_set_header Upgrade $http_upgrade;
    proxy_set_header Connection "upgrade";
    proxy_set_header X-Real-IP $remote_addr;
}
```

可选环境变量：`MAX_CONTROLLERS`（默认 8，单被控端最大控制端数）、`MAX_PENDING_PER_IP`、`CONNECT_LIMIT_PER_IP`（每 IP 每分钟连接请求上限）。

健康检查：`GET http://host:8787/health` 返回 `{"ok":true,"hosts":N,"sessions":M,...}`。

## 构建客户端

Windows（MinGW + Qt 6.8.3，设置 `QT_ROOT` / `MINGW_ROOT` 后）：

```powershell
cmake -S client -B client/build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="$env:QT_ROOT" `
  -DCMAKE_C_COMPILER="$env:MINGW_ROOT/bin/gcc.exe" `
  -DCMAKE_CXX_COMPILER="$env:MINGW_ROOT/bin/g++.exe"
cmake --build client/build -j
windeployqt --release --no-translations --compiler-runtime --dir client/build client/build/hzh-remote.exe
```

Linux：

```bash
sudo apt install qt6-base-dev qt6-websockets-dev cmake ninja-build
cmake -S client -B client/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build client/build -j
```

## 测试

```bash
# 信令协议测试（自动起停服务）
cd signaling && npm test

# 客户端核心测试 + 集成测试（需先启动信令服务）
./client/build/core_test
node signaling/server.mjs &
HZH_TEST_WS=ws://127.0.0.1:8787/ws ./client/build/integration_test
```

集成测试覆盖：被控端注册、8 位密钥生成、密钥/密码认证、多控制端、双向信令转发、错误密钥/密码拒绝、控制端与被控端断线通知。

## 使用

1. 被控端运行程序，在首页「信令服务器地址」填入 `wss://www.hzhblog.com/remote-ws` 并保存；程序启动即在线，首页显示本机 ID 与认证方式。
2. 点「允许被控」查看本机 ID（8 位，固定）与当前随机密钥，或切换到「自定义密码」并保存密码。
3. 控制端在另一台机器运行同一程序，点「控制他人」，输入本机 ID + 密钥/密码，点「连接」。
4. 阶段 1 连接成功后建立的是已认证的信令通道；屏幕与键鼠将在阶段 2 接入。

## 安全说明

- 密码/密钥只在两端参与 HMAC 计算，信令服务器仅转发 nonce 与 proof，不保存任何凭据
- 被控端本地只存 `salt + PBKDF2 校验值`（不存明文密码）
- 连续 5 次认证失败锁定 60 秒；信令服务按 IP 限流
- 生产环境务必使用 `wss://` + 强密码；随机密钥每次启动变化，适合临时授权
- 当前不含无人值守后门，也没有被控端本机弹窗确认（按需求）

## 目录结构

```
hzh-remote/
├─ signaling/
│  ├─ server.mjs                # WebSocket 信令服务
│  ├─ package.json
│  └─ test/protocol.test.mjs    # 信令协议测试
├─ client/
│  ├─ CMakeLists.txt
│  ├─ CMakePresets.json
│  ├─ src/                      # Qt 双端程序
│  └─ tests/
│     ├─ core_test.cpp          # 哈希/密钥测试
│     └─ integration_test.cpp   # 端到端连接测试
└─ .github/workflows/ci.yml
```
