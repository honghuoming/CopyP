# CopyP 设计文档

## 目标

一个 Windows 平台的剪贴板历史工具，强调：

- **内存占用小**：常驻 ≤ 10 MB（仅 Win32 + GDI，不引入 Qt/Electron/.NET）。
- **响应快**：按下全局热键到弹窗显示 < 50 ms；粘贴 < 30 ms。
- **UI 简洁**：单窗口列表 + 搜索框 + 顶部标签过滤，自绘风格。
- **零外部运行时依赖**：静态 CRT，单一 EXE 即可分发。

## 技术选型

| 关注点      | 选择                                | 原因                                           |
| ----------- | ----------------------------------- | ---------------------------------------------- |
| 语言/标准   | C++17                               | 足够现代，编译器要求低                         |
| 构建        | CMake ≥ 3.20（VS 2022 / Ninja）     | 跨编译器（MSVC / MinGW）                       |
| GUI         | Win32 API + GDI                     | 无运行时依赖，启动 <100 ms，常驻内存最低        |
| 字体绘制    | GDI `DrawTextW` + ClearType         | 系统原生中文渲染                                |
| 持久化      | 自定义 append-only 二进制日志        | O(1) 追加、无外部依赖；tag 修改也走追加         |
| 索引/搜索   | 内存 `std::deque<ClipItem>` 顺扫    | 1000 条以下顺序匹配 < 1 ms                      |
| 全局热键    | `RegisterHotKey`（默认 Alt+V）      | 内核分派，无键盘钩子                            |
| 监听剪贴板  | `AddClipboardFormatListener`        | 取代旧的 `SetClipboardViewer` 链                |
| 模拟粘贴    | `SendInput` 发送 Ctrl+V             | 比 `keybd_event` 更可靠                          |
| 自启动      | HKCU\…\Run 注册表项                 | 不需要管理员权限，无服务/计划任务依赖          |
| 单实例      | 命名 mutex + `FindWindowW`          | 第二次启动时把热键消息转发给已有实例            |

不使用 SQLite：1000 条以内 deque + 顺扫性能足够，去掉外部依赖能让 release 二进制压到 ~300 KB；静态 CRT 也是有意为之。

## 进程与线程模型

单进程；UI 线程跑消息循环，磁盘 I/O 一条独立后台线程：

```
                  ┌──────────── UI 线程 (message loop) ─────────────┐
                  │                                                  │
WM_CLIPBOARDUPDATE│                                                  │
  ─────────────► ClipboardMonitor ──► HistoryStore.Add()  ─┐         │
                  │                                         │ 入队    │
WM_HOTKEY         │                                         ▼         │
  ─────────────► App.OnHotkey() ──► MainWindow.Show()  write_q_       │
                  │                                         │         │
                  │            键盘 / 鼠标                  │         │
                  │              MainWindow ──► Paster.Paste(item)    │
                  └──────────────────────────────────────────│────────┘
                                                             │
                                  ┌────── Writer 线程 ───────┘
                                  │  wcv_.wait → 取队列 →
                                  │  ofstream::app 追加 / RewriteAll
                                  └──────────────────────────
```

并发约定（**这是必须遵守的硬约束**）：

- 所有剪贴板/Win32/UI 调用都在 UI 线程。
- 唯一的后台线程是 `HistoryStore::WriterLoop`，**只**做磁盘写。
- `items_` 受 `mu_` 保护；`write_q_ / want_compact_ / stop_` 受 `wmu_ / wcv_` 保护。**绝不**在 writer 线程读写 `items_` 不持锁。
- `ClipboardMonitor` 在 `Paster::Set*` 之前要 `SetSuppressed(true)`，否则会自激写入 → 自己的写又被监听 → 无限增长。

## 模块划分

```
src/
├── main.cpp                # WinMain；single-instance mutex；DPI bootstrap；
│                             二次启动通过 PostMessage(WM_HOTKEY, 0x4350) 唤起
├── App.{h,cpp}             # 协调器：拼装 monitor → store → window；
│                             SetWindowSubclass 拦截 WM_CLIPBOARDUPDATE /
│                             WM_HOTKEY / WM_APP+1 (refresh) / WM_APP+2 (tray)
├── core/
│   ├── ClipItem.h          # POD：id / kind / ts / preview / payload / source_app / tags[]
│   ├── HistoryStore.{h,cpp}# 内存 deque + 异步追加日志 + 启动时 replay；
│   │                         tag 增删走"追加新记录"，不重写文件
│   ├── TagStore.{h,cpp}    # 用户标签：id ↔ name ↔ color，独立 ini
│   └── Settings.{h,cpp}    # 配置 + INI-style 持久化 + 自启注册表读写
├── platform/
│   ├── ClipboardMonitor.{h,cpp}  # AddClipboardFormatListener；自写抑制；
│   │                               文本 + CF_DIB 图像捕获
│   ├── HotkeyManager.{h,cpp}     # RegisterHotKey；id = 0x4350 ('CP')
│   └── Paster.{h,cpp}            # SetClipboardData + SendInput Ctrl+V
├── ui/
│   ├── MainWindow.{h,cpp}        # 弹窗 + 搜索 + 标签栏 + 自绘列表
│   ├── SettingsWindow.{h,cpp}    # 设置对话框（热键/保留/最大/窗口尺寸/自启）
│   └── Theme.h                   # 颜色/字号常量
└── util/
    ├── Utf.{h,cpp}               # UTF-8/UTF-16 互转、忽略大小写匹配
    └── Time.{h,cpp}              # "刚刚 / 17 分钟前 / 昨天" 渲染
```

