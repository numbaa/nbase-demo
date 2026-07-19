# nbase-demo

C++ / C# 混合工程，基于 VS2022 构建。

## 架构

```
nbase-app.exe (C++, Win32 GUI)
  ├── Main Thread: Win32 调试窗口 (ListBox 日志)
  ├── libuv Thread: 网络事件循环
  │   ├── NamedPipeServer ──── 命名管道 ──── nbase-client.exe (C# WPF)
  │   ├── HttpClient (HTTP/HTTPS via libcurl + mbedTLS)
  │   └── WsClient (WSS via libcurl WebSocket API)
  └── 自动启动 C# WPF 客户端
```

## 依赖

| 库 | 版本 | 用途 |
|---|---|---|
| libuv | v1.48.0 | 事件循环 + 命名管道 |
| mbedTLS | v2.28.8 LTS | TLS 加密 |
| libcurl | curl-8_10_1 | HTTP/HTTPS + WebSocket |
| nlohmann/json | v3.11.3 | JSON 解析 (header-only) |

所有依赖以静态库（/MT, /MTd）链接，预编译到 `thirdparty/` 目录。

## 构建步骤

### 1. 编译第三方依赖库

```powershell
# Release
cd scripts
.\fetch_and_build.ps1 -Configuration Release

# Debug
.\fetch_and_build.ps1 -Configuration Debug
```

需求：CMake 3.16+, Git, Visual Studio 2022

### 2. 打开解决方案

在 VS2022 中打开 `nbase-demo.sln`。

### 3. 构建

选择配置 (Debug/Release) + 平台 (x64)，生成解决方案。

构建顺序：
1. `nbase-app` (C++ 主程序)
2. `nbase-client` (C# WPF)

### 4. 运行

直接运行 `nbase-app.exe`：
- 主窗口自动打开
- libuv 线程启动，命名管道监听开始
- 自动拉起 `nbase-client.exe` (WPF)
- 两个进程通过 JSON-RPC 2.0 通信

## 项目结构

```
nbase-demo/
├── nbase-demo.sln
├── README.md
├── scripts/
│   ├── fetch_and_build.ps1    # 总控构建脚本
│   ├── build_mbedtls.ps1
│   ├── build_libuv.ps1
│   └── build_libcurl.ps1
├── thirdparty/
│   ├── libuv/{include,lib/{debug,release}}/
│   ├── mbedtls/{include,lib/{debug,release}}/
│   ├── libcurl/{include,lib/{debug,release}}/
│   └── nlohmann/include/
├── src/
│   ├── nbase-app/             # C++ 主程序 (Win32 GUI + libuv 网络)
│   │   ├── main.cpp           # WinMain 入口
│   │   ├── app_window         # Win32 调试窗口
│   │   ├── app_controller     # 应用控制器 (线程协调)
│   │   ├── jsonrpc_protocol   # JSON-RPC 2.0 + 4字节帧
│   │   ├── named_pipe_server  # 命名管道服务端
│   │   ├── named_pipe_client  # 命名管道客户端
│   │   ├── http_client        # HTTP/HTTPS 客户端
│   │   ├── ws_client          # WSS 客户端
│   │   ├── uv_curl_integration # libuv ↔ libcurl 桥接
│   │   └── log_queue          # 线程安全日志队列
│   └── nbase-client/          # C# WPF 客户端
│       ├── App.xaml.cs        # 命令行解析
│       ├── MainWindow.xaml    # 主界面
│       ├── MainWindow.xaml.cs # 界面逻辑
│       └── PipeRpcClient.cs   # 命名管道 JSON-RPC 客户端
└── bin/ 和 obj/               # 构建输出
```

## 命名管道协议

- 帧格式：4 字节大端长度前缀 + UTF-8 JSON
- 协议：JSON-RPC 2.0
- 支持双向请求/响应/通知

## JSON-RPC 方法

### C# → C++ (C# 发起请求)

| 方法 | 参数 | 说明 |
|------|------|------|
| `http.request` | `{url, method, body?}` | 发起 HTTP 请求 |
| `ws.connect` | `{url}` | 连接 WebSocket |
| `ws.send` | `{message}` | 发送 WS 消息 |
| `ws.disconnect` | `{}` | 断开 WS |
| `get_status` | `{}` | 查询服务器状态 |

### C++ → C# (服务端推送)

| 方法 | 参数 | 说明 |
|------|------|------|
| `log.message` | `{message}` | 推送日志到客户端 |

## 技术说明

- 所有 C++ 代码使用 C++17 标准
- 静态链接 CRT (`/MT` Release, `/MTd` Debug)
- C# 目标框架：.NET Framework 4.8
- x64 平台
