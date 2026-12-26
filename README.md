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

GitHub Actions builds a standalone Windows x64 executable.


## 深度运行行为监控（增强版）

运行行为页增加 PID、操作类型和路径/详情筛选，并补充进程父子关系及更完整的网络端点采样。原有字符串扫描、SQLite 保存、分页、目录设置和 CSV 导出流程保持独立。

Windows 系统事件为可选增强：安装并配置 Sysmon 后，工具会尝试从 `Microsoft-Windows-Sysmon/Operational` 读取目标进程树相关事件，包括进程创建、网络连接、文件创建/删除以及注册表创建/删除/值修改/重命名。若系统未安装或未配置 Sysmon，原有 psutil 采样仍可工作。

**捕获范围说明：** Sysmon 事件是否出现取决于 Sysmon 配置；默认不提供完整文件读取/写入审计，也不记录注册表读取。当前 psutil 的文件句柄和网络连接属于约两秒一次的状态采样，短暂活动可能漏掉。要获得完整文件读写/注册表读取，需要额外启用 Windows 审计策略和对象 SACL，或部署经签名的内核监控驱动；本版本不会伪称已实现这些能力。
