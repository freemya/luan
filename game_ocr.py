"""Lightweight screen-region OCR and online subtitle translation.

The game process is never opened, modified, or injected into. Only a user-selected
screen rectangle is captured. OCR runs in a TaskManager worker; Tk is updated
only by the application's main-thread queue pump.
"""
import html
import json
import queue
import threading
import time
import urllib.parse
import urllib.request
import tkinter as tk
from tkinter import ttk, messagebox


class GameOCRWindow:
    def __init__(self, root, task_manager, event_queue):
        self.root = root
        self.tasks = task_manager
        self.events = event_queue
        self.window = tk.Toplevel(root)
        self.window.title("游戏画面 OCR 翻译")
        self.window.geometry("440x190")
        self.window.resizable(False, False)
        self.region = None
        self.stop_event = threading.Event()
        self.handle = None
        self.last_text = ""
        self.pending_text = ""
        self.pending_count = 0
        self.subtitle = None
        self.subtitle_label = None

        body = ttk.Frame(self.window, padding=12)
        body.pack(fill="both", expand=True)
        ttk.Label(body, text="只识别你框选的屏幕区域，不读取或修改游戏进程。",
                  wraplength=400).pack(anchor="w", pady=(0, 10))
        row = ttk.Frame(body)
        row.pack(fill="x")
        ttk.Button(row, text="选择游戏文字区域", command=self.select_region).pack(side="left")
        self.region_label = ttk.Label(row, text="尚未选择区域")
        self.region_label.pack(side="left", padx=8)
        row2 = ttk.Frame(body)
        row2.pack(fill="x", pady=10)
        self.start_button = ttk.Button(row2, text="开始识别翻译", command=self.start)
        self.start_button.pack(side="left")
        self.stop_button = ttk.Button(row2, text="停止", command=self.stop, state="disabled")
        self.stop_button.pack(side="left", padx=8)
        self.show_original = tk.BooleanVar(value=False)
        ttk.Checkbutton(body, text="字幕同时显示英文原文", variable=self.show_original).pack(anchor="w")
        self.status = tk.StringVar(value="首次启动会加载 OCR 引擎，请稍候。")
        ttk.Label(body, textvariable=self.status, wraplength=400).pack(anchor="w", pady=(8, 0))
        self.window.protocol("WM_DELETE_WINDOW", self.close)

    def select_region(self):
        overlay = tk.Toplevel(self.window)
        overlay.attributes("-fullscreen", True)
        overlay.attributes("-topmost", True)
        try:
            overlay.attributes("-alpha", 0.25)
        except tk.TclError:
            pass
        overlay.configure(bg="black")
        canvas = tk.Canvas(overlay, bg="black", cursor="cross", highlightthickness=0)
        canvas.pack(fill="both", expand=True)
        canvas.create_text(24, 24, anchor="nw", fill="white",
                           text="拖动鼠标框选游戏英文字幕区域，松开完成；按 Esc 取消",
                           font=("Segoe UI", 16, "bold"))
        state = {"x": 0, "y": 0, "rect": None}
        def down(event):
            state["x"], state["y"] = event.x_root, event.y_root
            state["rect"] = canvas.create_rectangle(event.x, event.y, event.x, event.y,
                                                       outline="#00ff66", width=3)
        def move(event):
            if state["rect"] is not None:
                x1, y1 = state["x"] - overlay.winfo_rootx(), state["y"] - overlay.winfo_rooty()
                canvas.coords(state["rect"], x1, y1, event.x, event.y)
        def up(event):
            x1, y1 = state["x"], state["y"]
            x2, y2 = event.x_root, event.y_root
            box = (min(x1, x2), min(y1, y2), max(x1, x2), max(y1, y2))
            overlay.destroy()
            if box[2] - box[0] >= 20 and box[3] - box[1] >= 12:
                self.region = box
                self.region_label.configure(text="%d×%d" % (box[2]-box[0], box[3]-box[1]))
                self.status.set("识别区域已设置。")
            else:
                self.status.set("区域太小，请重新选择。")
        canvas.bind("<ButtonPress-1>", down)
        canvas.bind("<B1-Motion>", move)
        canvas.bind("<ButtonRelease-1>", up)
        overlay.bind("<Escape>", lambda _event: overlay.destroy())
        overlay.focus_force()

    def start(self):
        if not self.region:
            messagebox.showinfo("提示", "请先选择游戏文字区域。", parent=self.window)
            return
        if self.handle and not self.handle.done:
            return
        self.stop_event.clear()
        self.last_text = ""
        self.pending_text = ""
        self.pending_count = 0
        self.start_button.configure(state="disabled")
        self.stop_button.configure(state="normal")
        self.status.set("正在启动 OCR；请保持游戏画面可见。")
        try:
            self.handle = self.tasks.submit(self.worker, self.region,
                                            task_name="游戏 OCR 翻译")
        except Exception as exc:
            self.start_button.configure(state="normal")
            self.stop_button.configure(state="disabled")
            self.status.set("启动失败：" + str(exc))

    def stop(self):
        self.stop_event.set()
        if self.handle and not self.handle.done:
            self.handle.cancel_event.set()
        self.status.set("正在停止识别…")

    def worker(self, ctx, region):
        from PIL import ImageGrab
        import numpy as np
        from rapidocr_onnxruntime import RapidOCR

        engine = RapidOCR()
        self.events.put(("game_ocr_status", "OCR 已就绪，正在识别所选区域。"))
        while not self.stop_event.is_set():
            ctx.checkpoint()
            try:
                shot = ImageGrab.grab(bbox=region).convert("RGB")
                result, _elapsed = engine(np.asarray(shot))
                lines = []
                if result:
                    for item in result:
                        if len(item) >= 3 and float(item[2]) >= 0.55:
                            value = str(item[1]).strip()
                            if value and any(ch.isalpha() for ch in value):
                                lines.append(value)
                text = " ".join(lines).strip()
                if text and text == self.pending_text:
                    self.pending_count += 1
                elif text:
                    self.pending_text = text
                    self.pending_count = 1
                else:
                    self.pending_text = ""
                    self.pending_count = 0
                if text and self.pending_count >= 2 and text != self.last_text:
                    self.last_text = text
                    try:
                        translated = self.translate(text)
                    except Exception as exc:
                        translated = "（翻译暂不可用：" + str(exc)[:100] + "）"
                    self.events.put(("game_ocr_text", (text, translated)))
                self.stop_event.wait(0.8)
            except Exception as exc:
                self.events.put(("game_ocr_status", "识别出错：" + str(exc)))
                self.stop_event.wait(1.5)
        self.events.put(("game_ocr_status", "游戏 OCR 已停止。"))

    @staticmethod
    def translate(text):
        query = urllib.parse.urlencode({"q": text[:450], "langpair": "en|zh-CN"})
        url = "https://api.mymemory.translated.net/get?" + query
        request = urllib.request.Request(url, headers={"User-Agent": "LuanRuntimeInspector/1.0"})
        with urllib.request.urlopen(request, timeout=6) as response:
            payload = json.loads(response.read().decode("utf-8"))
        translated = payload.get("responseData", {}).get("translatedText", "")
        translated = html.unescape(str(translated)).strip()
        return translated or "（暂时无法获取翻译）"

    def handle_event(self, kind, data):
        if kind == "game_ocr_status":
            self.status.set(data)
            if "已停止" in data:
                self.start_button.configure(state="normal")
                self.stop_button.configure(state="disabled")
        elif kind == "game_ocr_text":
            original, translated = data
            if self.subtitle is None or not self.subtitle.winfo_exists():
                self.create_subtitle()
            content = (original + "\n" + translated) if self.show_original.get() else translated
            self.subtitle_label.configure(text=content)

    def create_subtitle(self):
        self.subtitle = tk.Toplevel(self.root)
        self.subtitle.overrideredirect(True)
        self.subtitle.attributes("-topmost", True)
        try:
            self.subtitle.attributes("-alpha", 0.88)
        except tk.TclError:
            pass
        self.subtitle.configure(bg="#111111")
        self.subtitle_label = tk.Label(self.subtitle, text="", bg="#111111", fg="white",
                                       font=("Microsoft YaHei UI", 20, "bold"),
                                       padx=24, pady=12, wraplength=1100,
                                       justify="center")
        self.subtitle_label.pack()
        self.subtitle.update_idletasks()
        x = max(0, (self.root.winfo_screenwidth() - self.subtitle.winfo_width()) // 2)
        y = max(0, self.root.winfo_screenheight() - self.subtitle.winfo_height() - 90)
        self.subtitle.geometry("+%d+%d" % (x, y))

    def close(self):
        self.stop()
        if self.subtitle is not None and self.subtitle.winfo_exists():
            self.subtitle.destroy()
        self.window.destroy()
