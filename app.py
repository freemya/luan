import os, time, queue, threading, subprocess, tkinter as tk, csv, codecs, datetime, json
from tkinter import ttk, filedialog, messagebox
from pathlib import Path
import psutil
from core_runtime import TaskManager, TaskCancelled
from scan_store import create_store, insert_rows, set_metadata, list_stores, search_page
from runtime_store import create_event_store, insert_event, read_event_page, export_events_csv
from windows_events import poll_sysmon_events
from game_ocr import GameOCRWindow

class Inspector(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("Luan Runtime Inspector")
        self.geometry("1080x720")
        self.q = queue.Queue(maxsize=2048)
        self.tasks = TaskManager(self.q, max_workers=4, max_pending=32)
        self.proc = None
        self.monitor_stop = threading.Event()
        self.scan_cancel = threading.Event()
        self.scan_handle = None
        self.scan_busy = False
        self.running = False
        self.strings = []  # legacy in-memory list is no longer used for scan results
        self.settings_path = Path.home() / "Documents" / "LuanRuntimeInspector" / "settings.json"
        self.scan_root = Path.home() / "Documents" / "LuanRuntimeInspector" / "Scans"
        self.runtime_root = Path.home() / "Documents" / "LuanRuntimeInspector" / "Runtime"
        try:
            if self.settings_path.is_file():
                saved = json.loads(self.settings_path.read_text(encoding="utf-8"))
                configured = saved.get("scan_root")
                if configured:
                    self.scan_root = Path(configured).expanduser()
                runtime_configured = saved.get("runtime_root")
                if runtime_configured:
                    self.runtime_root = Path(runtime_configured).expanduser()
        except (OSError, ValueError, TypeError):
            pass
        self.scan_db = ""
        self.result_page = 0
        self.result_total = 0
        self.page_size = 150
        self.active_search = ""
        self.store_paths = {}
        self.events_db = ""
        self.runtime_store_paths = {}
        self.event_page = 0
        self.event_total = 0
        self.event_page_size = 150
        self.event_page_busy = False
        self.render_rows = []
        self.render_pos = 0
        self.render_target = None
        self.render_generation = 0
        self.search_busy = False
        self.search_text = ""
        self.game_ocr_window = None

        bar = ttk.Frame(self, padding=10); bar.pack(fill="x")
        self.path = tk.StringVar()
        ttk.Entry(bar, textvariable=self.path).pack(side="left", fill="x", expand=True)
        ttk.Button(bar, text="选择 EXE/DLL", command=self.choose).pack(side="left", padx=4)
        self.scan_btn = ttk.Button(bar, text="后台扫描文字", command=self.scan); self.scan_btn.pack(side="left", padx=4)
        ttk.Button(bar, text="启动并监控", command=self.launch).pack(side="left", padx=4)
        ttk.Button(bar, text="停止采样", command=self.stop).pack(side="left", padx=4)
        ttk.Button(bar, text="取消扫描", command=self.cancel_scan).pack(side="left", padx=4)
        ttk.Button(bar, text="游戏 OCR 翻译", command=self.open_game_ocr).pack(side="left", padx=4)
        self.status = tk.StringVar(value="请选择你有权分析的 EXE 或 DLL。")
        ttk.Label(self, textvariable=self.status, padding=8).pack(fill="x")
        pf = ttk.Frame(self, padding=(10, 0, 10, 6)); pf.pack(fill="x")
        self.progress = ttk.Progressbar(pf, mode="determinate", maximum=100)
        self.progress.pack(side="left", fill="x", expand=True)
        self.progress_text = tk.StringVar(value="空闲")
        ttk.Label(pf, textvariable=self.progress_text, width=28, anchor="e").pack(side="right", padx=(8, 0))
        tabs = ttk.Notebook(self); tabs.pack(fill="both", expand=True, padx=10, pady=8)
        a, b = ttk.Frame(tabs), ttk.Frame(tabs)
        tabs.add(a, text="多语言字符串"); tabs.add(b, text="运行行为")
        folderbar = ttk.Frame(a, padding=(6, 6, 6, 0)); folderbar.pack(fill="x")
        ttk.Label(folderbar, text="扫描保存目录：").pack(side="left")
        self.scan_root_text = tk.StringVar(value=str(self.scan_root))
        ttk.Entry(folderbar, textvariable=self.scan_root_text, state="readonly").pack(side="left", fill="x", expand=True, padx=4)
        ttk.Button(folderbar, text="选择目录", command=self.choose_scan_root).pack(side="left", padx=4)
        ttk.Button(folderbar, text="打开目录", command=self.open_scan_root).pack(side="left", padx=4)
        sf = ttk.Frame(a, padding=6); sf.pack(fill="x")
        self.query = tk.StringVar()
        ttk.Label(sf, text="搜索文字").pack(side="left")
        e = ttk.Entry(sf, textvariable=self.query); e.pack(side="left", fill="x", expand=True, padx=6)
        e.bind("<Return>", lambda _: self.search_strings())
        ttk.Button(sf, text="确认搜索", command=self.search_strings).pack(side="left", padx=(0,6))
        self.store_choice = tk.StringVar()
        self.store_combo = ttk.Combobox(sf, textvariable=self.store_choice, state="readonly", width=25)
        self.store_combo.pack(side="left", padx=4)
        self.store_combo.bind("<<ComboboxSelected>>", lambda _: self.select_store())
        ttk.Button(sf, text="刷新目录", command=self.refresh_stores).pack(side="left", padx=4)
        ttk.Button(sf, text="导出 CSV", command=self.export_strings).pack(side="right")
        self.st = self.tree(a, ("file","offset","encoding","text"), ("文件","字节偏移","编码","文字"), (420,130,120,1200))
        nav = ttk.Frame(a, padding=(6, 2)); nav.pack(fill="x")
        self.page_label = tk.StringVar(value="第 0 / 0 页")
        self.first_btn = ttk.Button(nav, text="首页", command=lambda: self.go_to_page(0)); self.first_btn.pack(side="left")
        self.prev_btn = ttk.Button(nav, text="上一页", command=lambda: self.change_page(-1)); self.prev_btn.pack(side="left", padx=(4,0))
        ttk.Label(nav, textvariable=self.page_label).pack(side="left", padx=10)
        self.next_btn = ttk.Button(nav, text="下一页", command=lambda: self.change_page(1)); self.next_btn.pack(side="left")
        self.last_btn = ttk.Button(nav, text="末页", command=self.go_last_page); self.last_btn.pack(side="left", padx=(4,10))
        ttk.Label(nav, text="跳转到").pack(side="left")
        self.page_input = tk.StringVar(value="1")
        self.page_entry = ttk.Entry(nav, textvariable=self.page_input, width=7)
        self.page_entry.pack(side="left", padx=4)
        self.page_entry.bind("<Return>", lambda _: self.go_to_page_input())
        ttk.Label(nav, text="页").pack(side="left")
        self.page_go_btn = ttk.Button(nav, text="跳转", command=self.go_to_page_input); self.page_go_btn.pack(side="left", padx=4)
        self.refresh_stores()
        runtimebar = ttk.Frame(b, padding=(6, 6, 6, 0)); runtimebar.pack(fill="x")
        ttk.Label(runtimebar, text="行为记录保存目录：").pack(side="left")
        self.runtime_root_text = tk.StringVar(value=str(self.runtime_root))
        ttk.Entry(runtimebar, textvariable=self.runtime_root_text, state="readonly").pack(side="left", fill="x", expand=True, padx=4)
        ttk.Button(runtimebar, text="选择目录", command=self.choose_runtime_root).pack(side="left", padx=4)
        ttk.Button(runtimebar, text="打开目录", command=self.open_runtime_root).pack(side="left", padx=4)
        ttk.Button(runtimebar, text="刷新记录", command=self.refresh_runtime_stores).pack(side="left", padx=4)
        self.runtime_choice = tk.StringVar()
        self.runtime_combo = ttk.Combobox(runtimebar, textvariable=self.runtime_choice, state="readonly", width=24)
        self.runtime_combo.pack(side="left", padx=4)
        self.runtime_combo.bind("<<ComboboxSelected>>", lambda _: self.select_runtime_store())
        ttk.Button(runtimebar, text="导出 CSV", command=self.export_events).pack(side="left", padx=4)
        filterbar = ttk.Frame(b, padding=(6, 4, 6, 2)); filterbar.pack(fill="x")
        ttk.Label(filterbar, text="PID").pack(side="left")
        self.event_pid_filter = tk.StringVar()
        ttk.Entry(filterbar, textvariable=self.event_pid_filter, width=10).pack(side="left", padx=(4,10))
        ttk.Label(filterbar, text="操作类型").pack(side="left")
        self.event_kind_filter = tk.StringVar()
        ttk.Entry(filterbar, textvariable=self.event_kind_filter, width=18).pack(side="left", padx=4)
        ttk.Label(filterbar, text="路径/详情包含").pack(side="left")
        self.event_detail_filter = tk.StringVar()
        detail_entry = ttk.Entry(filterbar, textvariable=self.event_detail_filter)
        detail_entry.pack(side="left", fill="x", expand=True, padx=4)
        detail_entry.bind("<Return>", lambda _: self.apply_event_filter())
        ttk.Button(filterbar, text="筛选", command=self.apply_event_filter).pack(side="left", padx=4)
        ttk.Button(filterbar, text="清除", command=self.clear_event_filter).pack(side="left")
        self.et = self.tree(b, ("time","pid","kind","detail"), ("时间","PID","类型","详情"), (190,90,160,1200))
        enav = ttk.Frame(b, padding=(6, 2)); enav.pack(fill="x")
        self.event_page_label = tk.StringVar(value="第 0 / 0 页")
        self.event_first_btn = ttk.Button(enav, text="首页", command=lambda: self.go_event_page(0)); self.event_first_btn.pack(side="left")
        self.event_prev_btn = ttk.Button(enav, text="上一页", command=lambda: self.go_event_page(self.event_page-1)); self.event_prev_btn.pack(side="left", padx=(4,0))
        ttk.Label(enav, textvariable=self.event_page_label).pack(side="left", padx=10)
        self.event_next_btn = ttk.Button(enav, text="下一页", command=lambda: self.go_event_page(self.event_page+1)); self.event_next_btn.pack(side="left")
        self.event_last_btn = ttk.Button(enav, text="末页", command=self.go_event_last_page); self.event_last_btn.pack(side="left", padx=(4,10))
        ttk.Label(enav, text="跳转到").pack(side="left")
        self.event_page_input = tk.StringVar(value="1")
        self.event_page_entry = ttk.Entry(enav, textvariable=self.event_page_input, width=7)
        self.event_page_entry.pack(side="left", padx=4)
        self.event_page_entry.bind("<Return>", lambda _: self.go_event_page_input())
        ttk.Label(enav, text="页").pack(side="left")
        self.event_page_go_btn = ttk.Button(enav, text="跳转", command=self.go_event_page_input); self.event_page_go_btn.pack(side="left", padx=4)
        self.refresh_runtime_stores()
        if self.events_db:
            self.go_event_page(0)
        self.after(80, self.drain)
        self.protocol("WM_DELETE_WINDOW", self.close)

    def tree(self, parent, cols, heads, widths):
        f=ttk.Frame(parent); f.pack(fill="both",expand=True)
        t=ttk.Treeview(f,columns=cols,show="headings",selectmode="extended")
        for c,h,w in zip(cols,heads,widths): t.heading(c,text=h); t.column(c,width=w,anchor="w")
        sy=ttk.Scrollbar(f,orient="vertical",command=t.yview); sx=ttk.Scrollbar(f,orient="horizontal",command=t.xview)
        t.configure(yscrollcommand=sy.set,xscrollcommand=sx.set)
        t.grid(row=0,column=0,sticky="nsew"); sy.grid(row=0,column=1,sticky="ns"); sx.grid(row=1,column=0,sticky="ew")
        f.rowconfigure(0,weight=1); f.columnconfigure(0,weight=1)
        t.bind("<Button-3>", lambda event, widget=t: self.show_tree_context_menu(event, widget))
        t.bind("<Control-c>", lambda event, widget=t: self.copy_tree_selection(widget))
        t.bind("<Control-C>", lambda event, widget=t: self.copy_tree_selection(widget))
        return t

    def show_tree_context_menu(self, event, tree):
        row = tree.identify_row(event.y)
        column = tree.identify_column(event.x)
        if row and row not in tree.selection():
            tree.selection_set(row)
        menu = tk.Menu(self, tearoff=0)
        menu.add_command(label="复制选中行", command=lambda: self.copy_tree_selection(tree))
        if row and column:
            menu.add_command(label="复制当前单元格", command=lambda: self.copy_tree_cell(tree, row, column))
        menu.tk_popup(event.x_root, event.y_root)

    def copy_tree_selection(self, tree):
        selected = tree.selection()
        if not selected:
            self.status.set("请先选中要复制的行。")
            return
        text = "\n".join("\t".join(str(value) for value in tree.item(item, "values")) for item in selected)
        self.clipboard_clear()
        self.clipboard_append(text)
        self.status.set("已复制 %d 行到剪贴板。" % len(selected))

    def copy_tree_cell(self, tree, row, column):
        try:
            index = int(column[1:]) - 1
            values = tree.item(row, "values")
            value = values[index] if 0 <= index < len(values) else ""
            self.clipboard_clear()
            self.clipboard_append(str(value))
            self.status.set("已复制当前单元格。")
        except (ValueError, IndexError):
            self.status.set("无法复制当前单元格。")

    def open_game_ocr(self):
        if self.game_ocr_window is not None:
            try:
                if self.game_ocr_window.window.winfo_exists():
                    self.game_ocr_window.window.deiconify()
                    self.game_ocr_window.window.lift()
                    return
            except tk.TclError:
                pass
        self.game_ocr_window = GameOCRWindow(self, self.tasks, self.q)

    def choose(self):
        p=filedialog.askopenfilename(filetypes=[("Programs","*.exe *.dll"),("All files","*.*")])
        if p: self.path.set(p)

    def scan(self):
        p=self.path.get().strip()
        if not os.path.isfile(p):
            messagebox.showwarning("提示","请选择有效文件。"); return
        if self.scan_busy:
            self.status.set("扫描任务正在后台运行；可点击“取消扫描”。"); return
        self.scan_busy=True; self.scan_cancel.clear(); self.scan_btn.state(["disabled"])
        self.progress.configure(value=0, maximum=100)
        self.progress_text.set("任务已排队，等待后台线程启动…")
        self.status.set("扫描任务已提交；实际开始读取文件后才更新进度。")
        try:
            self.scan_handle=self.tasks.submit(self.scan_worker, p, task_name="多语言字符串扫描")
        except Exception as ex:
            self.scan_busy=False; self.scan_btn.state(["!disabled"])
            self.progress_text.set("未启动")
            self.status.set("无法启动扫描："+str(ex))

    def cancel_scan(self):
        if self.scan_handle and not self.scan_handle.done:
            self.scan_handle.cancel_event.set()
            self.status.set("已请求取消；正在结束当前数据块…")
        else:
            self.status.set("当前没有正在运行的扫描。")

    def scan_worker(self,ctx,p):
        batch=[]; found=0; chunk_size=1024*1024
        file_size=os.path.getsize(p)
        encodings=("utf-8","utf-16le","gbk")
        stamp=datetime.datetime.now().strftime("%Y%m%d_%H%M%S_%f")
        folder=self.scan_root / (Path(p).stem + "_" + stamp)
        db_path=create_store(folder / "strings.sqlite3")
        set_metadata(db_path,"source_file",p)
        set_metadata(db_path,"created_at",stamp)
        set_metadata(db_path,"status","running")
        try:
            for enc_index,enc in enumerate(encodings):
                decoder=codecs.getincrementaldecoder(enc)(errors="ignore")
                byte_pos=0; run_start=None; run=[]
                with open(p,"rb") as f:
                    while True:
                        ctx.checkpoint()
                        raw=f.read(chunk_size)
                        if not raw: break
                        decoded=decoder.decode(raw,final=False)
                        for ch in decoded:
                            if ch.isprintable() and ch not in "\r\n\t":
                                if run_start is None: run_start=byte_pos
                                run.append(ch)
                            else:
                                if len(run)>=4:
                                    row=(p,run_start,enc,"".join(run)); batch.append(row); found+=1
                                run_start=None; run=[]
                            try: byte_pos += len(ch.encode(enc))
                            except UnicodeEncodeError: byte_pos += 1 if enc!="utf-16le" else 2
                        if len(batch)>=500:
                            insert_rows(db_path,batch); batch=[]
                        ctx.progress(enc_index*file_size+f.tell(), max(1,file_size*3), "正在扫描 "+enc)
                    tail=decoder.decode(b"",final=True)
                    for ch in tail:
                        if ch.isprintable() and ch not in "\r\n\t":
                            if run_start is None: run_start=byte_pos
                            run.append(ch)
                        else:
                            if len(run)>=4:
                                row=(p,run_start,enc,"".join(run)); batch.append(row); found+=1
                            run_start=None; run=[]
                        try: byte_pos += len(ch.encode(enc))
                        except UnicodeEncodeError: byte_pos += 1 if enc!="utf-16le" else 2
                    if len(run)>=4:
                        row=(p,run_start,enc,"".join(run)); batch.append(row); found+=1
                    if batch:
                        insert_rows(db_path,batch); batch=[]
                ctx.progress((enc_index+1)*file_size, max(1,file_size*3), "完成 "+enc)
            set_metadata(db_path,"status","completed")
            set_metadata(db_path,"count",found)
            self.q.put(("scan_done",("完成",found,db_path)))
        except TaskCancelled:
            if batch: insert_rows(db_path,batch)
            set_metadata(db_path,"status","cancelled")
            set_metadata(db_path,"count",found)
            self.q.put(("scan_done",("未完成（已取消）",found,db_path)))
        except Exception as ex:
            if batch: insert_rows(db_path,batch)
            set_metadata(db_path,"status","failed")
            set_metadata(db_path,"count",found)
            self.q.put(("scan_error",(str(ex),db_path)))

    def choose_scan_root(self):
        selected = filedialog.askdirectory(
            title="选择字符串扫描结果的保存目录",
            initialdir=str(self.scan_root if self.scan_root.exists() else self.scan_root.parent),
            mustexist=False,
        )
        if not selected:
            return
        try:
            new_root = Path(selected).expanduser()
            new_root.mkdir(parents=True, exist_ok=True)
            self.scan_root = new_root
            self.scan_root_text.set(str(new_root))
            self.save_runtime_root_setting()
            self.scan_db = ""
            self.result_total = 0
            self.result_page = 0
            self.st.delete(*self.st.get_children())
            self.refresh_stores()
            self.status.set("扫描保存目录已更改；之后的新扫描将保存到此目录。")
        except Exception as ex:
            messagebox.showerror("设置保存目录失败", str(ex))

    def open_scan_root(self):
        try:
            self.scan_root.mkdir(parents=True, exist_ok=True)
            os.startfile(str(self.scan_root))
        except Exception as ex:
            messagebox.showerror("无法打开目录", str(ex))

    def save_runtime_root_setting(self):
        self.settings_path.parent.mkdir(parents=True, exist_ok=True)
        settings = {}
        try:
            if self.settings_path.is_file():
                settings = json.loads(self.settings_path.read_text(encoding="utf-8"))
        except (OSError, ValueError, TypeError):
            settings = {}
        settings["scan_root"] = str(self.scan_root)
        settings["runtime_root"] = str(self.runtime_root)
        self.settings_path.write_text(json.dumps(settings, ensure_ascii=False, indent=2), encoding="utf-8")

    def choose_runtime_root(self):
        selected = filedialog.askdirectory(title="选择运行行为记录保存目录",
            initialdir=str(self.runtime_root if self.runtime_root.exists() else self.runtime_root.parent),
            mustexist=False)
        if not selected:
            return
        try:
            self.runtime_root = Path(selected).expanduser()
            self.runtime_root.mkdir(parents=True, exist_ok=True)
            self.runtime_root_text.set(str(self.runtime_root))
            self.save_runtime_root_setting()
            self.refresh_runtime_stores()
            self.status.set("运行行为保存目录已更改；之后启动监控时将保存到此目录。")
        except Exception as ex:
            messagebox.showerror("设置运行行为目录失败", str(ex))

    def open_runtime_root(self):
        try:
            self.runtime_root.mkdir(parents=True, exist_ok=True)
            os.startfile(str(self.runtime_root))
        except Exception as ex:
            messagebox.showerror("无法打开运行行为目录", str(ex))

    def refresh_runtime_stores(self):
        self.runtime_root_text.set(str(self.runtime_root))
        files = sorted(self.runtime_root.glob("runtime_*.sqlite3"),
            key=lambda p: p.stat().st_mtime, reverse=True) if self.runtime_root.exists() else []
        self.runtime_store_paths = {p.name: str(p) for p in files}
        labels = list(self.runtime_store_paths)
        self.runtime_combo["values"] = labels
        if self.events_db and self.events_db in self.runtime_store_paths.values():
            self.runtime_choice.set(Path(self.events_db).name)
        elif labels and not self.events_db:
            self.runtime_choice.set(labels[0])
            self.events_db = self.runtime_store_paths[labels[0]]

    def select_runtime_store(self):
        selected = self.runtime_store_paths.get(self.runtime_choice.get(), "")
        if not selected:
            return
        self.events_db = selected
        self.event_page = 0
        self.event_total = 0
        self.go_event_page(0)
        self.status.set("已切换到已保存的运行行为记录。")

    def refresh_stores(self):
        self.scan_root_text.set(str(self.scan_root))
        stores=list_stores(self.scan_root)
        labels=[p.parent.name for p in stores]
        self.store_paths={label:str(path) for label,path in zip(labels,stores)}
        self.store_combo["values"]=labels
        if self.scan_db and self.scan_db in self.store_paths.values():
            self.store_choice.set(next((k for k,v in self.store_paths.items() if v==self.scan_db),""))
        elif labels:
            self.store_choice.set(labels[0]); self.scan_db=self.store_paths[labels[0]]

    def select_store(self):
        self.scan_db=self.store_paths.get(self.store_choice.get(),"")
        self.result_page=0
        self.load_result_page()

    def change_page(self,delta):
        self.go_to_page(self.result_page + delta)

    def go_last_page(self):
        max_page=max(0,(self.result_total-1)//self.page_size)
        self.go_to_page(max_page)

    def go_to_page_input(self):
        raw=self.page_input.get().strip()
        try:
            page_number=int(raw)
        except ValueError:
            self.status.set("页码必须是整数。")
            self.page_entry.focus_set()
            return
        if page_number < 1:
            self.status.set("页码从第 1 页开始。")
            return
        self.go_to_page(page_number-1)

    def go_to_page(self,page_index):
        if self.search_busy:
            self.status.set("正在读取上一页，请稍候。")
            return
        max_page=max(0,(self.result_total-1)//self.page_size)
        target=max(0,min(max_page,int(page_index)))
        if target!=self.result_page:
            self.result_page=target
            self.load_result_page()

    def load_result_page(self):
        if not self.scan_db or self.search_busy: return
        self.search_busy=True
        self.status.set("正在后台读取当前页…")
        try:
            self.tasks.submit(self.page_worker,self.scan_db,self.result_page,self.active_search,
                              task_name="读取扫描结果页")
        except Exception as ex:
            self.search_busy=False; self.status.set("读取失败："+str(ex))

    def page_worker(self,ctx,db_path,page,term):
        ctx.checkpoint()
        total,rows=search_page(db_path,term,page,self.page_size)
        self.q.put(("page_loaded",(page,total,rows,term)))

    def search_strings(self):
        if not self.scan_db:
            self.refresh_stores()
        if not self.scan_db:
            self.status.set("还没有已保存的扫描结果；请先扫描一个 EXE/DLL 文件。")
            return
        self.active_search=self.query.get().strip()
        self.result_page=0
        self.load_result_page()

    def render_chunk(self):
        if self.render_target is None: return
        end=min(self.render_pos+40,len(self.render_rows))
        for r in self.render_rows[self.render_pos:end]:
            self.render_target.insert("","end",values=r)
        self.render_pos=end
        if self.render_pos<len(self.render_rows):
            self.after(20,self.render_chunk)
        else:
            self.render_target=None

    def launch(self):
        p=self.path.get().strip()
        if not p.lower().endswith(".exe") or not os.path.isfile(p):
            messagebox.showwarning("提示","请选择有效 EXE。"); return
        try:
            self.proc=subprocess.Popen([p],cwd=os.path.dirname(p) or None)
            self.monitor_stop.clear(); self.running=True
            self.status.set("已启动 PID %s，后台监控中。"%self.proc.pid)
            stamp=datetime.datetime.now().strftime("%Y%m%d_%H%M%S_%f")
            self.runtime_root.mkdir(parents=True, exist_ok=True)
            self.events_db=str(self.runtime_root / ("runtime_"+stamp+".sqlite3"))
            create_event_store(self.events_db)
            self.refresh_runtime_stores()
            self.event_page=0; self.event_total=0
            self.tasks.submit(self.monitor, self.proc.pid, self.events_db, task_name="进程行为监控")
        except Exception as ex: messagebox.showerror("启动失败",str(ex))

    def stop(self):
        self.monitor_stop.set(); self.running=False
        self.status.set("已停止后台采样，目标程序不会自动关闭。")

    def monitor(self,ctx,root,db_path):
        while not self.monitor_stop.is_set():
            ctx.checkpoint()
            try:
                rootp=psutil.Process(root)
                ps=[rootp]+rootp.children(recursive=True)
            except (psutil.NoSuchProcess,psutil.AccessDenied):
                self.q.put(("status","目标进程已退出或无法访问。")); break
            tracked_pids = {p.pid for p in ps}
            for p in ps:
                if self.monitor_stop.is_set(): break
                try:
                    parent_pid = p.ppid()
                    try: parent_name = psutil.Process(parent_pid).name() if parent_pid else "无"
                    except (psutil.NoSuchProcess, psutil.AccessDenied): parent_name = "未知"
                    self.record(db_path,p.pid,"进程树",
                        "PID=%s | PPID=%s | %s | %s | 父进程=%s" %
                        (p.pid,parent_pid,p.name(),p.exe(),parent_name))
                    for f in p.open_files():
                        self.record(db_path,p.pid,"文件句柄（采样）",f.path)
                    for c in p.net_connections(kind="inet"):
                        remote=(c.raddr.ip+":"+str(c.raddr.port)) if c.raddr else "无远端"
                        local=(c.laddr.ip+":"+str(c.laddr.port)) if c.laddr else "无本地地址"
                        self.record(db_path,p.pid,"网络连接（采样）",
                            "%s | %s -> %s | family=%s type=%s" %
                            (c.status,local,remote,c.family,c.type))
                except (psutil.NoSuchProcess,psutil.AccessDenied,psutil.ZombieProcess): pass
            try:
                for event_time,event_pid,event_kind,event_detail in poll_sysmon_events(tracked_pids):
                    self.record(db_path,event_pid,event_kind,event_detail,event_time)
            except Exception as ex:
                self.q.put(("status","Sysmon 系统事件不可用（不影响原有采样）："+str(ex)))
            self.q.put(("events_changed",None))
            self.monitor_stop.wait(2.0)
        self.running=False

    def record(self,db_path,pid,kind,detail,event_time=None):
        insert_event(db_path,(event_time or time.strftime("%Y-%m-%d %H:%M:%S"),pid,kind,detail))

    def apply_event_filter(self):
        self.event_page = 0
        self.event_total = 0
        self.go_event_page(0)
        self.status.set("正在按 PID、操作类型和路径/详情筛选运行记录…")

    def clear_event_filter(self):
        self.event_pid_filter.set("")
        self.event_kind_filter.set("")
        self.event_detail_filter.set("")
        self.apply_event_filter()

    def go_event_page_input(self):
        try:
            page=int(self.event_page_input.get().strip())
        except ValueError:
            self.status.set("运行行为页码必须是整数。")
            return
        if page<1:
            self.status.set("运行行为页码从第 1 页开始。")
            return
        self.go_event_page(page-1)

    def go_event_last_page(self):
        self.go_event_page(max(0,(self.event_total-1)//self.event_page_size))

    def go_event_page(self,page):
        if not self.events_db:
            self.status.set("还没有运行行为记录；请先启动并监控程序。")
            return
        if self.event_page_busy:
            self.status.set("正在读取运行行为页，请稍候。")
            return
        max_page=max(0,(self.event_total-1)//self.event_page_size)
        self.event_page=max(0,min(max_page,int(page)))
        self.event_page_busy=True
        try:
            self.tasks.submit(self.event_page_worker,self.events_db,self.event_page,
                self.event_pid_filter.get().strip(), self.event_kind_filter.get().strip(),
                self.event_detail_filter.get().strip(), task_name="读取运行行为页")
        except Exception as ex:
            self.event_page_busy=False
            self.status.set("运行行为读取失败："+str(ex))

    def event_page_worker(self,ctx,db_path,page,pid_filter,kind_filter,detail_filter):
        ctx.checkpoint()
        total,rows=read_event_page(db_path,page,self.event_page_size,
            pid_filter,kind_filter,detail_filter)
        self.q.put(("event_page_loaded",(page,total,rows)))

    def drain(self):
        # Bound UI work per tick so a burst of monitor events cannot freeze Tk.
        processed=0
        while processed<100:
            try: kind,data=self.q.get_nowait()
            except queue.Empty: break
            processed+=1
            if kind=="task_started":
                if data.get("name")=="多语言字符串扫描":
                    self.progress.configure(value=0); self.progress_text.set("扫描已开始…")
                    self.status.set("后台正在读取目标文件。")
            elif kind=="task_progress":
                total=data.get("total") or 0; current=data.get("current") or 0
                pct=min(100,int(current*100/total)) if total else 0
                self.progress.configure(value=pct)
                self.progress_text.set("%s %d%%"%(data.get("message") or "后台任务",pct))
            elif kind=="task_cancelled":
                if data.get("name")=="游戏 OCR 翻译" and self.game_ocr_window:
                    self.game_ocr_window.handle_event("game_ocr_status","游戏 OCR 已停止。")
                if self.scan_busy:
                    self.scan_busy=False; self.scan_handle=None; self.scan_btn.state(["!disabled"])
                    self.status.set("扫描未完成：任务已取消，已收集 %d 条候选字符串。"%len(self.strings))
                    self.progress_text.set("已取消")
                if self.search_busy:
                    self.search_busy=False; self.status.set("搜索未完成：任务已取消。")
                if self.event_page_busy:
                    self.event_page_busy=False; self.status.set("运行行为分页读取已取消。")
            elif kind=="task_failed":
                if data.get("name")=="游戏 OCR 翻译" and self.game_ocr_window:
                    self.game_ocr_window.handle_event("game_ocr_status","OCR 任务失败："+data.get("error","未知错误"))
                error=data.get("error","未知错误")
                if data.get("name")=="多语言字符串扫描":
                    self.scan_busy=False; self.scan_handle=None; self.scan_btn.state(["!disabled"])
                    self.progress_text.set("扫描失败")
                    self.status.set("扫描未完成："+error)
                elif data.get("name")=="字符串搜索":
                    self.search_busy=False
                    self.progress_text.set("搜索失败")
                    self.status.set("搜索未完成："+error)
                elif data.get("name")=="读取运行行为页":
                    self.event_page_busy=False
                    self.status.set("运行行为分页读取失败："+error)
                else:
                    self.status.set("后台任务失败："+error)
            elif kind=="scan_done":
                self.scan_busy=False; self.scan_handle=None; self.scan_btn.state(["!disabled"])
                self.scan_db=data[2]; self.refresh_stores()
                self.result_page=0; self.active_search=""; self.query.set("")
                self.progress.configure(value=100 if data[0]=="完成" else self.progress["value"])
                self.progress_text.set("扫描完成" if data[0]=="完成" else "扫描未完成")
                self.load_result_page()
                if data[0]=="完成" and data[1]>0:
                    self.status.set("扫描完成：%d 条字符串已保存到本机结果目录。"%data[1])
                elif data[0]=="完成":
                    self.status.set("扫描完成，但没有发现可显示的字符串。")
                else:
                    self.status.set("扫描未完成：已保存当前已收集的 %d 条字符串。"%data[1])
            elif kind=="scan_error":
                self.scan_busy=False; self.scan_handle=None; self.scan_btn.state(["!disabled"])
                self.progress_text.set("扫描失败"); self.status.set("扫描未完成："+data[0])
                if len(data)>1: self.scan_db=data[1]; self.refresh_stores()
            elif kind=="page_loaded":
                page,total,rows,term=data
                self.search_busy=False; self.result_total=total
                self.render_rows=rows; self.render_pos=0
                self.st.delete(*self.st.get_children())
                self.render_target=self.st
                pages=(total+self.page_size-1)//self.page_size
                self.result_page=page
                self.page_label.set("第 %d / %d 页（%d 条）"%(page+1 if total else 0,pages,total))
                self.page_input.set(str(page+1 if total else 1))
                self.first_btn.state(["!disabled"] if page>0 else ["disabled"])
                self.prev_btn.state(["!disabled"] if page>0 else ["disabled"])
                has_next=(page+1)*self.page_size<total
                self.next_btn.state(["!disabled"] if has_next else ["disabled"])
                self.last_btn.state(["!disabled"] if has_next else ["disabled"])
                self.page_go_btn.state(["!disabled"] if total else ["disabled"])
                self.progress.configure(value=100); self.progress_text.set("读取完成")
                self.status.set("搜索完成：%d 条匹配记录。"%total if term else "已加载当前页；共 %d 条记录。"%total)
            elif kind=="events_changed":
                if self.events_db and not self.event_page_busy:
                    self.go_event_page(self.event_page)
            elif kind=="event_page_loaded":
                page,total,rows=data
                self.event_page_busy=False
                self.event_total=total
                self.event_page=page
                self.et.delete(*self.et.get_children())
                for row in rows:
                    self.et.insert("","end",values=row)
                pages=(total+self.event_page_size-1)//self.event_page_size
                self.event_page_label.set("第 %d / %d 页（%d 条）"%(page+1 if total else 0,pages,total))
                self.event_page_input.set(str(page+1 if total else 1))
                self.event_first_btn.state(["!disabled"] if page>0 else ["disabled"])
                self.event_prev_btn.state(["!disabled"] if page>0 else ["disabled"])
                has_next=(page+1)*self.event_page_size<total
                self.event_next_btn.state(["!disabled"] if has_next else ["disabled"])
                self.event_last_btn.state(["!disabled"] if has_next else ["disabled"])
                self.event_page_go_btn.state(["!disabled"] if total else ["disabled"])
            elif kind=="game_ocr_status" or kind=="game_ocr_text":
                if self.game_ocr_window:
                    self.game_ocr_window.handle_event(kind,data)
            elif kind=="status": self.status.set(data)
        if self.render_target is not None:
            self.render_chunk()
        self.after(80,self.drain)

    def export_async(self,rows,headers,name):
        if not rows:
            messagebox.showinfo("提示","没有可导出的记录。"); return
        p=filedialog.asksaveasfilename(defaultextension=".csv",initialfile=name,filetypes=[("CSV","*.csv")])
        if not p: return
        snapshot=list(rows)
        self.status.set("正在后台导出 CSV……")
        def worker(ctx):
            try:
                ctx.checkpoint()
                with open(p,"w",newline="",encoding="utf-8-sig") as f:
                    w=csv.writer(f); w.writerow(headers); w.writerows(snapshot)
                self.q.put(("status","CSV 导出完成："+p))
            except Exception as ex: self.q.put(("status","导出失败："+str(ex)))
        self.tasks.submit(worker, task_name="CSV 导出")

    def export_strings(self):
        if not self.scan_db:
            messagebox.showinfo("提示","没有可导出的扫描结果。"); return
        p=filedialog.asksaveasfilename(defaultextension=".csv",initialfile="strings.csv",filetypes=[("CSV","*.csv")])
        if not p: return
        db_path=self.scan_db
        self.status.set("正在后台从结果数据库导出 CSV…")
        def worker(ctx):
            import sqlite3
            try:
                with sqlite3.connect(db_path) as db, open(p,"w",newline="",encoding="utf-8-sig") as f:
                    w=csv.writer(f); w.writerow(("文件","字节偏移","编码","文字"))
                    cur=db.execute("SELECT file,offset,encoding,text FROM strings ORDER BY id")
                    while True:
                        ctx.checkpoint()
                        rows=cur.fetchmany(500)
                        if not rows: break
                        w.writerows(rows)
                self.q.put(("status","CSV 导出完成："+p))
            except Exception as ex: self.q.put(("status","导出失败："+str(ex)))
        self.tasks.submit(worker,task_name="扫描结果导出")

    def export_events(self):
        if not self.events_db:
            messagebox.showinfo("提示","没有可导出的运行行为记录。")
            return
        p=filedialog.asksaveasfilename(defaultextension=".csv",initialfile="events.csv",filetypes=[("CSV","*.csv")])
        if not p:
            return
        db_path=self.events_db
        self.status.set("正在后台分批导出运行行为…")
        def worker(ctx):
            try:
                export_events_csv(db_path,p,ctx.checkpoint)
                self.q.put(("status","运行行为 CSV 导出完成："+p))
            except Exception as ex:
                self.q.put(("status","运行行为导出失败："+str(ex)))
        self.tasks.submit(worker,task_name="运行行为导出")

    def close(self):
        if self.game_ocr_window:
            self.game_ocr_window.close()
        self.monitor_stop.set(); self.scan_cancel.set()
        if self.scan_handle: self.scan_handle.cancel_event.set()
        self.tasks.shutdown(wait=False)
        self.destroy()

if __name__=="__main__":
    Inspector().mainloop()
