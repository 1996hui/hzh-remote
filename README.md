# Hzh Remote

单程序双角色的网页远程控制方案（A 方案）：**控制端与被控端集成在同一个程序里**，被控端常驻在线、支持多个控制端同时接入，通过挑战-应答认证后传输屏幕、系统声音与键鼠控制。

站点入口：https://1996hui.github.io/remote.html

## 当前进度

### 阶段 1（已可用）
- 被控端启动即注册到信令服务并保持在线（断线自动重连），显示固定的 **8 位本机 ID** 与 **8 位随机密钥**（每次启动或点“刷新密钥”变化）
- 控制端输入「本机 ID + 随机密钥 / 自定义密码」即可连接，支持**多个控制端同时在线**（1 对 1 / 多对 1 / 1 对多）
- 认证采用挑战-应答：`HMAC-SHA256(derivedKey, nonce)`，其中 `derivedKey = PBKDF2-HMAC-SHA256(password, salt, 120000)`；**信令服务器看不到密钥或密码**，连续 5 次认证失败锁定 60 秒
- 信令服务只转发注册、认证挑战与后续信号，可选 `wss://` TLS
- 双端 Qt 6 图形界面，Windows / Ubuntu 同一套代码

### 阶段 2（v0.2.0，Windows 已可用）
- **画面**：被控端 Windows GDI 采集 → libx264（ultrafast / zerolatency / CRF）编码 H.264 Annex-B → 经信令 `signal` 转发（base64，单条 >100 KB 自动分片，兼容信令服务 256 KB 消息上限）→ 控制端 FFmpeg 解码显示
- **画质可选**：控制端选择分辨率（1920×1080 / 1280×720 / 960×540 / 640×360）、帧率（8 / 12 / 18 / 24 / 30 fps）、画质（CRF 20 / 26 / 32），点「应用画质」即时生效（编码器热重建）；默认 960×540 @ 12fps
- **独立远程窗口**：连接成功后弹出单独窗口，顶部工具栏显示连接状态、端到端延迟（ping）、连接时长、画面分辨率/帧率/码率，支持「全屏 (F11) / 窗口化」切换，工具栏不遮挡画面；关闭窗口即断开
- **剪贴板（文本）**：远程窗口可「发送剪贴板」到被控端或「获取被控端剪贴板」到本机
- **弱网优化**：libx264 VBV 码率上限（按分辨率/帧率/CRF 自动计算）、1 秒关键帧间隔、发送积压 >48 KB 丢帧并等待下一关键帧；系统声音 G.711 μ-law 8bit（约 128 kbps）
- **键鼠控制**：控制端在远端画面内移动/点击/滚轮/按键 → 被控端 `SendInput` 注入（扫描码 + 扩展键，兼容 DirectInput / Raw Input 全屏游戏）；程序以管理员权限运行以绕过 UIPI 对游戏注入的拦截
- **功能键完整可用**：远程窗口处于前台时，通过低级键盘钩子把 Alt+Tab / Win / Esc / Shift / Ctrl 等全部按键发往被控端并抑制本地；正确处理「窗口内按下移出后松开」「窗口外按下移入后松开」，失焦自动释放按键与鼠标按键防止卡键
- **已保存设备**：记住连接过的设备 ID + 密钥/密码 + 备注别名，下次点击设备卡片直接连接；本机 ID 与本机自定义密码持久化，不随重启或改地址改变
- **系统声音**：被控端 WASAPI Loopback 采集默认播放设备 → swresample 转 16kHz 单声道 PCM16（40ms 帧）→ 控制端 `waveOut` 播放；无声卡/失败时降级不崩溃
- **明文回退**：`wss://` 连接失败（本地网络/代理拦截 TLS、备案期间等）时弹窗提示切换 `ws://host:8080/...` 明文重连；被控端与控制端均支持，认证握手仍为挑战-应答，密钥/密码不明文传输
- 媒体发送统一回主线程（避免跨线程操作 QWebSocket），视频积压 >3 帧、音频积压 >7 帧自动丢弃
- **日志**：每次启动写入一个日志文件（`%APPDATA%\Hzh\HzhRemote\logs\hzh-remote-YYYYMMDD-HHmmss.log`），记录配置、信令连接/断开与 socket 错误码、认证过程、采集/编码/音频初始化参数与 HRESULT、每 5 秒媒体与输入统计、Qt 警告；首页提供「打开日志目录」按钮

> 待做：文件传输、剪贴板、Wayland 支持、WebRTC 直连优化（当前媒体经信令服务器 JSON base64 转发，非 P2P）。

## 架构

```
被控端程序 (Windows/Ubuntu) ──WSS/WS 注册/挑战/信号──┐
                                                      ├─ 信令服务（Node.js，可部署在你的域名）
控制端程序 (Windows/Ubuntu) ──WSS/WS 查询/挑战/信号──┘
        │                                                  │
        └──── 当前：视频(H.264)/音频(PCM16)/键鼠 JSON 经信令转发 ────┘
              （后续：WebRTC 直连 + TURN 兜底）
```

## 环境要求

- 信令服务：Node.js 18+（`npm ci && npm start`），有公网 IP / 域名的服务器（如阿里云），建议用 nginx 反代并配置 TLS 证书（wss://）
- 客户端构建：Qt 6.8（Widgets + Network + WebSockets）、FFmpeg 8.x 开发库（avcodec / avutil / swscale / swresample）、C++17、CMake 3.24+、Ninja
- 客户端运行：Windows 10/11 x64（画面/声音/键鼠注入当前仅 Windows）；Ubuntu 可编译运行阶段 1 信令与认证部分

## 部署信令服务

在 `signaling/` 目录：

