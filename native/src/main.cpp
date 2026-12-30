#include <QApplication>
#include <QMainWindow>
#include <QWidget>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QLineEdit>
#include <QFileDialog>
#include <QProcess>
#include <QTimer>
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
#include <QStandardPaths>
#include <QDir>
#include <QDesktopServices>
#include <QUrl>
#include <QSettings>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QThread>
#include <QDateTime>
#include <QVariant>
#include <QQueue>
#include "runtime_monitor.h"
#include "string_scanner.h"
#include "ocr_worker.h"
#include "region_selector.h"
#include "subtitle_overlay.h"
#include "translation_provider.h"
#include <QCheckBox>
#include <QComboBox>
#include <QScreen>
#include <QGuiApplication>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrlQuery>
#include <QTextDocument>
#include <QSaveFile>
#include <QTextStream>
#include <QStringConverter>
#include <QSpinBox>
#include <QSlider>
#include <QShortcut>
#include <QMenu>
#include <QClipboard>
#include <QHeaderView>
#include <QMap>
#include <memory>
#include <atomic>
Q_DECLARE_METATYPE(RuntimeEvent)
#ifdef Q_OS_WIN
#include <windows.h>
#include <shlobj.h>
#pragma comment(lib, "shell32.lib")
#endif
#include <fstream>
#include <vector>
#include <string>

