#include <QApplication>
#include <QMainWindow>
#include <QWidget>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QLineEdit>
#include <QFileDialog>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QTableWidget>
#include <QHeaderView>
#include <QProgressBar>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QMessageBox>
#include <QStyle>
#include <QIcon>
#include <QCoreApplication>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shlobj.h>
#pragma comment(lib, "shell32.lib")
#endif
#include <fstream>
#include <vector>
#include <string>
#include <algorithm>

namespace {
const QString STYLE = R"(
* { font-family: "Segoe UI"; }
QMainWindow, QWidget#root { background:#0b1020; color:#e7ecf5; }
QFrame#sidebar { background:#10182a; border-right:1px solid #202b40; }
QLabel#brand { color:#f5f7fb; font-size:20px; font-weight:700; }
QLabel#muted { color:#8996ad; }
QLabel#pageTitle { color:#f4f7fc; font-size:25px; font-weight:700; }
QLabel#cardTitle { color:#9eabc1; font-size:12px; }
QLabel#metric { color:#f5f7fc; font-size:27px; font-weight:700; }
QFrame#card, QFrame#panel { background:#121c30; border:1px solid #22304a; border-radius:14px; }
QPushButton { background:transparent; color:#aebbd0; border:0; border-radius:9px; padding:11px 13px; text-align:left; font-size:13px; }
QPushButton:hover { background:#1a2942; color:#fff; }
QPushButton#navActive { background:#1c3559; color:#79b5ff; font-weight:600; }
QPushButton#primary { background:#347fe5; color:white; font-weight:600; padding:11px 18px; text-align:center; }
QPushButton#primary:hover { background:#4a91f2; }
QPushButton#secondary { background:#1b2940; color:#d7e2f3; border:1px solid #2b3c59; text-align:center; }
QLineEdit { background:#0d1628; border:1px solid #2a3954; border-radius:8px; color:#edf3ff; padding:10px; }
QTableWidget { background:#0f192b; alternate-background-color:#121f34; color:#dce6f5; gridline-color:#24324a; border:1px solid #263650; border-radius:10px; }
QHeaderView::section { background:#17243a; color:#9eacc2; border:0; padding:10px; font-weight:600; }
QProgressBar { background:#1a2940; border:0; border-radius:5px; height:9px; text-align:center; }
QProgressBar::chunk { background:#3987ed; border-radius:5px; }
)";
struct ScanResult { QStringList rows; bool cancelled=false; QString error; };
ScanResult scanFile(QString path) {
 ScanResult out; std::ifstream f(path.toStdString(), std::ios::binary);
 if(!f){out.error="无法打开所选文件";return out;}
 constexpr size_t chunk=1024*1024; std::vector<char> buf(chunk); std::string run;
 while(f){f.read(buf.data(),(std::streamsize)buf.size()); auto n=(size_t)f.gcount(); if(!n)break;
  for(size_t i=0;i<n;i++){unsigned char c=(unsigned char)buf[i]; if(c>=32&&c<=126){if(run.size()<8192)run.push_back((char)c);}
   else {if(run.size()>=4)out.rows.push_back(QString::fromLatin1(run.data(),(qsizetype)run.size()));run.clear();}
  }
 }
 if(run.size()>=4)out.rows.push_back(QString::fromLatin1(run.data(),(qsizetype)run.size()));
 return out;
}
QFrame* metricCard(QString title, QString value, QString note) {
 auto *f=new QFrame; f->setObjectName("card"); auto *l=new QVBoxLayout(f); l->setContentsMargins(18,16,18,16);
 auto *t=new QLabel(title);t->setObjectName("cardTitle");auto *v=new QLabel(value);v->setObjectName("metric");auto *n=new QLabel(note);n->setObjectName("muted");
 l->addWidget(t);l->addSpacing(8);l->addWidget(v);l->addWidget(n);return f;
}
class Window final: public QMainWindow {
 QStackedWidget *pages{}; QTableWidget *table{}; QLineEdit *path{}; QLabel *status{}; QLabel *fileLabel{}; QProgressBar *progress{}; QPushButton *scanBtn{}; QFutureWatcher<ScanResult> watcher;
 QWidget* makePage(QString title, QString subtitle){auto *w=new QWidget;auto *l=new QVBoxLayout(w);l->setContentsMargins(30,26,30,26);l->setSpacing(18);
 auto *t=new QLabel(title);t->setObjectName("pageTitle");auto *s=new QLabel(subtitle);s->setObjectName("muted");l->addWidget(t);l->addWidget(s);return w;}
 void buildHome(){auto *w=makePage("游戏翻译","把游戏中的外语文字，实时转换成简体中文。");
  auto *hero=new QFrame;hero->setObjectName("panel");auto *hl=new QVBoxLayout(hero);hl->setContentsMargins(25,24,25,24);
  auto *tag=new QLabel("LUAN  /  GAME TRANSLATOR");tag->setStyleSheet("color:#75b4ff;font-size:11px;font-weight:700;letter-spacing:2px");
  auto *h=new QLabel("看懂游戏，不必退出游戏。");h->setStyleSheet("color:#f7f9ff;font-size:30px;font-weight:750");
  auto *d=new QLabel("框选游戏画面中的文字区域，识别原文并翻译成中文，再以悬浮字幕显示。");d->setObjectName("muted");d->setWordWrap(true);
  auto *b=new QPushButton("游戏翻译引擎迁移中");b->setObjectName("primary");b->setEnabled(false);
  hl->addWidget(tag);hl->addSpacing(8);hl->addWidget(h);hl->addWidget(d);hl->addSpacing(10);hl->addWidget(b,0,Qt::AlignLeft);
  auto *g=new QGridLayout;g->setSpacing(12);g->addWidget(metricCard("第一步","框选区域","只捕获指定屏幕区域"),0,0);g->addWidget(metricCard("第二步","OCR 识别","提取画面中的外语文字"),0,1);g->addWidget(metricCard("第三步","中文字幕","悬浮显示，可保留原文"),0,2);
  auto *note=new QLabel("说明：当前 Qt 版已完成界面与基础扫描，OCR 和翻译引擎正在从旧版迁移；此页面暂不可启动翻译。");note->setObjectName("muted");note->setWordWrap(true);
  auto *lay=qobject_cast<QVBoxLayout*>(w->layout());lay->addWidget(hero);lay->addLayout(g);lay->addWidget(note);lay->addStretch();pages->addWidget(w);}
 void buildScan(){auto *w=makePage("字符串扫描","从 EXE / DLL 中提取可读 ASCII 字符串");
  auto *panel=new QFrame;panel->setObjectName("panel");auto *pl=new QVBoxLayout(panel);pl->setContentsMargins(18,18,18,18);auto *row=new QHBoxLayout;path=new QLineEdit;path->setPlaceholderText("选择要分析的 EXE 或 DLL 文件…");auto *browse=new QPushButton("浏览文件");browse->setObjectName("secondary");connect(browse,&QPushButton::clicked,this,[this]{auto p=QFileDialog::getOpenFileName(this,"选择文件",QString(),"可执行文件 (*.exe *.dll);;所有文件 (*.*)");if(!p.isEmpty())path->setText(p);});row->addWidget(path,1);row->addWidget(browse);scanBtn=new QPushButton("开始扫描");scanBtn->setObjectName("primary");connect(scanBtn,&QPushButton::clicked,this,[this]{startScan();});row->addWidget(scanBtn);pl->addLayout(row);fileLabel=new QLabel("尚未选择文件");fileLabel->setObjectName("muted");pl->addWidget(fileLabel);progress=new QProgressBar;progress->setRange(0,0);progress->setVisible(false);pl->addWidget(progress);table=new QTableWidget(0,2);table->setHorizontalHeaderLabels({"#","识别到的字符串"});table->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents);table->setAlternatingRowColors(true);table->setEditTriggers(QAbstractItemView::NoEditTriggers);table->setSelectionBehavior(QAbstractItemView::SelectRows);auto *l=qobject_cast<QVBoxLayout*>(w->layout());l->addWidget(panel);l->addWidget(table,1);pages->addWidget(w);}
 void buildPlaceholder(QString title,QString desc){auto *w=makePage(title,desc);auto *p=new QFrame;p->setObjectName("panel");auto *l=new QVBoxLayout(p);auto *a=new QLabel("功能迁移中");a->setStyleSheet("font-size:18px;font-weight:700;color:#e8eef8");auto *b=new QLabel("此模块尚未纳入当前 C++ 构建。旧版 Python 分支仍保留原有功能。");b->setObjectName("muted");l->addWidget(a);l->addWidget(b);l->addStretch();qobject_cast<QVBoxLayout*>(w->layout())->addWidget(p,1);pages->addWidget(w);}
 void startScan(){QString p=path->text().trimmed();if(p.isEmpty()||!QFileInfo::exists(p)){QMessageBox::information(this,"需要选择文件","请先选择一个存在的 EXE 或 DLL 文件。");return;}if(watcher.isRunning())return;table->setRowCount(0);fileLabel->setText(QFileInfo(p).fileName()+" · 正在分析");progress->setVisible(true);scanBtn->setEnabled(false);status->setText("正在扫描");watcher.setFuture(QtConcurrent::run([p]{return scanFile(p);}));}
public:
 Window(){setWindowTitle("Luan · Game Translator");resize(1180,760);setMinimumSize(920,640); const QString iconPath=QCoreApplication::applicationDirPath()+"/luan.ico"; if(QFileInfo::exists(iconPath))setWindowIcon(QIcon(iconPath));auto *root=new QWidget;root->setObjectName("root");auto *outer=new QHBoxLayout(root);outer->setContentsMargins(0,0,0,0);outer->setSpacing(0);
  auto *side=new QFrame;side->setObjectName("sidebar");side->setFixedWidth(225);auto *sl=new QVBoxLayout(side);sl->setContentsMargins(18,24,18,18);sl->setSpacing(8);auto *brand=new QLabel("LUAN");brand->setObjectName("brand");auto *sub=new QLabel("GAME TRANSLATOR");sub->setStyleSheet("color:#6faeff;font-size:10px;font-weight:700;letter-spacing:2px");sl->addWidget(brand);sl->addWidget(sub);sl->addSpacing(28);
  pages=new QStackedWidget;buildHome();buildScan();buildPlaceholder("运行行为监控","进程、文件和网络活动分析");buildPlaceholder("设置","应用选项与数据目录");
  QStringList names={"游戏翻译","字符串扫描","运行行为","设置"};QList<QPushButton*> navButtons;for(int i=0;i<names.size();i++){auto *b=new QPushButton(names[i]);b->setCheckable(true);if(i==0)b->setObjectName("navActive");navButtons.push_back(b);connect(b,&QPushButton::clicked,this,[this,i,navButtons]{pages->setCurrentIndex(i);for(int j=0;j<navButtons.size();++j){navButtons[j]->setObjectName(j==i?"navActive":"");navButtons[j]->style()->unpolish(navButtons[j]);navButtons[j]->style()->polish(navButtons[j]);}});sl->addWidget(b);}
  sl->addStretch();auto *foot=new QLabel("NATIVE WINDOWS BUILD\n游戏翻译 · 无需 Python");foot->setObjectName("muted");sl->addWidget(foot);
  auto *main=new QWidget;auto *ml=new QVBoxLayout(main);ml->setContentsMargins(0,0,0,0);auto *top=new QFrame;top->setStyleSheet("background:#0e1728;border-bottom:1px solid #202d43");top->setFixedHeight(58);auto *tl=new QHBoxLayout(top);tl->setContentsMargins(26,0,26,0);auto *crumb=new QLabel("WORKSPACE  /  LUAN");crumb->setObjectName("muted");status=new QLabel("● 就绪");status->setStyleSheet("color:#6bd6a0;font-weight:600");tl->addWidget(crumb);tl->addStretch();tl->addWidget(status);ml->addWidget(top);ml->addWidget(pages,1);outer->addWidget(side);outer->addWidget(main,1);setCentralWidget(root);setStyleSheet(STYLE);
  connect(&watcher,&QFutureWatcher<ScanResult>::finished,this,[this]{auto r=watcher.result();progress->setVisible(false);scanBtn->setEnabled(true);status->setText("● 就绪");if(!r.error.isEmpty()){fileLabel->setText(r.error);return;}for(int i=0;i<r.rows.size();++i){int row=table->rowCount();table->insertRow(row);table->setItem(row,0,new QTableWidgetItem(QString::number(i+1)));table->setItem(row,1,new QTableWidgetItem(r.rows[i]));}fileLabel->setText(QString("扫描完成 · 找到 %1 条字符串").arg(r.rows.size()));});
 }
};
}
int main(int argc,char *argv[]){
#ifdef Q_OS_WIN
 SetCurrentProcessExplicitAppUserModelID(L"Freemya.Luan.GameTranslator");
#endif
 QApplication app(argc,argv);app.setApplicationName("Luan Game Translator");app.setOrganizationName("Freemya");
 const QString iconPath=QCoreApplication::applicationDirPath()+"/luan.ico";if(QFileInfo::exists(iconPath))app.setWindowIcon(QIcon(iconPath));
 Window w;w.show();return app.exec();
}
