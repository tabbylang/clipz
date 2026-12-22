# ClipZ —— 跨平台剪贴板历史管理器（Windows / macOS）

ClipZ 是一个常驻系统托盘的剪贴板历史工具：后台监视系统剪贴板，把每一次复制的**文本 / 图片 / 文件列表 / 富文本**连同**时间与来源窗口**存入本地 SQLite；用全局热键随时呼出面板，搜索、选中、一键回填到剪贴板，回到原应用即可粘贴。

- **语言 / 运行时**：[Tabby](https://github.com/tabbylang)（三段式工具链 `cl` / `mk` / `vm`，统一驱动器 `tabby`）。
- **平台**：Windows 10/11 x64、macOS（Apple Silicon 已验证）。
- **架构**：平台中立契约层——上层模块只依赖前端 `clip.tb`，由后端插件（Windows `winclip.dll` / macOS `macclip.dylib`）导出统一的 `clipz_*` 符号（ABI v1）实现真正的系统调用。详见 [`docs/设计文档.md`](docs/设计文档.md)。

---

## 功能特性

| 编号 | 功能 | 说明 |
|------|------|------|
| F1 | 记录剪贴板历史 | 后台轮询监视，内容变化即入库 |
| F2 | 内容 / 时间 / 来源窗口 | 每条记录附带复制发生时的来源窗口标题与进程名 |
| F3 | 本地存储 | SQLite 落在用户目录 `~/.clipz/data/clipz.db`，图片落 `~/.clipz/data/blobs/` |
| F4 / F5 | 内容搜索 / 窗口搜索 | 按剪贴板文本或来源窗口标题子串检索，范围可切换「全部 / 内容 / 窗口」；也支持 `time:YYYY-MM-DD`、日期范围和 `today`/`yesterday` 时间搜索 |
| F6 / F7 | 单条删除 / 一键清空 | 单条删除走列表右键菜单或 `Delete` 键；清空带二次确认对话框 |
| F8 | 全局热键呼出 | 默认 `Ctrl+Shift+C`，任意前台应用下都能唤起（不使用系统保留的 Win+C） |
| F9 | 点击回填 | 单击 / 回车把记录写回系统剪贴板，随即可粘贴 |
| — | 非文本格式 | 图片（缩略图 + 内容寻址落盘）、文件列表、富文本（按纯文本采集并标注类型） |
| — | 单实例 | 已有实例运行时新实例自动退出（命名 mutex / flock） |
| — | 容量淘汰 | 超过 `max_items` 自动淘汰最旧记录 |

---

## 快捷键

### 全局热键（在任意应用前台均生效）

| 按键 | 作用 |
|------|------|
| `Ctrl + Shift + C` | 呼出 / 隐藏面板（主热键，可配置） |
| `Ctrl + Alt + V` | 回退热键——主热键被占用或注册失败时自动启用 |

> **macOS 注意**：默认组合里的 `Ctrl` 是 **⌃ Control 键，不是 ⌘ Command**。若想用更符合 mac 习惯的 `⌘⇧C`，在 `clipz.cfg` 里写 `hotkey=cmd+shift+c` 即可（后端支持 `cmd` / `command` / `win` → ⌘、`ctrl` / `control` → ⌃、`alt` / `option` → ⌥、`shift` → ⇧，主键为单个字符）。

### 系统托盘

| 操作 | 作用 |
|------|------|
| 左键单击 / 双击图标 | 打开面板 |
| 右键图标 | 弹出菜单：**打开面板** / **退出**（菜单退出直接退出，不弹确认） |

### 面板内键盘 / 鼠标

| 操作 | 作用 |
|------|------|
| 直接输入文字 | 实时搜索（防抖约 150 ms） |
| 切换「全部 / 内容 / 窗口」单选 | 改变搜索范围并立即重查 |
| **单击**条目 | 直接把该条设置为剪贴板并隐藏面板 |
| `↑` `↓` 方向键 | **仅选中**记录（不回填） |
| `Enter`（焦点在列表） | 把选中条目回填到剪贴板并隐藏面板 |
| `Enter`（焦点在搜索框） | 立即搜索并回填**第一条**（最相关）结果 |
| **右键**条目 | 选中该条并弹出菜单：**删除** |
| `Delete` | 删除选中记录 |
| `Esc` | 隐藏面板（程序继续常驻托盘） |
| 关闭窗口 `×` | 隐藏面板（**非**退出） |
| 「清空」按钮 | 清空全部历史（弹确认框，框内 `Enter` = 确认） |
| 「退出」按钮 | 弹确认框，确认后退出程序（框内 `Enter` = 退出，取消则继续常驻） |

面板底部状态条实时显示：`热键：<实际生效组合>   记录：<总数>   单击·Enter 设置剪贴板 / 右键·Delete 删除`。当主热键被占用而回退生效时，显示为 `Ctrl+Alt+V（Ctrl+Shift+C 被占用）`；两者都失败时显示 `(无可用热键)`。

---

## 使用方法

### 1. 环境依赖

- **Tabby 运行时 / 工具链**：提供 `tabby` 驱动器（Windows 为 `tabby.exe`）及标准插件 `gui`、`sqlite`。将 `tabby` 所在目录加入 `PATH`，或用完整路径调用。
- **后端插件已随仓库预编译**：`plugins/winclip.dll`（Windows）、`plugins/macclip.dylib`（macOS）。运行时 `clip.tb` 按平台自动探测加载，**无需自行编译**即可使用（如需从源码重建见下文）。

### 2. 运行

在项目根目录执行（增量编译并启动）：

```bash
tabby run main.manifest
```

或直接运行已打包的产物：

```bash
tabby run clipz_com.tabby_0.1.t
```

启动后程序常驻系统托盘，面板初始隐藏。按 **全局热键** 或点 **托盘图标** 呼出面板；用「退出」按钮或托盘菜单「退出」结束程序。

### 3. 打包

**普通 `.t` 包**（目标机需已安装 Tabby 运行时）：

```bash
tabby build main.manifest      # 增量编译 + 打包，产出 clipz_com.tabby_0.1.t
```

**单文件可执行程序**（目标机无需安装 Tabby）——用标准库 `bundle` 把 `.t`、动态 dep、原生插件与目标平台的 vm 拼成一个可执行文件，并以 `windowless` 模式打包（ClipZ 是 GUI 托盘程序，双击不弹终端窗口）：

```bash
tabby run build_bundle.tb
```

产出：

| 产物 | 目标平台 | 说明 |
|------|----------|------|
| `dist/clipz-windows-x64.exe` | Windows x64 | 单个 exe，PE Subsystem 已打成 GUI（双击无黑窗）；目标机需 VC++ 可再发行组件（与工具链要求一致） |
| `dist/ClipZ.app` | macOS Apple Silicon | `.app` bundle（单文件镜像在 `Contents/MacOS/ClipZ`，含 `Info.plist` / `PkgInfo`）；分发前须在 Mac 上重签名（见下） |

`windowless` 在两个平台的做法不同：Windows 把 vm 运行时 PE 头的 `Subsystem` 从 `WINDOWS_CUI`(3) 改成 `WINDOWS_GUI`(2)（等效 `editbin /SUBSYSTEM:WINDOWS`），产物仍是单个 exe——从终端启动或重定向 stdio 时 `print` 输出照常可见，只有双击（无控制台）时输出被丢弃；macOS 则把单文件镜像包进 `.app`（`CFBundleIdentifier=com.tabby.clipz`），双击由 LaunchServices 启动、无终端并带 Dock 图标。载荷、footer 与运行方式均不变。

脚本流程：先跑 `mk main.manifest` 产出 `.t`，再分别以 `program` 模式调用 `bundle_build`。没有用 bundle 的 `manifest` 模式，是因为 `clip.tb` 同时写了 ``plugin_load(`winclip`)`` 与 ``plugin_load(`macclip`)`` 两个字面量——manifest 模式会把两者都当成必需插件，要求目标运行时的 `plugins/` 里同时存在两种平台的库，跨平台打包必然失败。脚本改为显式列出 `deps=[gui]` 与当前目标所需的插件（`gui` / `sqlite` / `json`），平台后端（`plugins/winclip.dll` / `plugins/macclip.dylib`）通过 `files` 打进载荷的 `plugins/` 目录（bundled vm 优先从解压目录的 `plugins/` 加载插件，不受目标机安装影响）。

**运行时来源**：优先使用 `$TABBY_BIN/../dist/` 下的预构建运行时（`dist/windows-x64`、`dist/macos-arm64/bin`；可用环境变量 `TABBY_DIST` 指定 dist 根目录）；找不到时由 bundle 库从 `https://tabby.org.cn` 下载对应版本、校验 SHA-256 后缓存到 `%LOCALAPPDATA%\tabby\runtimes\`（POSIX 为 `~/.cache/tabby/runtimes/`）。

**macOS 签名**：向 vm 二进制尾部追加载荷会破坏其 ad-hoc 签名，Apple Silicon 上未签名的可执行文件会被内核拒绝。在 Windows 上打出的 mac 包，拷贝到 Mac 后先恢复可执行位（zip / git 不保存权限位），再对**整个 `.app`** 重签名，然后才能分发：

```bash
chmod +x dist/ClipZ.app/Contents/MacOS/ClipZ
codesign --force --sign - dist/ClipZ.app
```

**数据目录**：默认落在**用户目录下的 `.clipz`**（Windows `%USERPROFILE%\.clipz`，macOS `~/.clipz`），与 exe 放在哪里、从哪个目录启动都无关；换一份程序拷贝、换个目录启动，看到的仍是同一份历史。首次运行自动创建。

仍可用 `CLIPZ_HOME` 环境变量或命令行首参（若为已存在目录）把数据改到别处（便携模式：指向 U 盘上的某个目录即可）。

> `dist/` 为打包产物目录，Windows exe 与 macOS `.app` 均由 `build_bundle.tb` 生成在这里。

### 4. macOS 首次运行须授权

macOS 的全局热键基于 `CGEventTap`，需在 **系统设置 → 隐私与安全性 → 辅助功能** 中授权运行 Tabby 的终端 / 程序，否则热键无法注册（面板状态条会显示 `(无可用热键)`，其余功能不受影响）。

---

## 配置（`clipz.cfg`）

配置文件为简单的 `key=value` 文本，放在**数据根目录（ROOT）**下的 `clipz.cfg`，即默认 `~/.clipz/clipz.cfg`（Windows `%USERPROFILE%\.clipz\clipz.cfg`）；`#` 或 `;` 开头为注释，未知键忽略。

**ROOT 解析优先级**：环境变量 `CLIPZ_HOME` → 命令行首个参数（若为已存在目录）→ **用户目录下的 `.clipz`**（取不到用户目录时才退回当前工作目录）。

| 键 | 默认值 | 说明 |
|------|--------|------|
| `hotkey` | `ctrl+shift+c` | 主全局热键 |
| `hotkey_fallback` | `ctrl+alt+v` | 回退热键（主热键失败时启用；留空则不回退） |
| `poll_ms` | `300` | 剪贴板轮询间隔（毫秒） |
| `max_items` | `2000` | 历史最大条数，超出自动淘汰最旧 |
| `max_content_kb` | `256` | 单条内容上限（KB），超出截断 |
| `home` | （空） | 数据根目录；留空则用解析出的 ROOT（默认 `~/.clipz`） |
| `dedup_move_top` | `true` | 重复内容自动合并为一条，并更新时间显示在列表顶部（保留此配置键以兼容旧配置） |
| `backend` | （空） | 空 = 自动探测；可强制 `winclip` / `macclip`（调试用） |
| `capture_image` | `true` | 是否采集图片 |
| `capture_files` | `true` | 是否采集文件列表 |
| `capture_rich` | `true` | 是否采集富文本（关闭则富文本降级为纯文本记录） |

示例 `clipz.cfg`：

```ini
# 放在 ~/.clipz/clipz.cfg（Windows：%USERPROFILE%\.clipz\clipz.cfg）
hotkey=ctrl+shift+c
hotkey_fallback=ctrl+alt+v
max_items=5000
poll_ms=200
capture_files=false
# macOS 想改用 ⌘⇧C 呼出：
# hotkey=cmd+shift+c
```

---

## 项目结构

```
clipz/
├── main.manifest          # 打包清单（mod=* 各模块 + dep=gui）
├── main.tb                # 入口：配置/单实例/存储初始化 + 装配后台任务 + 常驻主循环
├── config.tb              # 配置加载（默认值 + clipz.cfg 覆盖）
├── store.tb               # SQLite 存储：记录/去重/搜索/容量淘汰/blob 生命周期
├── watcher.tb             # 剪贴板监视采集（含防自激，回填不被再次记录）
├── hotkey.tb              # 全局热键后台任务（主/回退注册 + 泵消息 + 命中回调）
├── tray.tb                # 系统托盘后台任务（图标 + 右键菜单）
├── panel.tb               # GUI 面板构建与交互回调（搜索/列表/回填/删除/清空）
├── clip.tb                # 平台中立系统能力前端契约层（后端探测 + 统一 clipz_* 调用）
├── plugins/
│   ├── winclip.dll        # Windows 后端（预编译）
│   ├── macclip.dylib      # macOS 后端（预编译）
│   ├── winclip/           # winclip.c + CMakeLists.txt（Win32 源码）
│   └── macclip/           # macclip.m + CMakeLists.txt（Cocoa 源码）
├── test_*.tb              # 各模块验收测试
├── build_bundle.tb        # bundle 打包脚本（产出 Windows / macOS 单文件可执行程序）
├── dist/                  # 打包产物：clipz-windows-x64.exe + ClipZ.app（build_bundle.tb 生成）
└── docs/设计文档.md        # 详细设计文档
```

### 架构：平台中立契约层

```
上层模块 (main / panel / watcher / hotkey / tray / store / config)
        │  use clip  —— 唯一的系统能力入口
        ▼
   clip.tb  平台中立前端契约层（API 签名/语义与平台无关，ABI v1）
        │  plugin_load 按平台自动探测（.dll / .dylib）
        ▼
后端插件（导出同一套 clipz_* 符号，一个平台只加载一个）
   ├── Windows: winclip.dll   (plugins/winclip/winclip.c,  Win32)
   └── macOS:   macclip.dylib (plugins/macclip/macclip.m,  Cocoa)
```

平台差异只体现在「加载哪个后端二进制」这一处；前端每个 API 只写一遍，无 `if platform` 分支。

---

## 从源码构建后端插件（可选）

仓库已含预编译产物，仅在需要修改后端时重建。两处 `CMakeLists.txt` 都需通过 `-DTABBY_INCLUDE` 指向 Tabby 的 `src/common/include`（内含 `tabby_plugin.h`）。

**Windows（产出 `winclip.dll`）**

```bash
cd plugins/winclip
cmake -B build -DTABBY_INCLUDE=<path-to-tabby>/src/common/include
cmake --build build --config Release
# 将 build/Release/winclip.dll 复制到项目根 plugins/
```

**macOS（产出 `macclip.dylib`）**

```bash
cd plugins/macclip
cmake -B build -DCMAKE_BUILD_TYPE=Release -DTABBY_INCLUDE=<path-to-tabby>/src/common/include
cmake --build build --config Release
# 将 build/macclip.dylib 复制到项目根 plugins/
```

---

## 测试

各模块均有独立验收测试，用 `tabby run <file>.tb` 执行：

```bash
tabby run test_clip.tb       # 后端探测 / 剪贴板读写 / 热键注册
tabby run test_store.tb      # 存储：去重 / 搜索 / 删除 / 清空 / 截断
tabby run test_formats.tb    # 图片 / 文件 / 富文本采集与内容寻址
tabby run test_watcher.tb    # 监视采集与防自激
tabby run test_hotkey.tb     # 热键 + 回填链路
tabby run test_panel.tb      # 面板 UI 交互逻辑
tabby run test_tray.tb       # 托盘创建 / 等待 / 移除
tabby run test_m6.tb         # 配置 / 持久化 / 容量淘汰 / 单实例 / 退出
tabby run test_default_root.tb  # 默认数据根目录 ~/.clipz（须不带参数运行）
```

全套在 Windows 与 macOS 上均为 **275 项断言全绿**（外加 `test_clip` 的分节验证）；`test_default_root.tb` 另有 14 项，须**不带任何程序参数**运行，否则命令行首参会覆盖默认根目录。

---

## 数据与说明

- 所有历史数据**仅存于本地**用户目录 `~/.clipz/data/`（`clipz.db` + `blobs/`），不写进程序目录，也不入版本控制。
- 当前版本**不含**云同步、多设备、加密存储，也不做内容自动分组 / 智能分类。
- 富文本（RTF / HTML）按纯文本采集并在列表标注类型；回填时写回纯文本。
- 更多设计细节见 [`docs/设计文档.md`](docs/设计文档.md)。
