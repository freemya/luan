# Luan Runtime Inspector

Windows desktop utility for inspecting strings and observable process activity in software you are authorized to analyze.

## Core architecture

All long-running feature work must use the shared Luan Core Runtime in core_runtime.py.
Do not start ad-hoc worker threads from feature modules. The Tk main thread is reserved
for UI events and rendering. Background workers communicate through thread-safe queues
and must support cooperative cancellation.

Defaults: 4 concurrent workers and 32 queued tasks. Tune centrally in TaskManager.

### Required rules for new features
1. Submit scanning, monitoring, parsing, export, and network/file inspection through TaskManager.
2. Never read or write Tk widgets from a worker.
3. Check cancellation between chunks and report progress when useful.
4. Bound queues and UI batches; never insert unbounded rows in one UI callback.
5. Catch and report task failures without terminating the UI event loop.
6. Stop workers during application shutdown.

## Build

Install dependencies from requirements.txt and run:
    python -m pip install -r requirements.txt
    python app.py

GitHub Actions creates a folder-based Windows x64 package. The application executable
is kept separate from the fixed runtime/dependency directory.

### Windows package and updates

The first installation uses the complete `LuanRuntimeInspector-Full-Package-Windows-x64`
artifact. Extract the entire package and keep the following items together:

- `LuanRuntimeInspector.exe` — application program; this is the file replaced by future updates.
- `_internal/` — fixed Python runtime, OCR libraries, OCR models and other bundled dependencies.

For later versions, download `LuanRuntimeInspector-EXE-Update-Windows-x64` and replace
only `LuanRuntimeInspector.exe` in the existing installation folder. Do not delete,
rename, or replace `_internal/`. This keeps the large fixed dependencies out of
routine update downloads. A full package is still required for a fresh installation
or when the dependency/runtime layout changes.

## 深度运行行为监控（增强版）

运行行为页增加 PID、操作类型和路径/详情筛选，并补充进程父子关系及更完整的网络端点采样。原有字符串扫描、SQLite 保存、分页、目录设置和 CSV 导出流程保持独立。

Windows 系统事件为可选增强：安装并配置 Sysmon 后，工具会尝试从 `Microsoft-Windows-Sysmon/Operational` 读取目标进程树相关事件，包括进程创建、网络连接、文件创建/删除以及注册表创建/删除/值修改/重命名。若系统未安装或未配置 Sysmon，原有 psutil 采样仍可工作。

**捕获范围说明：** Sysmon 事件是否出现取决于 Sysmon 配置；默认不提供完整文件读取/写入审计，也不记录注册表读取。当前 psutil 的文件句柄和网络连接属于约两秒一次的状态采样，短暂活动可能漏掉。要获得完整文件读写/注册表读取，需要额外启用 Windows 审计策略和对象 SACL，或部署经签名的内核监控驱动；本版本不会伪称已实现这些能力。

## 游戏画面 OCR 翻译（实验功能）

在主窗口点击“游戏 OCR 翻译”，框选游戏字幕/文字区域后即可开始识别。OCR 使用 RapidOCR/ONNX Runtime，在后台任务线程运行；每约 0.8 秒采样一次，并要求相同文本连续识别两次后才提交翻译，以减少画面闪烁造成的误识别。识别结果通过独立置顶字幕窗显示。可选显示英文原文。

本功能只截取用户框选的屏幕区域，不读取、注入或修改游戏进程。翻译使用 MyMemory 在线接口，因此需要网络连接；第三方翻译服务可能有频率/长度限制，且文字会发送给该服务。OCR 模型随固定运行库目录一起打包，不再塞进单个 EXE。全屏独占游戏、受保护画面或多显示器/DPI 缩放环境可能影响截图/悬浮窗效果；建议先使用无边框窗口模式测试。初版不提供离线翻译。
