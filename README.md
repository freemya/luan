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