```bash
npm ci
PORT=8787 HOST=0.0.0.0 WS_PATH=/ws node server.mjs
# 或无依赖版（服务器无法访问 npm 时）：
PORT=8787 HOST=0.0.0.0 WS_PATH=/ws node server-standalone.mjs
```

HTTPS/WSS（推荐，用你的 `hzhblog.com` 证书）：

```bash
PORT=8787 TLS_CERT=/etc/letsencrypt/live/hzhblog.com/fullchain.pem \
  TLS_KEY=/etc/letsencrypt/live/hzhblog.com/privkey.pem \
  node server.mjs
```

nginx 反代示例（把 `wss://hzhblog.com/remote-ws` 指到本服务）：

```nginx
location = /remote-ws {
    proxy_pass http://127.0.0.1:8787/ws;
    proxy_http_version 1.1;
    proxy_set_header Upgrade $http_upgrade;
    proxy_set_header Connection "upgrade";
    proxy_set_header Host $host;
    proxy_read_timeout 3600s;
    proxy_send_timeout 3600s;
}
```

明文回退（`ws://hzhblog.com:8080/remote-ws`）：使用 `deploy/add_nginx_ws8080.py` 新增 8080 独立明文 server 块，并在安全组放行 TCP 8080。详见 `deploy/DEPLOY.md`。

可选环境变量：`MAX_CONTROLLERS`（默认 8，单被控端最大控制端数）、`MAX_PENDING_PER_IP`、`CONNECT_LIMIT_PER_IP`（每 IP 每分钟连接请求上限）。

健康检查：`GET http://host:8787/health` 返回 `{"ok":true,"hosts":N,"sessions":M,...}`。

## 构建客户端

Windows（MinGW + Qt 6.8.3，设置 `QT_ROOT` / `MINGW_ROOT` / `FFMPEG_ROOT` 后）：

```powershell
cmake -S client -B client/build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="$env:QT_ROOT" `
  -DCMAKE_C_COMPILER="$env:MINGW_ROOT/bin/gcc.exe" `
  -DCMAKE_CXX_COMPILER="$env:MINGW_ROOT/bin/g++.exe"
cmake --build client/build -j
windeployqt --release --no-translations --compiler-runtime --dir client/build client/build/hzh-remote.exe
```

Linux（阶段 1 可用；画面/声音/键鼠注入待接入）：

```bash
sudo apt install qt6-base-dev qt6-websockets-dev libavcodec-dev libavutil-dev libswscale-dev libswresample-dev cmake ninja-build
cmake -S client -B client/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build client/build -j
```

## 测试

```bash
# 信令协议测试（自动起停服务）
cd signaling && npm test

# 客户端核心测试 / 媒体测试 / 音频测试
./client/build/core_test
./client/build/media_test     # GDI 采集 → libx264 编码 → FFmpeg 解码，检查能解出图像
./client/build/audio_test     # WASAPI Loopback 采集 + waveOut 播放冒烟

# 端到端集成测试（需先启动信令服务）
node signaling/server-standalone.mjs &
HZH_TEST_WS=ws://127.0.0.1:8787/ws ./client/build/integration_test
```

集成测试覆盖：被控端注册、8 位密钥生成、密钥/密码认证、多控制端、双向信令转发、错误密钥/密码拒绝、控制端与被控端断线通知。
媒体测试实测：`captured=24 decoded=23 sawImage=1`（720p@12fps 2 秒）；音频测试实测 2 秒采集 50 帧（40ms/帧）。

## 使用

1. 被控端运行程序，在首页「信令服务器地址」填入 `wss://hzhblog.com/remote-ws` 并保存；程序启动即在线，首页显示本机 ID 与认证方式。
2. 点「允许被控」查看本机 ID（8 位，固定）与当前随机密钥，或切换到「自定义密码」并保存密码。
3. 控制端在另一台机器运行同一程序，点「控制他人」，输入本机 ID + 密钥/密码，点「连接」。
4. 连接成功后控制端显示远端画面并播放被控端系统声音；在画面内移动/点击/滚轮/键盘即可操作被控端。
5. 控制端顶部可随时调整分辨率 / 帧率 / 画质并点「应用画质」。
6. 若 `wss://` 连接失败会弹窗提示切换明文 `ws://host:8080/...`；同意后自动保存并重连。

## 安全说明

- 密码/密钥只在两端参与 HMAC 计算，信令服务器仅转发 nonce 与 proof，不保存任何凭据
- 被控端本地只存 `salt + PBKDF2 校验值`（不存明文密码）
- 连续 5 次认证失败锁定 60 秒；信令服务按 IP 限流
- 生产环境务必使用 `wss://` + 强密码；随机密钥每次启动变化，适合临时授权
- 明文模式（`ws://`）下媒体流与键鼠指令未加密，仅建议备案期间或受信网络临时使用
- 当前不含无人值守后门，也没有被控端本机弹窗确认（按需求）

## 目录结构

```
hzh-remote/
├─ signaling/
│  ├─ server.mjs                # WebSocket 信令服务（依赖 ws）
│  ├─ server-standalone.mjs     # 零依赖信令服务
│  ├─ package.json
│  └─ test/protocol.test.mjs    # 信令协议测试
├─ client/
│  ├─ CMakeLists.txt
│  ├─ CMakePresets.json
│  ├─ src/                      # Qt 双端程序（采集/解码/音频/键鼠/UI）
│  ├─ tests/                    # core_test / integration_test / media_test / audio_test
│  └─ dist/                     # Windows 预编译包目录
├─ deploy/                      # install.sh / DEPLOY.md / nginx 反代脚本
└─ .github/workflows/ci.yml
```