namespace {
const int PAGE_SIZE = 200;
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
QPushButton { background:transparent; color:#aebbd0; border:0; border-radius:9px; padding:10px 12px; text-align:left; font-size:13px; }
QPushButton:hover { background:#1a2942; color:#fff; }
QPushButton#navActive { background:#1c3559; color:#79b5ff; font-weight:600; }
QPushButton#primary { background:#347fe5; color:white; font-weight:600; padding:10px 16px; text-align:center; }
QPushButton#secondary { background:#1b2940; color:#d7e2f3; border:1px solid #2b3c59; text-align:center; }
QLineEdit { background:#0d1628; border:1px solid #2a3954; border-radius:8px; color:#edf3ff; padding:10px; }
QTableWidget { background:#0f192b; alternate-background-color:#121f34; color:#dce6f5; gridline-color:#24324a; border:1px solid #263650; border-radius:10px; }
QHeaderView::section { background:#17243a; color:#9eacc2; border:0; padding:10px; font-weight:600; }
QProgressBar { background:#1a2940; border:0; border-radius:5px; height:9px; }
QProgressBar::chunk { background:#3987ed; border-radius:5px; }
)";
QString appDataRoot() {
    QString root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (root.isEmpty()) root = QDir::homePath() + "/AppData/Local/Freemya/Luan";
    QDir().mkpath(root);
    return root;
}
QString stringsDir() { QString p=appDataRoot()+"/Strings"; QDir().mkpath(p); return p; }
QString runtimeDir() { QString p=appDataRoot()+"/Runtime"; QDir().mkpath(p); return p; }
QString dbPath(const QString &folder) { return folder + (folder.endsWith("Strings") ? "/strings.sqlite" : "/runtime.sqlite"); }
bool openDb(QSqlDatabase &db, const QString &path, const QString &connection) {
    db=QSqlDatabase::addDatabase("QSQLITE",connection); db.setDatabaseName(path);
    if(!db.open()) return false;
    QSqlQuery q(db);
    q.exec("PRAGMA journal_mode=WAL");
    q.exec("PRAGMA synchronous=NORMAL");
    q.exec("CREATE TABLE IF NOT EXISTS scan_results (id INTEGER PRIMARY KEY AUTOINCREMENT, source TEXT NOT NULL, value TEXT NOT NULL)");
    q.exec("CREATE INDEX IF NOT EXISTS idx_scan_value ON scan_results(value)");
    q.exec("CREATE TABLE IF NOT EXISTS runtime_events (id INTEGER PRIMARY KEY AUTOINCREMENT, time TEXT, process TEXT, details TEXT, pid INTEGER NOT NULL DEFAULT 0, kind TEXT NOT NULL DEFAULT '生命周期')");
    bool hasPid=false, hasKind=false;
    if(q.exec("PRAGMA table_info(runtime_events)")){while(q.next()){const QString name=q.value(1).toString();if(name=="pid")hasPid=true;if(name=="kind")hasKind=true;}}
    if(!hasPid) q.exec("ALTER TABLE runtime_events ADD COLUMN pid INTEGER NOT NULL DEFAULT 0");
    if(!hasKind) q.exec("ALTER TABLE runtime_events ADD COLUMN kind TEXT NOT NULL DEFAULT '生命周期'");
    q.exec("CREATE INDEX IF NOT EXISTS idx_runtime_pid ON runtime_events(pid)");
    q.exec("CREATE INDEX IF NOT EXISTS idx_runtime_kind ON runtime_events(kind)");
    q.exec("CREATE INDEX IF NOT EXISTS idx_runtime_details ON runtime_events(details)");
    return true;
}
using ScanResult = StringScanResult;
struct PageResult { QStringList rows; qint64 total=0; QString error; };
PageResult loadPage(QString path, QString tableName, QString keyword, int page) {
    PageResult out;
    const QString connection = "page_worker_" + QString::number(reinterpret_cast<quintptr>(QThread::currentThreadId()));
    QSqlDatabase db;
    if (!openDb(db, path, connection)) {
        out.error = "无法打开数据库";
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connection);
        return out;
    }
    const bool runtime = tableName == "runtime_events";
    const QString table = runtime ? "runtime_events" : "scan_results";
    const QString where = runtime
        ? "(details LIKE ? OR process LIKE ? OR CAST(pid AS TEXT) LIKE ? OR kind LIKE ?)"
        : "value LIKE ?";
    const QString select = runtime
        ? "time || ' | PID ' || pid || ' | ' || kind || ' | ' || process || ' | ' || details"
        : "value";
    const QString pattern = "%" + keyword + "%";
    {
        QSqlQuery count(db);
        count.prepare("SELECT COUNT(*) FROM " + table + " WHERE " + where);
        count.addBindValue(pattern);
        if (runtime) {
            count.addBindValue(pattern);
            count.addBindValue(pattern);
            count.addBindValue(pattern);
        }
        if (!count.exec() || !count.next()) out.error = count.lastError().text();
        else out.total = count.value(0).toLongLong();
    }
    if (out.error.isEmpty()) {
        QSqlQuery query(db);
        query.prepare("SELECT " + select + " FROM " + table + " WHERE " + where + " ORDER BY id DESC LIMIT ? OFFSET ?");
        query.addBindValue(pattern);
        if (runtime) {
            query.addBindValue(pattern);
            query.addBindValue(pattern);
            query.addBindValue(pattern);
        }
        query.addBindValue(PAGE_SIZE);
        query.addBindValue(page * PAGE_SIZE);
        if (!query.exec()) out.error = query.lastError().text();
        else while (query.next()) out.rows << query.value(0).toString();
    }
    db.close();
    db = QSqlDatabase();
    QSqlDatabase::removeDatabase(connection);
    return out;
}
QString csvField(const QString &value) {
    QString escaped = value;
    escaped.replace(QChar(0x22), QString(2, QChar(0x22)));
    return QString(1, QChar(0x22)) + escaped + QString(1, QChar(0x22));
}
QString exportRuntimeCsv(const QString &databasePath, const QString &outputPath) {
    const QString connection = QStringLiteral("runtime_export_%1").arg(
        reinterpret_cast<quintptr>(QThread::currentThreadId()));
    QString error;
    QSqlDatabase db;
    if (!openDb(db, databasePath, connection)) {
        error = db.lastError().text();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connection);
        return error;
    }
    QSaveFile file(outputPath);
    if (!file.open(QIODevice::WriteOnly)) {
        error = file.errorString();
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connection);
        return error;
    }
    file.write(QByteArray::fromHex("efbbbf"));
    QTextStream stream(&file);
    stream.setEncoding(QStringConverter::Utf8);
    stream << QStringLiteral("时间,PID,事件类型,进程,详情\n");
    {
        QSqlQuery query(db);
        if (!query.exec(QStringLiteral("SELECT time,pid,kind,process,details FROM runtime_events ORDER BY id"))) {
            error = query.lastError().text();
        } else {
            while (query.next()) {
                stream << csvField(query.value(0).toString()) << ',' << csvField(query.value(1).toString()) << ','
                       << csvField(query.value(2).toString()) << ',' << csvField(query.value(3).toString()) << ','
                       << csvField(query.value(4).toString()) << '\n';
            }
        }
    }
    stream.flush();
    if (error.isEmpty() && stream.status() != QTextStream::Ok)
        error = QStringLiteral("写入 CSV 文件失败。");
    if (error.isEmpty() && !file.commit()) error = file.errorString();
    if (!error.isEmpty()) file.cancelWriting();
    db.close();
    db = QSqlDatabase();
    QSqlDatabase::removeDatabase(connection);
    return error;
}
void copySelectedTableRows(QTableWidget *table) {
    if (!table || !table->selectionModel()) return;
    const QModelIndexList indexes = table->selectionModel()->selectedIndexes();
    if (indexes.isEmpty()) {
        if (table->currentItem()) QGuiApplication::clipboard()->setText(table->currentItem()->text());
        return;
    }
    QMap<int, QMap<int, QString>> rows;
    for (const QModelIndex &index : indexes)
        rows[index.row()][index.column()] = table->item(index.row(), index.column())
            ? table->item(index.row(), index.column())->text() : QString();
    QStringList lines;
    for (auto row = rows.cbegin(); row != rows.cend(); ++row) {
        QStringList columns;
        for (int column = 0; column < table->columnCount(); ++column)
            columns << row.value().value(column);
        lines << columns.join(QLatin1Char('\t'));
    }
    QGuiApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
}
QTableWidget *createDataTable() {
    auto *table = new QTableWidget;
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setAlternatingRowColors(true);
    table->setWordWrap(false);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    auto *shortcut = new QShortcut(QKeySequence::Copy, table);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(shortcut, &QShortcut::activated, table, [table] { copySelectedTableRows(table); });
    QObject::connect(table, &QWidget::customContextMenuRequested, table, [table](const QPoint &position) {
        const QModelIndex clicked = table->indexAt(position);
        if (clicked.isValid() && !table->selectionModel()->isSelected(clicked)) {
            table->clearSelection();
            table->selectRow(clicked.row());
            table->setCurrentCell(clicked.row(), clicked.column());
        }
        QMenu menu(table);
        QAction *copyRows = menu.addAction(QStringLiteral("复制选中行"));
        QAction *copyCell = menu.addAction(QStringLiteral("复制当前单元格"));
        QAction *chosen = menu.exec(table->viewport()->mapToGlobal(position));
        if (chosen == copyRows) copySelectedTableRows(table);
        else if (chosen == copyCell && table->currentItem())
            QGuiApplication::clipboard()->setText(table->currentItem()->text());
    });
    return table;
}
QFrame* metricCard(QString title,QString value,QString note){auto*f=new QFrame;f->setObjectName("card");auto*l=new QVBoxLayout(f);l->setContentsMargins(18,16,18,16);auto*t=new QLabel(title);t->setObjectName("cardTitle");auto*v=new QLabel(value);v->setObjectName("metric");auto*n=new QLabel(note);n->setObjectName("muted");l->addWidget(t);l->addSpacing(8);l->addWidget(v);l->addWidget(n);return f;}
class Window final:public QMainWindow{
 QStackedWidget *pages{};QTableWidget *stringsTable{},*runtimeTable{};QLineEdit *filePath{},*stringSearch{},*runtimeSearch{};QLabel *status{},*stringInfo{},*runtimeInfo{},*fileLabel{};QProgressBar *progress{};QPushButton *scanBtn{};QLineEdit *gamePath{},*gameArgs{};QPushButton *launchGameBtn{},*stopGameBtn{};QLabel *gameProcessInfo{};QProcess gameProcess;qint64 activeGamePid=0;RuntimeMonitor runtimeMonitor;QQueue<RuntimeEvent> pendingRuntimeEvents;QTimer runtimeFlushTimer;QPushButton *stringPrev{},*stringNext{},*runtimePrev{},*runtimeNext{};QFutureWatcher<ScanResult> scanWatcher;QFutureWatcher<PageResult> stringWatcher,runtimeWatcher;QFutureWatcher<QString> exportWatcher;QPushButton *exportRuntimeBtn{};std::shared_ptr<std::atomic_bool> scanCancel;QPushButton *cancelScanBtn{};int stringPage=0,runtimePage=0;QString activeSource;
 QThread ocrThread;OcrWorker *ocrWorker{};QTimer ocrTimer,runtimeRefreshTimer;QNetworkAccessManager *network{};std::unique_ptr<ITranslationProvider> translationProvider;SubtitleOverlay *subtitle{};QRect ocrRegion;QLabel *ocrStatus{},*ocrRegionLabel{};QPushButton *selectRegionBtn{},*startOcrBtn{},*stopOcrBtn{};QCheckBox *showOriginalCheck{};QComboBox *ocrLanguageCombo{};QString ocrLanguage=QStringLiteral("en-US");bool ocrBusy=false,ocrActive=false,translationBusy=false;QString pendingOcrText,lastRequestedText,lastOriginal,lastTranslated,queuedTranslationText;int pendingOcrCount=0;
 QWidget* makePage(QString title,QString description){auto*w=new QWidget;auto*l=new QVBoxLayout(w);l->setContentsMargins(30,26,30,26);l->setSpacing(16);auto*t=new QLabel(title);t->setObjectName("pageTitle");auto*s=new QLabel(description);s->setObjectName("muted");l->addWidget(t);l->addWidget(s);return w;}
 void openFolder(const QString&p){QDir().mkpath(p);QDesktopServices::openUrl(QUrl::fromLocalFile(p));}
 void buildHome(){
    auto *w=makePage("游戏翻译","启动游戏并跟踪进程树；框选屏幕文字区域后，可实时识别并翻译为中文字幕。");
    auto *launchPanel=new QFrame;launchPanel->setObjectName("panel");
    auto *ll=new QVBoxLayout(launchPanel);ll->setContentsMargins(22,18,22,18);
    auto *heading=new QLabel("启动游戏");heading->setStyleSheet("font-size:18px;font-weight:700;color:#f4f7fc");
    auto *desc=new QLabel("由 Luan 启动游戏后自动跟踪主进程及当前存活的子进程。运行事件捕获需要 Windows Sysmon 已安装并配置。");
    desc->setObjectName("muted");desc->setWordWrap(true);
    auto *pickRow=new QHBoxLayout;gamePath=new QLineEdit;gamePath->setPlaceholderText("浏览并选择游戏 EXE 文件…");
    auto *browse=new QPushButton("浏览 EXE");browse->setObjectName("secondary");
    connect(browse,&QPushButton::clicked,this,[this]{auto p=QFileDialog::getOpenFileName(this,"选择游戏程序",QString(),"Windows 程序 (*.exe);;所有文件 (*.*)");if(!p.isEmpty())gamePath->setText(p);});
    pickRow->addWidget(gamePath,1);pickRow->addWidget(browse);
    auto *argsLabel=new QLabel("启动参数（可选）");argsLabel->setObjectName("muted");
    gameArgs=new QLineEdit;gameArgs->setPlaceholderText("例如：-windowed（留空即可）");
    {QSettings settings;gamePath->setText(settings.value("game/executable").toString());gameArgs->setText(settings.value("game/arguments").toString());}
    connect(gamePath,&QLineEdit::textChanged,this,[](const QString&v){QSettings settings;settings.setValue("game/executable",v);});
    connect(gameArgs,&QLineEdit::textChanged,this,[](const QString&v){QSettings settings;settings.setValue("game/arguments",v);});
    auto *actions=new QHBoxLayout;launchGameBtn=new QPushButton("启动游戏");launchGameBtn->setObjectName("primary");
    stopGameBtn=new QPushButton("停止游戏");stopGameBtn->setObjectName("secondary");stopGameBtn->setEnabled(false);
    actions->addWidget(launchGameBtn);actions->addWidget(stopGameBtn);actions->addStretch();
    gameProcessInfo=new QLabel("游戏尚未启动");gameProcessInfo->setObjectName("muted");
    connect(launchGameBtn,&QPushButton::clicked,this,[this]{launchSelectedGame();});
    connect(stopGameBtn,&QPushButton::clicked,this,[this]{if(runtimeMonitor.isRunning())runtimeMonitor.terminateProcessTree();if(gameProcess.state()!=QProcess::NotRunning){gameProcess.terminate();QTimer::singleShot(3000,this,[this]{if(gameProcess.state()!=QProcess::NotRunning)gameProcess.kill();});}gameProcessInfo->setText("正在结束游戏及其子进程…");});
    ll->addWidget(heading);ll->addWidget(desc);ll->addLayout(pickRow);ll->addWidget(argsLabel);ll->addWidget(gameArgs);ll->addLayout(actions);ll->addWidget(gameProcessInfo);

    auto *ocrPanel=new QFrame;ocrPanel->setObjectName("panel");
    auto *ol=new QVBoxLayout(ocrPanel);ol->setContentsMargins(22,18,22,18);
    auto *ocrHeading=new QLabel("屏幕 OCR 与实时翻译");ocrHeading->setStyleSheet("font-size:18px;font-weight:700;color:#f4f7fc");
    auto *ocrDesc=new QLabel("只截取你框选的屏幕区域，不读取、注入或修改游戏进程。OCR 使用 Windows 内置识别引擎，翻译通过 MyMemory 在线服务完成。");
    ocrDesc->setObjectName("muted");ocrDesc->setWordWrap(true);
    auto *ocrActions=new QHBoxLayout;
    selectRegionBtn=new QPushButton("框选文字区域");selectRegionBtn->setObjectName("secondary");
    startOcrBtn=new QPushButton("开始识别翻译");startOcrBtn->setObjectName("primary");
    stopOcrBtn=new QPushButton("停止");stopOcrBtn->setObjectName("secondary");stopOcrBtn->setEnabled(false);
    ocrActions->addWidget(selectRegionBtn);ocrActions->addWidget(startOcrBtn);ocrActions->addWidget(stopOcrBtn);ocrActions->addStretch();
    auto *languageRow=new QHBoxLayout;auto *languageLabel=new QLabel("游戏文字语言");languageLabel->setObjectName("muted");
    ocrLanguageCombo=new QComboBox;ocrLanguageCombo->addItem("自动 / 系统语言","auto");ocrLanguageCombo->addItem("英语","en-US");ocrLanguageCombo->addItem("简体中文","zh-Hans");ocrLanguageCombo->addItem("繁体中文","zh-Hant");ocrLanguageCombo->addItem("日语","ja-JP");ocrLanguageCombo->addItem("韩语","ko-KR");ocrLanguageCombo->addItem("法语","fr-FR");ocrLanguageCombo->addItem("德语","de-DE");ocrLanguageCombo->addItem("西班牙语","es-ES");
    {QSettings settings;ocrLanguage=settings.value("ocr/language","en-US").toString();const int index=ocrLanguageCombo->findData(ocrLanguage);ocrLanguageCombo->setCurrentIndex(index>=0?index:1);}
    connect(ocrLanguageCombo,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int index){ocrLanguage=ocrLanguageCombo->itemData(index).toString();QSettings settings;settings.setValue("ocr/language",ocrLanguage);if(ocrWorker){const QString language=ocrLanguage;QMetaObject::invokeMethod(ocrWorker,[worker=ocrWorker,language]{worker->setLanguage(language);},Qt::QueuedConnection);}});
    languageRow->addWidget(languageLabel);languageRow->addStretch();languageRow->addWidget(ocrLanguageCombo);
    ocrRegionLabel=new QLabel("尚未选择识别区域");ocrRegionLabel->setObjectName("muted");
    showOriginalCheck=new QCheckBox("字幕同时显示英文原文");
    {QSettings settings;ocrRegion=settings.value("ocr/region").toRect();showOriginalCheck->setChecked(settings.value("ocr/showOriginal",false).toBool());}
    if(ocrRegion.isValid()){ocrRegionLabel->setText(QString("识别区域：%1 × %2").arg(ocrRegion.width()).arg(ocrRegion.height()));startOcrBtn->setEnabled(true);}else startOcrBtn->setEnabled(false);
    connect(selectRegionBtn,&QPushButton::clicked,this,[this]{auto *selector=new RegionSelector(this);selector->setAttribute(Qt::WA_DeleteOnClose);connect(selector,&RegionSelector::regionSelected,this,[this](const QRect &rect){ocrRegion=rect;QSettings settings;settings.setValue("ocr/region",rect);ocrRegionLabel->setText(QString("识别区域：%1 × %2").arg(rect.width()).arg(rect.height()));startOcrBtn->setEnabled(true);ocrStatus->setText("识别区域已保存。");});selector->show();selector->raise();selector->activateWindow();});
    connect(startOcrBtn,&QPushButton::clicked,this,[this]{startOcr();});
    connect(stopOcrBtn,&QPushButton::clicked,this,[this]{stopOcr();});
    connect(showOriginalCheck,&QCheckBox::toggled,this,[this](bool checked){QSettings settings;settings.setValue("ocr/showOriginal",checked);refreshSubtitle();});
    ocrStatus=new QLabel("Windows OCR 首次使用时会初始化识别引擎。");ocrStatus->setObjectName("muted");ocrStatus->setWordWrap(true);
    ol->addWidget(ocrHeading);ol->addWidget(ocrDesc);ol->addLayout(ocrActions);ol->addLayout(languageRow);ol->addWidget(ocrRegionLabel);ol->addWidget(showOriginalCheck);ol->addWidget(ocrStatus);

    auto *hero=new QFrame;hero->setObjectName("panel");auto *hl=new QVBoxLayout(hero);hl->setContentsMargins(22,18,22,18);
    auto *tag=new QLabel("LUAN  /  GAME TRANSLATOR");tag->setStyleSheet("color:#75b4ff;font-size:11px;font-weight:700;letter-spacing:2px");
    auto *headline=new QLabel("看懂游戏，不必退出游戏。");headline->setStyleSheet("color:#f7f9ff;font-size:26px;font-weight:750");
    auto *heroDesc=new QLabel("游戏进程管理、Sysmon 事件采集、屏幕 OCR、在线翻译和置顶字幕由独立组件执行。");heroDesc->setObjectName("muted");heroDesc->setWordWrap(true);
    hl->addWidget(tag);hl->addWidget(headline);hl->addWidget(heroDesc);
    auto *grid=new QGridLayout;grid->addWidget(metricCard("游戏进程","自动跟踪","主进程与存活子进程"),0,0);grid->addWidget(metricCard("运行事件","Sysmon","受系统日志配置影响"),0,1);grid->addWidget(metricCard("实时字幕","OCR + 翻译","Windows OCR 与在线翻译"),0,2);
    auto *layout=qobject_cast<QVBoxLayout*>(w->layout());layout->addWidget(launchPanel);layout->addWidget(ocrPanel);layout->addWidget(hero);layout->addLayout(grid);layout->addStretch();pages->addWidget(w);
}

 void startOcr(){
    if(!ocrRegion.isValid()){QMessageBox::information(this,"需要选择区域","请先框选游戏文字区域。");return;}
    if(!ocrThread.isRunning()){ocrStatus->setText("OCR 工作线程未运行。");return;}
    pendingOcrText.clear();pendingOcrCount=0;lastRequestedText.clear();ocrActive=true;const QString language=ocrLanguage;QMetaObject::invokeMethod(ocrWorker,[worker=ocrWorker,language]{worker->setLanguage(language);},Qt::QueuedConnection);QSettings settings;ocrTimer.start(settings.value("ocr/interval",800).toInt());
    startOcrBtn->setEnabled(false);stopOcrBtn->setEnabled(true);ocrStatus->setText("OCR 已启动，正在等待屏幕文字。");captureOcrFrame();
 }
 void stopOcr(){
    ocrActive=false;ocrTimer.stop();startOcrBtn->setEnabled(ocrRegion.isValid());stopOcrBtn->setEnabled(false);
    if(subtitle)subtitle->hide();ocrStatus->setText("OCR 翻译已停止。");
 }
 void captureOcrFrame(){
    if(!ocrActive||ocrBusy||!ocrRegion.isValid())return;
    QScreen *screen=QGuiApplication::screenAt(ocrRegion.center());
    if(!screen)screen=QGuiApplication::primaryScreen();
    if(!screen){ocrStatus->setText("无法访问显示器。");return;}
    if(!screen->geometry().contains(ocrRegion)){ocrStatus->setText("当前 OCR 区域跨越多个显示器，请重新在单个显示器内框选。");return;}
    const QRect local=ocrRegion.translated(-screen->geometry().topLeft());
    const QPixmap shot=screen->grabWindow(0,local.x(),local.y(),local.width(),local.height());
    if(shot.isNull()){ocrStatus->setText("屏幕截图失败；独占全屏游戏可能阻止桌面截图。");return;}
    ocrBusy=true;const QImage image=shot.toImage();
    QMetaObject::invokeMethod(ocrWorker,[worker=ocrWorker,image]{worker->recognize(image);},Qt::QueuedConnection);
 }
 void handleOcrText(const QString &text){
    const QString normalized=text.simplified();
    if(normalized.isEmpty()){pendingOcrText.clear();pendingOcrCount=0;return;}
    if(normalized==pendingOcrText)++pendingOcrCount;else{pendingOcrText=normalized;pendingOcrCount=1;}
    if(pendingOcrCount>=2&&normalized!=lastRequestedText){lastRequestedText=normalized;requestTranslation(normalized);}
 }
 void requestTranslation(const QString &original){
    if(!network||!translationProvider)return;
    if(translationBusy){queuedTranslationText=original;return;}
    lastOriginal=original;
    if(ocrLanguage==QStringLiteral("zh-Hans")){lastTranslated=original;refreshSubtitle();ocrStatus->setText("识别文本已是简体中文，直接显示。");return;}
    translationBusy=true;ocrStatus->setText("识别到文字，正在请求 "+translationProvider->name()+" 在线翻译…");
    QNetworkReply *reply=network->get(translationProvider->buildRequest(original,ocrLanguage));
    QTimer::singleShot(6000,reply,[reply]{if(!reply->isFinished())reply->abort();});
    connect(reply,&QNetworkReply::finished,this,[this,reply]{
        translationBusy=false;
        if(reply->error()!=QNetworkReply::NoError){ocrStatus->setText("翻译请求失败："+reply->errorString());reply->deleteLater();}
        else {
            QString parseError;
            const QString raw=translationProvider->parseResponse(reply->readAll(),&parseError);reply->deleteLater();
            QTextDocument html;html.setHtml(raw);lastTranslated=html.toPlainText().simplified();
            if(lastTranslated.isEmpty())ocrStatus->setText(parseError.isEmpty()?"翻译服务没有返回有效译文。":parseError);
            else {refreshSubtitle();ocrStatus->setText("OCR 识别与在线翻译完成。");}
        }
        if(!queuedTranslationText.isEmpty()){const QString next=queuedTranslationText;queuedTranslationText.clear();requestTranslation(next);}
    });
}
void refreshSubtitle(){
    if(lastTranslated.isEmpty())return;
    if(!subtitle)subtitle=new SubtitleOverlay(this);
    QSettings settings;subtitle->setOpacity(settings.value("subtitle/opacity",90).toInt()/100.0);subtitle->setFontSize(settings.value("subtitle/fontSize",19).toInt());
    if(ocrRegion.isValid())subtitle->setDefaultScreen(QGuiApplication::screenAt(ocrRegion.center()));
    subtitle->setSubtitle(lastOriginal,lastTranslated,showOriginalCheck&&showOriginalCheck->isChecked());
 }
void logRuntimeEvent(const QString &details) {
    const QString connection = "runtime_ui_" + QString::number(reinterpret_cast<quintptr>(QThread::currentThreadId()));
    QSqlDatabase db;
    if (!openDb(db, dbPath(runtimeDir()), connection)) {
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connection);
        return;
    }
    {
        QSqlQuery query(db);
        query.prepare("INSERT INTO runtime_events(time,process,details,pid,kind) VALUES(?,?,?,?,?)");
        query.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
        query.addBindValue(gameProcess.program().isEmpty() ? QString("Luan") : QFileInfo(gameProcess.program()).fileName());
        query.addBindValue(details);
        query.addBindValue(activeGamePid);
        query.addBindValue("生命周期");
        query.exec();
    }
    db.close();
    db = QSqlDatabase();
    QSqlDatabase::removeDatabase(connection);
}
void flushRuntimeEvents() {
    if (pendingRuntimeEvents.isEmpty()) return;
    const QString connection = "runtime_batch_" + QString::number(reinterpret_cast<quintptr>(QThread::currentThreadId()));
    QSqlDatabase db;
    if (!openDb(db, dbPath(runtimeDir()), connection)) {
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connection);
        return;
    }
    int written = 0;
    bool transactionStarted = false;
    bool committed = false;
    QQueue<RuntimeEvent> failed;
    QQueue<RuntimeEvent> processedEvents;
    {
        QSqlQuery begin(db);
        transactionStarted = begin.exec("BEGIN IMMEDIATE");
        if (transactionStarted) {
            QSqlQuery query(db);
            if (query.prepare("INSERT INTO runtime_events(time,process,details,pid,kind) VALUES(?,?,?,?,?)")) {
                int processed = 0;
                while (!pendingRuntimeEvents.isEmpty() && processed < 500) {
                    const RuntimeEvent event = pendingRuntimeEvents.dequeue();
                    processedEvents.enqueue(event);
                    query.addBindValue(event.time.toString(Qt::ISODateWithMs));
                    query.addBindValue(QString("PID %1").arg(event.pid));
                    query.addBindValue(QString("[%1] %2").arg(event.kind, event.detail));
                    query.addBindValue(event.pid);
                    query.addBindValue(event.kind);
                    if (query.exec()) ++written;
                    else failed.enqueue(event);
                    query.finish();
                    ++processed;
                }
                QSqlQuery commit(db);
                committed = commit.exec("COMMIT");
            }
        }
    }
    if (transactionStarted && !committed) {
        QSqlQuery rollback(db);
        rollback.exec("ROLLBACK");
        written = 0;
        while (!processedEvents.isEmpty()) pendingRuntimeEvents.prepend(processedEvents.takeLast());
    } else {
        while (!failed.isEmpty()) pendingRuntimeEvents.prepend(failed.takeLast());
    }
    db.close();
    db = QSqlDatabase();
    QSqlDatabase::removeDatabase(connection);
    if (runtimeInfo && written > 0)
        runtimeInfo->setText(QString("已写入运行事件 · 最近批次 %1 条").arg(written));
}
void launchSelectedGame(){if(gameProcess.state()!=QProcess::NotRunning||runtimeMonitor.isRunning()){QMessageBox::information(this,"游戏正在运行","当前游戏进程或其子进程仍在运行，请先结束当前游戏进程树。");return;}activeGamePid=0;const QString path=gamePath->text().trimmed();QFileInfo fi(path);if(path.isEmpty()||!fi.exists()||!fi.isFile()||fi.suffix().compare("exe",Qt::CaseInsensitive)!=0){QMessageBox::warning(this,"无法启动","请先浏览选择一个存在的 Windows EXE 程序。",QMessageBox::Ok);return;}gameProcess.setProgram(fi.absoluteFilePath());gameProcess.setWorkingDirectory(fi.absolutePath());gameProcess.setArguments(QProcess::splitCommand(gameArgs->text()));gameProcess.start();if(!gameProcess.waitForStarted(5000)){gameProcessInfo->setText("启动失败："+gameProcess.errorString());QMessageBox::warning(this,"启动失败",gameProcess.errorString(),QMessageBox::Ok);return;}activeGamePid=gameProcess.processId();launchGameBtn->setEnabled(false);stopGameBtn->setEnabled(true);gameProcessInfo->setText(QString("运行中 · PID %1 · %2").arg(activeGamePid).arg(fi.fileName()));status->setText("● 游戏运行中");logRuntimeEvent(QString("由 Luan 启动游戏，PID=%1，路径=%2").arg(gameProcess.processId()).arg(fi.absoluteFilePath()));runtimeMonitor.startForProcess(static_cast<quint32>(activeGamePid));if(runtimeInfo)runtimeInfo->setText("正在监控游戏进程树；文件、注册表和网络事件依赖 Sysmon 配置。");}

 void buildScan(){auto*w=makePage("字符串扫描","扫描结果直接写入本地 SQLite；界面只按页读取，不会一次性加载全部结果。");auto*p=new QFrame;p->setObjectName("panel");auto*pl=new QVBoxLayout(p);auto*r=new QHBoxLayout;filePath=new QLineEdit;filePath->setPlaceholderText("选择 EXE 或 DLL 文件…");auto*browse=new QPushButton("浏览文件");browse->setObjectName("secondary");connect(browse,&QPushButton::clicked,this,[this]{auto p=QFileDialog::getOpenFileName(this,"选择文件",QString(),"可执行文件 (*.exe *.dll);;所有文件 (*.*)");if(!p.isEmpty())filePath->setText(p);});scanBtn=new QPushButton("开始扫描");scanBtn->setObjectName("primary");connect(scanBtn,&QPushButton::clicked,this,[this]{startScan();});cancelScanBtn=new QPushButton("取消扫描");cancelScanBtn->setObjectName("secondary");cancelScanBtn->setEnabled(false);connect(cancelScanBtn,&QPushButton::clicked,this,[this]{if(scanCancel)scanCancel->store(true);cancelScanBtn->setEnabled(false);status->setText("正在取消扫描…");});r->addWidget(filePath,1);r->addWidget(browse);r->addWidget(scanBtn);r->addWidget(cancelScanBtn);pl->addLayout(r);auto*folderRow=new QHBoxLayout;fileLabel=new QLabel("数据目录："+stringsDir());fileLabel->setObjectName("muted");auto*open=new QPushButton("打开目录");open->setObjectName("secondary");connect(open,&QPushButton::clicked,this,[this]{openFolder(stringsDir());});folderRow->addWidget(fileLabel,1);folderRow->addWidget(open);pl->addLayout(folderRow);progress=new QProgressBar;progress->setRange(0,0);progress->hide();pl->addWidget(progress);auto*searchRow=new QHBoxLayout;stringSearch=new QLineEdit;stringSearch->setPlaceholderText("输入要搜索的字符串…");auto*search=new QPushButton("搜索");search->setObjectName("secondary");connect(search,&QPushButton::clicked,this,[this]{stringPage=0;loadStrings();});connect(stringSearch,&QLineEdit::returnPressed,this,[this]{stringPage=0;loadStrings();});searchRow->addWidget(stringSearch,1);searchRow->addWidget(search);pl->addLayout(searchRow);stringsTable=createDataTable();stringsTable->setColumnCount(2);stringsTable->setHorizontalHeaderLabels({"页内序号","识别到的字符串"});stringsTable->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);stringsTable->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents);stringsTable->setAlternatingRowColors(true);stringsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);stringsTable->setSelectionBehavior(QAbstractItemView::SelectRows);auto*nav=new QHBoxLayout;stringInfo=new QLabel("尚无查询");stringInfo->setObjectName("muted");stringPrev=new QPushButton("上一页");stringNext=new QPushButton("下一页");for(auto*x:{stringPrev,stringNext})x->setObjectName("secondary");connect(stringPrev,&QPushButton::clicked,this,[this]{if(stringPage>0){--stringPage;loadStrings();}});connect(stringNext,&QPushButton::clicked,this,[this]{++stringPage;loadStrings();});nav->addWidget(stringInfo,1);nav->addWidget(stringPrev);nav->addWidget(stringNext);pl->addWidget(stringsTable,1);pl->addLayout(nav);qobject_cast<QVBoxLayout*>(w->layout())->addWidget(p,1);pages->addWidget(w);}
 void buildRuntime(){auto*w=makePage("运行行为","运行事件使用独立数据库；搜索和分页不会把全部历史记录载入内存。");auto*p=new QFrame;p->setObjectName("panel");auto*l=new QVBoxLayout(p);auto*row=new QHBoxLayout;auto*dir=new QLabel("数据目录："+runtimeDir());dir->setObjectName("muted");auto*open=new QPushButton("打开目录");open->setObjectName("secondary");connect(open,&QPushButton::clicked,this,[this]{openFolder(runtimeDir());});exportRuntimeBtn=new QPushButton("导出 CSV");exportRuntimeBtn->setObjectName("secondary");connect(exportRuntimeBtn,&QPushButton::clicked,this,[this]{const QString output=QFileDialog::getSaveFileName(this,"导出运行事件",QDir::homePath()+"/Luan-runtime-events.csv","CSV 文件 (*.csv)");if(output.isEmpty())return;exportRuntimeBtn->setEnabled(false);runtimeInfo->setText("正在导出运行事件…");const QString db=dbPath(runtimeDir());exportWatcher.setFuture(QtConcurrent::run([db,output]{return exportRuntimeCsv(db,output);}));});row->addWidget(dir,1);row->addWidget(open);row->addWidget(exportRuntimeBtn);l->addLayout(row);runtimeSearch=new QLineEdit;runtimeSearch->setPlaceholderText("按 PID、事件类型、进程名或事件详情搜索…");auto*sr=new QPushButton("搜索");sr->setObjectName("secondary");connect(sr,&QPushButton::clicked,this,[this]{runtimePage=0;loadRuntime();});connect(runtimeSearch,&QLineEdit::returnPressed,this,[this]{runtimePage=0;loadRuntime();});auto*searchRow=new QHBoxLayout;searchRow->addWidget(runtimeSearch,1);searchRow->addWidget(sr);l->addLayout(searchRow);runtimeTable=createDataTable();runtimeTable->setColumnCount(1);runtimeTable->setHorizontalHeaderLabels({"事件内容"});runtimeTable->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);runtimeTable->setAlternatingRowColors(true);runtimeTable->setEditTriggers(QAbstractItemView::NoEditTriggers);runtimeInfo=new QLabel("运行行为监控引擎尚未移植；数据库和分页搜索入口已准备好。");runtimeInfo->setObjectName("muted");auto*nav=new QHBoxLayout;runtimePrev=new QPushButton("上一页");runtimeNext=new QPushButton("下一页");for(auto*x:{runtimePrev,runtimeNext})x->setObjectName("secondary");connect(runtimePrev,&QPushButton::clicked,this,[this]{if(runtimePage>0){--runtimePage;loadRuntime();}});connect(runtimeNext,&QPushButton::clicked,this,[this]{++runtimePage;loadRuntime();});nav->addWidget(runtimeInfo,1);nav->addWidget(runtimePrev);nav->addWidget(runtimeNext);l->addWidget(runtimeTable,1);l->addLayout(nav);qobject_cast<QVBoxLayout*>(w->layout())->addWidget(p,1);pages->addWidget(w);}
 void buildSettings(){
    auto *w=makePage("设置","配置 OCR 采样、字幕显示和本地数据目录。设置会自动保存。");
    auto *panel=new QFrame;panel->setObjectName("panel");
    auto *layout=new QVBoxLayout(panel);layout->setContentsMargins(22,20,22,20);layout->setSpacing(16);
    auto *ocrTitle=new QLabel("OCR 识别");ocrTitle->setStyleSheet("font-size:17px;font-weight:700;color:#f4f7fc");
    auto *intervalRow=new QHBoxLayout;auto *intervalLabel=new QLabel("屏幕采样间隔");intervalLabel->setObjectName("muted");
    auto *interval=new QSpinBox;interval->setRange(400,3000);interval->setSingleStep(100);interval->setSuffix(" ms");
    {QSettings settings;interval->setValue(settings.value("ocr/interval",800).toInt());}
    connect(interval,qOverload<int>(&QSpinBox::valueChanged),this,[this](int value){QSettings settings;settings.setValue("ocr/interval",value);ocrTimer.setInterval(value);});
    intervalRow->addWidget(intervalLabel);intervalRow->addStretch();intervalRow->addWidget(interval);
    auto *subtitleTitle=new QLabel("悬浮字幕");subtitleTitle->setStyleSheet("font-size:17px;font-weight:700;color:#f4f7fc");
    auto *opacityRow=new QHBoxLayout;auto *opacityLabel=new QLabel("字幕不透明度");opacityLabel->setObjectName("muted");
    auto *opacity=new QSlider(Qt::Horizontal);opacity->setRange(25,100);opacity->setMaximumWidth(260);
    auto *opacityValue=new QLabel;opacityValue->setObjectName("muted");
    {QSettings settings;opacity->setValue(settings.value("subtitle/opacity",90).toInt());}
    opacityValue->setText(QString("%1%").arg(opacity->value()));
    connect(opacity,&QSlider::valueChanged,this,[this,opacityValue](int value){QSettings settings;settings.setValue("subtitle/opacity",value);opacityValue->setText(QString("%1%").arg(value));if(subtitle)subtitle->setOpacity(value/100.0);});
    opacityRow->addWidget(opacityLabel);opacityRow->addStretch();opacityRow->addWidget(opacity);opacityRow->addWidget(opacityValue);
    auto *resetRegion=new QPushButton("清除已保存的 OCR 区域");resetRegion->setObjectName("secondary");
    connect(resetRegion,&QPushButton::clicked,this,[this]{stopOcr();ocrRegion=QRect();QSettings settings;settings.remove("ocr/region");ocrRegionLabel->setText("尚未选择识别区域");startOcrBtn->setEnabled(false);ocrStatus->setText("已清除识别区域。");});
    auto *fontRow=new QHBoxLayout;auto *fontLabel=new QLabel("字幕字体大小");fontLabel->setObjectName("muted");
    auto *fontSize=new QSlider(Qt::Horizontal);fontSize->setRange(12,36);fontSize->setMaximumWidth(260);
    auto *fontValue=new QLabel;fontValue->setObjectName("muted");
    {QSettings settings;fontSize->setValue(settings.value("subtitle/fontSize",19).toInt());}
    fontValue->setText(QString("%1 pt").arg(fontSize->value()));
    connect(fontSize,&QSlider::valueChanged,this,[this,fontValue](int value){QSettings settings;settings.setValue("subtitle/fontSize",value);fontValue->setText(QString("%1 pt").arg(value));if(subtitle)subtitle->setFontSize(value);});
    fontRow->addWidget(fontLabel);fontRow->addStretch();fontRow->addWidget(fontSize);fontRow->addWidget(fontValue);
    auto *dataTitle=new QLabel("本地数据");dataTitle->setStyleSheet("font-size:17px;font-weight:700;color:#f4f7fc");
    auto *paths=new QLabel(QStringList{QString("字符串数据库：%1").arg(dbPath(stringsDir())),QString("运行事件数据库：%1").arg(dbPath(runtimeDir()))}.join(QChar(10)));
    paths->setObjectName("muted");paths->setWordWrap(true);
    auto *dataActions=new QHBoxLayout;auto *openStrings=new QPushButton("打开字符串数据目录");openStrings->setObjectName("secondary");
    auto *openRuntime=new QPushButton("打开运行事件目录");openRuntime->setObjectName("secondary");
    connect(openStrings,&QPushButton::clicked,this,[this]{openFolder(stringsDir());});
    connect(openRuntime,&QPushButton::clicked,this,[this]{openFolder(runtimeDir());});
    dataActions->addWidget(openStrings);dataActions->addWidget(openRuntime);dataActions->addStretch();
    layout->addWidget(ocrTitle);layout->addLayout(intervalRow);layout->addWidget(subtitleTitle);layout->addLayout(opacityRow);layout->addWidget(resetRegion);layout->addLayout(fontRow);layout->addWidget(dataTitle);layout->addWidget(paths);layout->addLayout(dataActions);layout->addStretch();
    qobject_cast<QVBoxLayout*>(w->layout())->addWidget(panel,1);pages->addWidget(w);
}
void buildPlaceholder(QString title,QString desc){auto*w=makePage(title,desc);auto*p=new QFrame;p->setObjectName("panel");auto*l=new QVBoxLayout(p);auto*a=new QLabel("功能迁移中");a->setStyleSheet("font-size:18px;font-weight:700;color:#e8eef8");auto*b=new QLabel("此模块尚未纳入当前 C++ 构建。");b->setObjectName("muted");l->addWidget(a);l->addWidget(b);l->addStretch();qobject_cast<QVBoxLayout*>(w->layout())->addWidget(p,1);pages->addWidget(w);}
 void startScan(){QString p=filePath->text().trimmed();if(p.isEmpty()||!QFileInfo::exists(p)){QMessageBox::information(this,"需要选择文件","请先选择存在的 EXE 或 DLL 文件。");return;}if(scanWatcher.isRunning())return;activeSource=QFileInfo(p).fileName();scanCancel=std::make_shared<std::atomic_bool>(false);progress->setRange(0,1000);progress->setValue(0);progress->show();scanBtn->setEnabled(false);cancelScanBtn->setEnabled(true);status->setText("正在扫描 ASCII、UTF-8、UTF-16LE 和 GBK 字符串");const QString db=dbPath(stringsDir());auto cancel=scanCancel;scanWatcher.setFuture(QtConcurrent::run([this,p,db,cancel]{return StringScanner::scanFile(p,db,*cancel,[this](qint64 read,qint64 total,qint64 found){QMetaObject::invokeMethod(this,[this,read,total,found]{if(progress){progress->setRange(0,1000);progress->setValue(total>0?static_cast<int>((read*1000)/total):0);}status->setText(QString("扫描中 · %1 / %2 MiB · 新增 %3 条").arg(read/1048576).arg(total/1048576).arg(found));},Qt::QueuedConnection);});}));}
 void loadStrings(){if(stringWatcher.isRunning())return;stringInfo->setText("正在查询数据库…");stringPrev->setEnabled(false);stringNext->setEnabled(false);const QString p=dbPath(stringsDir()),k=stringSearch->text();const int page=stringPage;stringWatcher.setFuture(QtConcurrent::run([p,k,page]{return loadPage(p,"scan_results",k,page);}));}
 void loadRuntime(){if(runtimeWatcher.isRunning())return;runtimeInfo->setText("正在查询数据库…");runtimePrev->setEnabled(false);runtimeNext->setEnabled(false);const QString p=dbPath(runtimeDir()),k=runtimeSearch->text();const int page=runtimePage;runtimeWatcher.setFuture(QtConcurrent::run([p,k,page]{return loadPage(p,"runtime_events",k,page);}));}
 void fillTable(QTableWidget*t,const PageResult&r){t->setRowCount(0);for(int i=0;i<r.rows.size();++i){t->insertRow(i);if(t->columnCount()==2)t->setItem(i,0,new QTableWidgetItem(QString::number(i+1)));t->setItem(i,t->columnCount()-1,new QTableWidgetItem(r.rows[i]));}}
