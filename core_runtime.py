"""Luan Core Runtime: shared background-task infrastructure for desktop features."""
from __future__ import annotations
import threading, uuid
from concurrent.futures import Future, ThreadPoolExecutor
from dataclasses import dataclass
from typing import Any, Callable

@dataclass(frozen=True)
class TaskHandle:
    task_id: str
    future: Future
    cancel_event: threading.Event
    def cancel(self):
        self.cancel_event.set()
        self.future.cancel()
    @property
    def done(self):
        return self.future.done()

class TaskCancelled(Exception):
    pass

class TaskContext:
    def __init__(self, task_id, cancel_event, event_queue):
        self.task_id, self.cancel_event, self._events = task_id, cancel_event, event_queue
    def checkpoint(self):
        if self.cancel_event.is_set():
            raise TaskCancelled(self.task_id)
    def progress(self, current: int, total=None, message=""):
        self.checkpoint()
        self._events.put(("task_progress", {"task_id": self.task_id, "current": current,
                                             "total": total, "message": message}))

class TaskManager:
    """Bounded shared worker pool. Workers never touch UI controls."""
    def __init__(self, event_queue, max_workers=4, max_pending=32):
        if max_workers < 1 or max_pending < 1:
            raise ValueError("worker and pending limits must be positive")
        self.event_queue = event_queue
        self._pool = ThreadPoolExecutor(max_workers=max_workers, thread_name_prefix="LuanWorker")
        self._slots = threading.BoundedSemaphore(max_workers + max_pending)
        self._lock = threading.Lock()
        self._closed = False
        self._handles = {}

    def submit(self, fn: Callable[..., Any], *args, task_name="后台任务", **kwargs):
        with self._lock:
            if self._closed:
                raise RuntimeError("TaskManager is shutting down")
        if not self._slots.acquire(blocking=False):
            raise RuntimeError("后台任务队列已满，请稍后重试")
        task_id = uuid.uuid4().hex[:12]
        cancel_event = threading.Event()
        ctx = TaskContext(task_id, cancel_event, self.event_queue)
        def invoke():
            self.event_queue.put(("task_started", {"task_id": task_id, "name": task_name}))
            try:
                ctx.checkpoint()
                result = fn(ctx, *args, **kwargs)
                self.event_queue.put(("task_succeeded", {"task_id": task_id, "name": task_name}))
                return result
            except TaskCancelled:
                self.event_queue.put(("task_cancelled", {"task_id": task_id, "name": task_name}))
                return None
            except Exception as exc:
                self.event_queue.put(("task_failed", {"task_id": task_id, "name": task_name,
                                                       "error": f"{type(exc).__name__}: {exc}"}))
                raise
            finally:
                self._slots.release()
                with self._lock:
                    self._handles.pop(task_id, None)
        try:
            future = self._pool.submit(invoke)
        except Exception:
            self._slots.release()
            raise
        handle = TaskHandle(task_id, future, cancel_event)
        with self._lock:
            self._handles[task_id] = handle
        def cleanup(completed):
            # A queued future cancelled before invoke() starts never reaches its finally block.
            if completed.cancelled():
                self._slots.release()
            with self._lock:
                self._handles.pop(task_id, None)
        future.add_done_callback(cleanup)
        return handle

    def cancel_all(self):
        with self._lock:
            handles = list(self._handles.values())
        for handle in handles:
            handle.cancel()

    def shutdown(self, wait=False):
        with self._lock:
            if self._closed:
                return
            self._closed = True
        self.cancel_all()
        self._pool.shutdown(wait=wait, cancel_futures=True)
