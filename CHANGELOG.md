## [0.1.1] - 2026-12-28
- 随包补齐 OpenSSL 3 DLL（libssl-3-x64 / libcrypto-3-x64），修复 wss:// 连接失败
- 控制端连接前自动同步首页信令地址，无需手动点保存
- 被控端与控制端显示真实的信令 socket 错误原因
- 新增零依赖信令服务 server-standalone.mjs 与部署脚本 deploy/

# Changelog

All notable changes to Hzh Remote are documented in this file.

## [0.1.0] - 2026-12-28
- 阶段 1：信令服务（Node.js + ws），支持端口 / WS 路径 / TLS 配置、被控端常驻注册、自动重连、多控制端会话、按 IP 限流与 `/health`
- 挑战-应答认证：`HMAC-SHA256(PBKDF2(password, salt, 120000), nonce)`，信令服务器不接触密钥/密码；连续 5 次失败锁定 60 秒
- 双端 Qt 6 图形界面：固定 8 位本机 ID、每次启动随机生成的 8 位密钥（可刷新）、自定义密码模式、已连接控制端列表与事件日志
- 信令协议测试、客户端核心测试、端到端集成测试与 GitHub Actions CI