public:
 Window(){qRegisterMetaType<RuntimeEvent>("RuntimeEvent");setWindowTitle("Luan · Game Translator");resize(1180,760);setMinimumSize(920,640);QString ip=QCoreApplication::applicationDirPath()+"/luan.ico";if(QFileInfo::exists(ip))setWindowIcon(QIcon(ip));auto*root=new QWidget;root->setObjectName("root");auto*outer=new QHBoxLayout(root);outer->setContentsMargins(0,0,0,0);outer->setSpacing(0);auto*side=new QFrame;side->setObjectName("sidebar");side->setFixedWidth(225);auto*sl=new QVBoxLayout(side);sl->setContentsMargins(18,24,18,18);auto*brand=new QLabel("LUAN");brand->setObjectName("brand");auto*sub=new QLabel("GAME TRANSLATOR");sub->setStyleSheet("color:#6faeff;font-size:10px;font-weight:700;letter-spacing:2px");sl->addWidget(brand);sl->addWidget(sub);sl->addSpacing(28);pages=new QStackedWidget;buildHome();buildScan();buildRuntime();buildSettings();QStringList names={"游戏翻译","字符串扫描","运行行为","设置"};QList<QPushButton*> navButtons;for(int i=0;i<names.size();++i){auto*b=new QPushButton(names[i]);b->setCheckable(true);if(i==0)b->setObjectName("navActive");navButtons<<b;sl->addWidget(b);}for(int i=0;i<navButtons.size();++i){connect(navButtons[i],&QPushButton::clicked,this,[this,i,navButtons]{pages->setCurrentIndex(i);if(i==1&&!stringWatcher.isRunning())loadStrings();if(i==2&&!runtimeWatcher.isRunning())loadRuntime();for(int j=0;j<navButtons.size();++j){navButtons[j]->setObjectName(j==i?"navActive":"");navButtons[j]->style()->unpolish(navButtons[j]);navButtons[j]->style()->polish(navButtons[j]);}});}sl->addStretch();auto*foot=new QLabel("NATIVE WINDOWS BUILD\n游戏翻译 · 无需 Python");foot->setObjectName("muted");sl->addWidget(foot);auto*main=new QWidget;auto*ml=new QVBoxLayout(main);ml->setContentsMargins(0,0,0,0);auto*top=new QFrame;top->setStyleSheet("background:#0e1728;border-bottom:1px solid #202d43");top->setFixedHeight(58);auto*tl=new QHBoxLayout(top);auto*crumb=new QLabel("WORKSPACE  /  LUAN");crumb->setObjectName("muted");status=new QLabel("● 就绪");status->setStyleSheet("color:#6bd6a0;font-weight:600");tl->addWidget(crumb);tl->addStretch();tl->addWidget(status);ml->addWidget(top);ml->addWidget(pages,1);outer->addWidget(side);outer->addWidget(main,1);setCentralWidget(root);setStyleSheet(STYLE);
 network=new QNetworkAccessManager(this);translationProvider=std::make_unique<MyMemoryTranslationProvider>();ocrWorker=new OcrWorker;ocrWorker->moveToThread(&ocrThread);connect(&ocrThread,&QThread::finished,ocrWorker,&QObject::deleteLater);connect(ocrWorker,&OcrWorker::recognized,this,[this](const QString &text){ocrBusy=false;if(ocrActive)handleOcrText(text);});connect(ocrWorker,&OcrWorker::failed,this,[this](const QString &message){ocrBusy=false;ocrActive=false;ocrTimer.stop();startOcrBtn->setEnabled(ocrRegion.isValid());stopOcrBtn->setEnabled(false);ocrStatus->setText(message);});ocrThread.start();ocrTimer.setInterval(800);connect(&ocrTimer,&QTimer::timeout,this,[this]{captureOcrFrame();});
 connect(&runtimeMonitor,&RuntimeMonitor::eventCaptured,this,[this](const RuntimeEvent &event){pendingRuntimeEvents.enqueue(event);});
 connect(&runtimeMonitor,&RuntimeMonitor::monitorStatus,this,[this](const QString &message){if(runtimeInfo)runtimeInfo->setText(message);});
 connect(&runtimeMonitor,&RuntimeMonitor::processTreeFinished,this,[this]{if(runtimeInfo)runtimeInfo->setText("游戏及其子进程均已退出，运行行为监控结束。");if(launchGameBtn)launchGameBtn->setEnabled(true);if(stopGameBtn)stopGameBtn->setEnabled(false);status->setText("● 就绪");});
 runtimeFlushTimer.setInterval(250);connect(&runtimeFlushTimer,&QTimer::timeout,this,[this]{flushRuntimeEvents();});runtimeFlushTimer.start();runtimeRefreshTimer.setInterval(1500);connect(&runtimeRefreshTimer,&QTimer::timeout,this,[this]{if(pages->currentIndex()==2&&!runtimeWatcher.isRunning())loadRuntime();});runtimeRefreshTimer.start();
 connect(&gameProcess,&QProcess::finished,this,[this](int code,QProcess::ExitStatus exitStatus){launchGameBtn->setEnabled(!runtimeMonitor.isRunning());stopGameBtn->setEnabled(runtimeMonitor.isRunning());gameProcessInfo->setText(QString("游戏启动进程已退出 · 退出码 %1 · %2").arg(code).arg(exitStatus==QProcess::NormalExit?"正常退出":"异常结束"));status->setText(runtimeMonitor.isRunning()?"● 子进程监控中":"● 就绪");if(runtimeInfo&&runtimeMonitor.isRunning())runtimeInfo->setText("游戏启动器已退出；仍在跟踪由该游戏派生的子进程。");logRuntimeEvent(QString("游戏启动进程结束，退出码=%1，状态=%2").arg(code).arg(exitStatus==QProcess::NormalExit?"正常退出":"异常结束"));});
 connect(&gameProcess,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){if(e==QProcess::FailedToStart){launchGameBtn->setEnabled(true);stopGameBtn->setEnabled(false);gameProcessInfo->setText("启动失败："+gameProcess.errorString());status->setText("● 启动失败");logRuntimeEvent("游戏进程启动失败："+gameProcess.errorString());}});
 connect(&scanWatcher,&QFutureWatcher<ScanResult>::finished,this,[this]{auto r=scanWatcher.result();progress->hide();scanBtn->setEnabled(true);cancelScanBtn->setEnabled(false);status->setText("● 就绪");if(!r.error.isEmpty()){QMessageBox::warning(this,"扫描失败",r.error);return;}fileLabel->setText("数据目录："+stringsDir());stringPage=0;loadStrings();if(r.cancelled)QMessageBox::information(this,"扫描已取消",QString("扫描已取消，已保留此前写入的结果。新增 %1 条。").arg(r.count));else QMessageBox::information(this,"扫描完成",QString("扫描 %1 / %2 字节，新增 %3 条字符串。").arg(r.bytesRead).arg(r.totalBytes).arg(r.count));});
 connect(&stringWatcher,&QFutureWatcher<PageResult>::finished,this,[this]{auto r=stringWatcher.result();if(!r.error.isEmpty()){stringInfo->setText(r.error);return;}fillTable(stringsTable,r);qint64 pagesCount=(r.total+PAGE_SIZE-1)/PAGE_SIZE;stringInfo->setText(QString("共 %1 条 · 第 %2 / %3 页 · 每页最多 %4 条").arg(r.total).arg(r.total?stringPage+1:0).arg(pagesCount).arg(PAGE_SIZE));stringPrev->setEnabled(stringPage>0);stringNext->setEnabled((stringPage+1)*PAGE_SIZE<r.total);});
 connect(&exportWatcher,&QFutureWatcher<QString>::finished,this,[this]{const QString error=exportWatcher.result();exportRuntimeBtn->setEnabled(true);if(!error.isEmpty()){runtimeInfo->setText("CSV 导出失败："+error);QMessageBox::warning(this,"导出失败",error);}else{runtimeInfo->setText("运行事件 CSV 导出完成。");QMessageBox::information(this,"导出完成","运行事件已导出。");}});
 connect(&runtimeWatcher,&QFutureWatcher<PageResult>::finished,this,[this]{auto r=runtimeWatcher.result();if(!r.error.isEmpty()){runtimeInfo->setText(r.error);return;}fillTable(runtimeTable,r);qint64 pc=(r.total+PAGE_SIZE-1)/PAGE_SIZE;runtimeInfo->setText(QString("共 %1 条 · 第 %2 / %3 页 · 每页最多 %4 条").arg(r.total).arg(r.total?runtimePage+1:0).arg(pc).arg(PAGE_SIZE));runtimePrev->setEnabled(runtimePage>0);runtimeNext->setEnabled((runtimePage+1)*PAGE_SIZE<r.total);});
 }
~Window() override {stopOcr();if(scanCancel)scanCancel->store(true);scanWatcher.waitForFinished();exportWatcher.waitForFinished();runtimeFlushTimer.stop();runtimeRefreshTimer.stop();runtimeMonitor.requestStop();runtimeMonitor.wait(2500);flushRuntimeEvents();ocrThread.quit();ocrThread.wait();}
};
}
int main(int argc,char*argv[]){
#ifdef Q_OS_WIN
 SetCurrentProcessExplicitAppUserModelID(L"Freemya.Luan.GameTranslator");
#endif
 QApplication app(argc,argv);app.setApplicationName("Luan Game Translator");app.setOrganizationName("Freemya");QString ip=QCoreApplication::applicationDirPath()+"/luan.ico";if(QFileInfo::exists(ip))app.setWindowIcon(QIcon(ip));Window w;w.show();return app.exec();
}
