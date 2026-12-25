import os, time, queue, threading, subprocess, tkinter as tk, csv
from tkinter import ttk, filedialog, messagebox
from pathlib import Path
import psutil

class Inspector(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("Luan Runtime Inspector")
        self.geometry("1080x720")
        self.proc = None
        self.running = False
        self.q = queue.Queue()
        self.seen = set()
        self.strings = []
        bar = ttk.Frame(self, padding=10); bar.pack(fill="x")
        self.path = tk.StringVar()
        ttk.Entry(bar, textvariable=self.path).pack(side="left", fill="x", expand=True)
        ttk.Button(bar, text="选择 EXE/DLL", command=self.choose).pack(side="left", padx=4)
        ttk.Button(bar, text="扫描多语言文字", command=self.scan).pack(side="left", padx=4)
        ttk.Button(bar, text="启动并监控", command=self.launch).pack(side="left", padx=4)
        ttk.Button(bar, text="停止采样", command=self.stop).pack(side="left", padx=4)
        self.status = tk.StringVar(value="请选择你有权分析的 EXE 或 DLL。")
        ttk.Label(self, textvariable=self.status, padding=8).pack(fill="x")
        tabs = ttk.Notebook(self); tabs.pack(fill="both", expand=True, padx=10, pady=8)
        a, b = ttk.Frame(tabs), ttk.Frame(tabs); tabs.add(a, text="多语言字符串"); tabs.add(b, text="运行行为")
        sf = ttk.Frame(a, padding=6); sf.pack(fill="x")
        self.query = tk.StringVar()
        ttk.Label(sf, text="搜索文字").pack(side="left")
        e = ttk.Entry(sf, textvariable=self.query); e.pack(side="left", fill="x", expand=True, padx=6)
        e.bind("<KeyRelease>", lambda _: self.render_strings())
        ttk.Button(sf, text="导出 CSV", command=self.export_strings).pack(side="right")
        self.st = self.tree(a, ("file","offset","encoding","text"), ("文件","字节偏移","编码","文字"), (260,100,110,550))
        ttk.Button(b, text="导出 CSV", command=self.export_events).pack(anchor="e", padx=6, pady=6)
        self.et = self.tree(b, ("time","pid","kind","detail"), ("时间","PID","类型","详情"), (140,70,120,680))
        self.after(200, self.drain)

    def tree(self, parent, cols, heads, widths):
        f=ttk.Frame(parent); f.pack(fill="both",expand=True)
        t=ttk.Treeview(f,columns=cols,show="headings")
        for c,h,w in zip(cols,heads,widths): t.heading(c,text=h); t.column(c,width=w,anchor="w")
        sy=ttk.Scrollbar(f,orient="vertical",command=t.yview); sx=ttk.Scrollbar(f,orient="horizontal",command=t.xview)
        t.configure(yscrollcommand=sy.set,xscrollcommand=sx.set)
        t.grid(row=0,column=0,sticky="nsew"); sy.grid(row=0,column=1,sticky="ns"); sx.grid(row=1,column=0,sticky="ew")
        f.rowconfigure(0,weight=1); f.columnconfigure(0,weight=1); return t

    def choose(self):
        p=filedialog.askopenfilename(filetypes=[("Programs","*.exe *.dll"),("All files","*.*")])
        if p: self.path.set(p)

    def scan(self):
        p=self.path.get().strip()
        if not os.path.isfile(p): messagebox.showwarning("提示","请选择有效文件。"); return
        self.status.set("正在扫描……")
        threading.Thread(target=self.scan_worker,args=(p,),daemon=True).start()

    def scan_worker(self,p):
        rows=[]
        try:
            data=Path(p).read_bytes()
            if len(data)>256*1024*1024: raise ValueError("文件超过 256 MB，暂不扫描")
            def add(raw,enc,step):
                try: s=raw.decode(enc,errors="ignore")
                except Exception: return
                start=None; buf=[]
                for i,ch in enumerate(s):
                    if ch.isprintable() and ch not in "\r\n\t":
                        if start is None: start=i
                        buf.append(ch)
                    else:
                        if len(buf)>=4: rows.append((p,start*step,enc,"".join(buf)))
                        start=None; buf=[]
                if len(buf)>=4: rows.append((p,start*step,enc,"".join(buf)))
            add(data,"utf-8",1)
            add(data,"utf-16le",2)
            add(data,"gbk",1)
            unique=[]; seen=set()
            for r in rows:
                k=(r[1],r[2],r[3])
                if k not in seen: seen.add(k); unique.append(r)
            self.q.put(("strings",unique))
        except Exception as ex: self.q.put(("status","扫描失败："+str(ex)))

    def render_strings(self):
        self.st.delete(*self.st.get_children()); q=self.query.get().casefold()
        for r in self.strings:
            if not q or q in r[3].casefold(): self.st.insert("","end",values=r)

    def launch(self):
        p=self.path.get().strip()
        if not p.lower().endswith(".exe") or not os.path.isfile(p):
            messagebox.showwarning("提示","请选择有效 EXE。"); return
        try:
            self.proc=subprocess.Popen([p],cwd=os.path.dirname(p) or None)
            self.running=True; self.seen.clear()
            self.status.set("已启动 PID %s，正在轮询可观察到的进程、文件句柄和网络连接。"%self.proc.pid)
            threading.Thread(target=self.monitor,daemon=True).start()
        except Exception as ex: messagebox.showerror("启动失败",str(ex))

    def stop(self):
        self.running=False; self.status.set("已停止采样，目标程序不会自动关闭。")

    def monitor(self):
        root=self.proc.pid
        while self.running:
            try: ps=[psutil.Process(root)]; ps += ps[0].children(recursive=True)
            except (psutil.NoSuchProcess,psutil.AccessDenied):
                self.q.put(("status","目标进程已退出或无法访问。")); self.running=False; break
            for p in ps:
                try:
                    self.record(p.pid,"进程",p.name()+" | "+str(p.exe()))
                    for f in p.open_files(): self.record(p.pid,"文件句柄",f.path)
                    for c in p.net_connections(kind="inet"):
                        remote=(c.raddr.ip+":"+str(c.raddr.port)) if c.raddr else "无远端"
                        self.record(p.pid,"网络连接",c.status+" "+str(c.laddr)+" -> "+remote)
                except (psutil.NoSuchProcess,psutil.AccessDenied,psutil.ZombieProcess): pass
            time.sleep(1.5)

    def record(self,pid,kind,detail):
        key=(pid,kind,detail)
        if key not in self.seen:
            self.seen.add(key); self.q.put(("event",(time.strftime("%H:%M:%S"),pid,kind,detail)))

    def drain(self):
        try:
            while True:
                kind,data=self.q.get_nowait()
                if kind=="strings":
                    self.strings=data; self.render_strings()
                    self.status.set("扫描完成：%d 条候选字符串。偏移为文件字节偏移，不是源码行号。"%len(data))
                elif kind=="event": self.et.insert("","end",values=data)
                else: self.status.set(data)
        except queue.Empty: pass
        self.after(200,self.drain)

    def save(self,rows,headers,name):
        if not rows: messagebox.showinfo("提示","没有可导出的记录。"); return
        p=filedialog.asksaveasfilename(defaultextension=".csv",initialfile=name,filetypes=[("CSV","*.csv")])
        if p:
            with open(p,"w",newline="",encoding="utf-8-sig") as f: w=csv.writer(f); w.writerow(headers); w.writerows(rows)
            messagebox.showinfo("完成","已导出："+p)

    def export_strings(self): self.save(self.strings,("文件","字节偏移","编码","文字"),"strings.csv")
    def export_events(self): self.save([self.et.item(i,"values") for i in self.et.get_children()],("时间","PID","类型","详情"),"events.csv")

if __name__=="__main__": Inspector().mainloop()