资源：`res/app.rc` 嵌入 manifest（comctl v6、PerMonitorV2 DPI、UTF-8 active code page）和 `IDI_APP` 图标。

## 数据结构

```cpp
enum class ClipKind : uint8_t { Text = 0, Image = 1, Files = 2 };

struct ClipItem {
    uint64_t              id;          // 单调递增；同 id 多次出现表示 tag 更新
    ClipKind              kind;
    uint64_t              timestamp;   // unix ms
    std::wstring          preview;     // 列表显示，UTF-16，截到 200 字
    std::string           payload;     // Text: UTF-8 全文；Image: BMP/DIB 字节流
    std::wstring          source_app;  // 来源进程 exe basename（图标用）
    std::vector<uint32_t> tags;        // 用户标签 id 列表
};
```

> 历史上有过 `bool starred`，已被 tags 取代；磁盘格式 v1 仍带 starred 字节，被读取时丢弃，下次 compact 时落地为 v2。

## 持久化格式

`%APPDATA%\CopyP\` 下：

| 文件          | 内容                           |
| ------------- | ------------------------------ |
| `config.ini`  | 标量设置（key=value，每行一项） |
| `history.log` | 剪贴历史，二进制 append-only    |
| `tags.ini`    | 用户标签：id / 名称 / 颜色      |

### history.log 二进制布局

文件首 4 字节为 magic：

| Magic        | 版本 | 记录尾部                                     |
| ------------ | ---- | -------------------------------------------- |
| `0x434F5050` | v1   | `... [u8 starred] ...`（无 tags）            |
| `0x434F5051` | v2   | `... [u8 tag_cnt][u32 tag_id]*tag_cnt`       |

之后循环：

```
[u32 record_len]
[u64 id]
[u8  kind]
[u64 timestamp_ms]
[u16 preview_len][preview UTF-16 LE × preview_len]
[u32 payload_len][payload bytes × payload_len]
[u8  src_len][src UTF-8 × src_len]
[u8  tag_cnt][u32 tag_id × tag_cnt]   // v2 only
```

字节序：小端（与 x64 Windows 一致，无显式转换）。

### Load 语义

- 整文件读入内存 → 顺序解码 → `push_front` 进 deque（最新在前）。
- 同 id 多次出现时**保留最后一条**（即磁盘上最后写入的版本）；这是 tag 更新走追加而非重写的前提。
- v1 文件读完后置 `want_compact_`，下个 writer 周期以 v2 magic 重写。
- **Load 不调用 `EnforceLimit()`**：完全保真加载，避免在 `max_history` 较小时被静默裁剪到磁盘。

### 写入策略

- 普通 Add / tag 改动：入队，writer 线程以 `ios::app` 追加。
- Remove / Clear / 老版本迁移：置 `want_compact_`，writer 线程走 `RewriteAll` —— 写到 `history.log.tmp`，再 `std::filesystem::rename` 原子替换。

> **Magic header 写入**：以 `std::filesystem::file_size` 判定是否需要写 magic（< 4 字节即视为新文件）。**不**用 `ofstream::tellp()` ——MSVC 在 `ios::binary | ios::app` 下对刚创建的空文件返回 -1，曾导致首条记录前漏写 magic、下次启动 Load 校验失败把整个文件丢弃。这是已修复的回归，新增分支务必沿用 `file_size` 路径。

## Settings

`config.ini` 字段（全部为 `uint32_t`，缺失则用默认值）：

| Key             | 默认            | 说明                                    |
| --------------- | --------------- | --------------------------------------- |
| `max_history`   | 0               | 0 = 无限；带 tag 的项不计入裁剪           |
| `retention_days`| 0               | 0 = 永久；按 timestamp 老化，带 tag 项免删 |
| `paste_mode`    | 0 (AutoPaste)   | 1 = CopyOnly                             |
| `paste_fmt`     | 0 (PlainText)   | 1 = KeepFormat                           |
| `hotkey_mods`   | 0x0001 (Alt)    | RegisterHotKey 的 MOD_*                 |
| `hotkey_vk`     | 0x56 ('V')      |                                          |
| `tab_prev_*`    | Alt+Left        | 弹窗内切换上一个 tag                     |
| `tab_next_*`    | Alt+Right       | 弹窗内切换下一个 tag                     |
| `window_width`  | 720             |                                          |
| `window_height` | 520             |                                          |
| `autostart`     | 0               | 1 = 写入 HKCU\…\Run 中名为 `CopyP` 的项   |

启动时 `LoadSettings` 后会用 `IsAutostartEnabled()` 与注册表对账，覆盖 `autostart` —— 防止用户用任务管理器/msconfig 关掉之后设置文件依然显示开启。

### 自启动实现

- 注册表路径：`HKCU\Software\Microsoft\Windows\CurrentVersion\Run`，值名 `CopyP`，值是当前 EXE 的全路径（带引号防空格）。
- 用 `HKCU` 不用 `HKLM`：避免 UAC，不需要管理员，不污染其他用户。
- `ApplyAutostart(false)` 时 `RegDeleteValueW`，找不到值视为成功。

## UI 细节

- 主窗口：720×520（DPI-aware），无标题栏，`WS_POPUP | WS_EX_TOOLWINDOW`；显示时 `SetForegroundWindow` + 把搜索框聚焦。
- 顶部 36 px：放大镜图标 + Edit 控件作为搜索框（实时过滤）。
- 标签行 32 px：自绘按钮（全部 / 文本 / 图片 / 应用 / 用户标签…）；`Alt+←/→` 切换。
- 列表：自绘虚拟列表，每行 ~56 px。
  - 左：来源 App 16×16 图标（`SHGetFileInfo` 缓存）。
  - 中：preview 单行省略号；当 kind=Image 时显示尺寸占位。
  - 右：相对时间、tag 圆点、hover 时浮出删除/标签按钮。
- 底部 32 px：快捷键提示。
- 失焦自动隐藏（`WM_KILLFOCUS`），仅 `ShowWindow(SW_HIDE)`，下次显示零成本。
- 托盘图标：左键 = 显示历史（等同热键），右键 = 弹出菜单（显示 / 设置 / 退出）。

## 快捷键

| 键           | 行为                          |
| ------------ | ----------------------------- |
| Alt+V (全局) | 显示窗口，焦点在搜索框         |
| Alt+Shift+V  | Alt+V 占用时的回退（运行时决定）|
| ↑ / ↓        | 选择上一项 / 下一项           |
| Enter        | 粘贴选中项到上一个前台窗口     |
| Esc          | 隐藏窗口                      |
| Delete       | 删除选中项                    |
| Alt+←/→      | 切换 tag 标签                 |

## 粘贴流程

1. 收到 `WM_HOTKEY` → `OnHotkey()`：
   - 记录 `prev_foreground_ = GetForegroundWindow()`。
   - 跨进程 `AttachThreadInput` 一下，用 `GetGUIThreadInfo` 取真正聚焦的子控件 `prev_focus_`（例如 Explorer 地址栏的 Edit），用完立刻 detach。失败回退到 `GetFocus()`。
2. 用户 Enter：
   - `ClipboardMonitor::SetSuppressed(true)` → `SetClipboardData(...)` 写入选中项原始内容。
   - 若 `paste_mode == AutoPaste`：`Paster::PasteInto(prev_foreground_, prev_focus_)` 用 `SendInput` 发 Ctrl+V。
   - 写入完成后清抑制。
3. 隐藏主窗口（同 `WM_CLOSE` 行为）。

## 性能预算

| 项                     | 预算       |
| ---------------------- | ---------- |
| 启动到可弹出           | < 150 ms   |
| 热键 → 窗口可见        | < 50 ms    |
| 1000 条全列表绘制      | < 8 ms     |
| 搜索过滤（1000 条）    | < 1 ms     |
| 常驻物理内存           | < 10 MB    |
| Release 二进制         | < 1 MB     |

跨过这些预算前，先剖析瓶颈再考虑加依赖。引入 SQLite / fmt / spdlog / Qt 等需在本文档先论证 deque + GDI 不够用。

## 已知缺口（有意为之，不算 bug）

- 文件类剪贴板（CF_HDROP）未捕获 —— 暂只支持文本与 CF_DIB 图像；图像缩略图缓存仍是 TODO。
- "应用" 标签当前等同 "全部" —— source-app 分组未实现。
- 设置项重命名/删除会破坏 ini 兼容性，迁移路径靠"缺失键就用默认值"被动兜底。

## 后续扩展

- 文件剪贴板（CF_HDROP）+ 拖放回写。
- 图像缩略图缓存（避免列表绘制时反复解 DIB）。
- AI 标签页（本地或远程模型对长文本生成摘要/翻译）。
- 多语言 i18n（资源字符串表）。
