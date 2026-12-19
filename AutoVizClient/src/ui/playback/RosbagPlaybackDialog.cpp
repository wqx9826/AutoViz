#include "RosbagPlaybackDialog.h"

#include <QAction>
#include <QComboBox>
#include <QMenu>
#include <QStyle>
#include <QDir>
#include <QFrame>
#include <QToolButton>
#include "FilterCombo.h"
#include "CsvExportDialog.h"
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPainter>
#include "core/playback/CatalogScanner.h"
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QSlider>
#include <QSplitter>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "core/playback/LocalRosbagPlaybackSource.h"
#include "ui/theme/UiScaleManager.h"

namespace autoviz::ui::playback {
using namespace autoviz::playback;
namespace {

// The panel chevron sits on the right, separate from the tree's branch arrows.
class PanelToggle final : public QToolButton {
protected:
    void paintEvent(QPaintEvent* event) override
    {
        QToolButton::paintEvent(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.translate(width() / 2.0, height() / 2.0);
        const qreal unit = qMin(width(), height()) / 28.0;
        painter.scale(unit, isChecked() ? -unit : unit);
        painter.setPen(QPen(palette().buttonText().color(), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(QPolygonF() << QPointF(-4.5,-2) << QPointF(0,2.5) << QPointF(4.5,-2));
    }
};

QTreeWidget* stageTree(const QString& name)
{
    auto* tree = new QTreeWidget;
    tree->setObjectName(name);
    tree->setHeaderLabels({"任务 / 运动阶段", "包内起点"});
    tree->setExpandsOnDoubleClick(false);
    tree->setUniformRowHeights(true);
    tree->setIndentation(16);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    return tree;
}

enum RowRole { BeginRole = Qt::UserRole, EndRole, TaskRole, LabelRole };

void addRows(QTreeWidgetItem* parent, const QVector<NavigationPart>& rows, qint64 origin)
{
    int fragment = 0;
    for (const NavigationPart& part : rows) {
        auto* row = new QTreeWidgetItem(parent);
        const QString label = part.label.isEmpty() ? QStringLiteral("片段 %1").arg(++fragment) : part.label;
        const QString count = part.isTask || part.children.isEmpty()
            ? QString() : QStringLiteral(" ×%1").arg(part.children.size());
        row->setText(0, label + count);
        row->setText(1, playbackClockText(part.begin - origin, true));
        row->setData(0, BeginRole, part.begin);
        row->setData(0, EndRole, part.end);
        row->setData(0, TaskRole, part.isTask);
        row->setData(0, LabelRole, label);
        row->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        if (part.isTask) {
            QFont font = row->font(0);
            font.setBold(true);
            row->setFont(0, font);
        }
        row->setToolTip(0, label + " · " + row->text(1) + " – " + playbackClockText(part.end - origin, true));
        addRows(row, part.children, origin);
    }
}

void populate(QTreeWidget* tree, const Experiment& bag, bool expandTasks)
{
    tree->clear();
    addRows(tree->invisibleRootItem(), bag.navigation(), bag.origin);
    if (expandTasks) {
        for (int i=0; i<tree->topLevelItemCount(); ++i) {
            QTreeWidgetItem* row = tree->topLevelItem(i);
            if (row->data(0, TaskRole).toBool() && row->childCount()) row->setExpanded(true);
        }
    }
}

QTreeWidgetItem* activeChild(QTreeWidgetItem* parent, qint64 stamp)
{
    // Children are ordered by start time. Find the last one that has started.
    int lo = 0, hi = parent->childCount();
    while (lo < hi) {
        const int mid = lo + (hi-lo)/2;
        if (parent->child(mid)->data(0, BeginRole).toLongLong() <= stamp) lo = mid + 1;
        else hi = mid;
    }
    if (!lo) return nullptr;
    QTreeWidgetItem* item = parent->child(lo-1);
    return stamp <= item->data(0, EndRole).toLongLong() ? item : nullptr;
}
}

RosbagPlaybackDialog::RosbagPlaybackDialog(LocalRosbagPlaybackSource* source, QMainWindow* parent)
    : QDialog(parent), m_source(source)
{
    m_root = QSettings().value("playback/root").toString();
    setupUi(parent);
    qRegisterMetaType<QJsonArray>("QJsonArray");
    connect(source, &LocalRosbagPlaybackSource::validationProgress, this,
            [this](int p, const QString& msg) { m_progress->setValue(p); m_status->setText(msg); });
    connect(source, &LocalRosbagPlaybackSource::bagLoaded, this, &RosbagPlaybackDialog::updateInfo);
    connect(source, &LocalRosbagPlaybackSource::playbackStateChanged, this, &RosbagPlaybackDialog::updateState);
    connect(source, &LocalRosbagPlaybackSource::positionChanged, this, &RosbagPlaybackDialog::updatePosition);
    connect(source, &LocalRosbagPlaybackSource::errorOccurred, this, [this](const QString& error) {
        m_auto = false;
        m_status->setText(error);
        m_status->show();
        show();
    });
}

RosbagPlaybackDialog::~RosbagPlaybackDialog()
{
    for (CatalogScanner* scan : findChildren<CatalogScanner*>()) {
        scan->requestInterruption();
        scan->wait();
    }

}

void RosbagPlaybackDialog::setupUi(QMainWindow* window)
{
    const auto& scale = theme::UiScaleManager::instance();
    setWindowTitle(tr("回放数据 · 实验目录"));
    const QSize librarySize(scale.scaled(1050),scale.scaled(710));
    resize(m_root.isEmpty() ? QSize(scale.scaled(540),scale.scaled(340)) : librarySize);
    auto* layout = new QVBoxLayout(this);
    setObjectName("playbackLibrary");
    layout->setContentsMargins(18,16,18,16);
    layout->setSpacing(12);
    auto* welcome = new QWidget;
    welcome->setObjectName("catalogWelcome");
    auto* intro = new QVBoxLayout(welcome);
    intro->setSpacing(16);
    intro->addStretch();
    auto* icon = new QLabel;
    icon->setPixmap(style()->standardIcon(QStyle::SP_DirOpenIcon).pixmap(scale.scaled(52)));
    intro->addWidget(icon,0,Qt::AlignCenter);
    auto* headline = new QLabel(tr("打开实验数据"));
    headline->setFont(scale.font(scale.fontSizeTitle()+5,QFont::DemiBold));
    intro->addWidget(headline,0,Qt::AlignCenter);
    intro->addWidget(new QLabel(tr("选择存放 bag 的文件夹，自动查找所有子目录中的实验。")),0,Qt::AlignCenter);
    auto* first = new QPushButton(tr("选择实验文件夹"));
    first->setProperty("primary",true);
    first->setObjectName("firstFolder");
    first->setMinimumWidth(scale.scaled(172));
    intro->addWidget(first,0,Qt::AlignCenter);
    auto* single = new QPushButton(tr("直接播放单个 bag"));
    single->setObjectName("singleBag");
    intro->addWidget(single,0,Qt::AlignCenter);
    intro->addStretch();
    layout->addWidget(welcome,1);
    auto* library = new QWidget;
    library->setObjectName("catalogLibrary");
    auto* body = new QVBoxLayout(library);
    body->setContentsMargins(0,0,0,0);
    body->setSpacing(12);
    layout->addWidget(library,1);
    welcome->setVisible(m_root.isEmpty());
    library->setVisible(!m_root.isEmpty());

    auto* tools = new QHBoxLayout;
    auto* title = new QLabel(tr("实验文件夹"));
    title->setFont(scale.font(scale.fontSizeNormal(),QFont::DemiBold));
    tools->addWidget(title);
    m_path = new QLabel(QDir::toNativeSeparators(m_root));
    m_path->setObjectName("folderName");
    m_path->setToolTip(m_root);
    m_path->setTextFormat(Qt::PlainText);
    m_path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_path->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    tools->addWidget(m_path,1);
    auto* choose = new QPushButton(tr("更换文件夹"));
    auto* more = new QPushButton(tr("更多"));
    more->setObjectName("catalogMore");
    auto* menu = new QMenu(more);
    more->setMenu(menu);
    menu->addAction(tr("重新扫描文件夹"),this,&RosbagPlaybackDialog::refresh);
    menu->addAction(tr("直接播放单个 bag…"),this,&RosbagPlaybackDialog::chooseBag);
    m_export = menu->addAction(tr("导出目录网页…"));
    m_export->setEnabled(false);
    menu->addSeparator();
    m_merge = menu->addAction(tr("折叠内容相同的副本"));
    m_merge->setObjectName("catalogMergeDuplicates");
    m_merge->setCheckable(true);
    m_merge->setChecked(true);
    connect(m_merge,&QAction::toggled,this,&RosbagPlaybackDialog::filter);
    connect(m_export,&QAction::triggered,this,[this] {
        const QString path = QFileDialog::getSaveFileName(this,tr("导出完整实验目录"),
            QDir(m_root).filePath("实验Bag目录.html"),tr("HTML 网页 (*.html)"));
        if (path.isEmpty()) return;
        QString error;
        m_status->setText(m_catalog.exportHtml(path,error) ? tr("已导出 %1").arg(path) : error);
        m_status->show();
    });
    tools->addWidget(choose);
    tools->addWidget(more);
    body->addLayout(tools);
    connect(single,&QPushButton::clicked,this,&RosbagPlaybackDialog::chooseBag);
    const auto selectFolder = [this,welcome,library,librarySize] {
        const QString path = QFileDialog::getExistingDirectory(this,tr("选择实验文件夹"),m_root);
        if (path.isEmpty()) return;
        m_root = path;
        QSettings().setValue("playback/root",path);
        m_path->setText(QDir::toNativeSeparators(path));
        m_path->setToolTip(path);
        if (welcome->isVisible()) {
            const QPoint center = geometry().center();
            welcome->hide();
            library->show();
            resize(librarySize);
            move(center - rect().center());
        }
        m_catalog = {};
        m_search->clear();
        m_date->setCurrentIndex(0);
        m_type->setCurrentIndex(0);
        filter();
        refresh();
    };
    connect(first,&QPushButton::clicked,this,selectFolder);
    connect(choose,&QPushButton::clicked,this,selectFolder);
    auto* split = new QSplitter;
    split->setChildrenCollapsible(false);
    auto* left = new QWidget(split);
    auto* browse = new QVBoxLayout(left);
    browse->setContentsMargins(0,0,12,0);
    browse->setSpacing(10);
    auto* listTitle = new QHBoxLayout;
    auto* select = new QLabel(tr("选择实验"));
    select->setFont(scale.font(scale.fontSizeTitle()+1,QFont::DemiBold));
    listTitle->addWidget(select);
    m_counts = new QLabel;
    m_counts->setObjectName("catalogCount");
    listTitle->addWidget(m_counts);
    m_refreshStatus = new QLabel;
    m_refreshStatus->setObjectName("catalogScanStatus");
    m_refreshStatus->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
    m_refreshStatus->setTextFormat(Qt::PlainText);
    m_refreshStatus->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    listTitle->addWidget(m_refreshStatus,1);
    browse->addLayout(listTitle);
    auto* filters = new QHBoxLayout;
    m_search = new QLineEdit;
    m_search->setObjectName("catalogSearch");
    m_search->setPlaceholderText(tr("搜索实验、包名或任务号"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumHeight(scale.scaled(30));
    filters->addWidget(m_search, 1);
    m_date = new FilterCombo;
    m_date->setObjectName("catalogDate");
    m_type = new FilterCombo;
    m_type->setObjectName("catalogType");
    m_date->addItem(tr("全部日期"));
    m_type->addItem(tr("全部类型"));
    for (QComboBox* box : {m_date,m_type}) {
        filters->addWidget(box);
        connect(box, &QComboBox::currentTextChanged, this, &RosbagPlaybackDialog::filter);
    }
    browse->addLayout(filters);
    connect(m_search,&QLineEdit::textChanged,this,&RosbagPlaybackDialog::filter);
    m_list = new QTreeWidget;
    browse->addWidget(m_list,1);
    m_emptyList = new QLabel;
    m_emptyList->setAlignment(Qt::AlignCenter);
    m_emptyList->setWordWrap(true);
    m_emptyList->hide();
    browse->addWidget(m_emptyList,1);
    m_list->setObjectName("catalogBags");
    m_list->setRootIsDecorated(false);
    m_list->setAlternatingRowColors(true);
    m_list->setHeaderLabels({tr("录制时间 · 北京时间"),tr("实验内容"),tr("时长")});
    m_list->header()->setStretchLastSection(false);
    m_list->header()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(1,QHeaderView::Stretch);
    m_list->header()->setSectionResizeMode(2,QHeaderView::ResizeToContents);
    connect(m_list,&QTreeWidget::itemSelectionChanged,this,&RosbagPlaybackDialog::preview);
    connect(m_list,&QTreeWidget::itemDoubleClicked,this,[this] {
        if (selected()) open(*selected(), 0);
    });
    auto* right = new QWidget(split);
    m_detailsPane = right;
    auto* panel = new QVBoxLayout(right);
    panel->setContentsMargins(12,0,0,0);
    panel->setSpacing(10);
    right->setMinimumWidth(scale.scaled(330));
    m_summary = new QLabel;
    m_summary->setFont(scale.font(scale.fontSizeTitle(),QFont::DemiBold));
    m_summary->setTextFormat(Qt::PlainText);
    m_summary->setWordWrap(true);
    panel->addWidget(m_summary);
    m_csv = new QPushButton(tr("导出 CSV"));
    m_csv->setObjectName("exportCsv");
    m_csv->setEnabled(false);
    connect(m_csv,&QPushButton::clicked,this,&RosbagPlaybackDialog::exportCsv);
    m_bagPath = new QLabel;
    m_bagPath->setObjectName("catalogPath");
    m_bagPath->setTextFormat(Qt::PlainText);
    m_bagPath->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_bagPath->setWordWrap(true);
    m_bagPath->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    panel->addWidget(m_bagPath);
    auto* actions = new QHBoxLayout;
    actions->setSpacing(10);
    m_playSelected = new QPushButton(tr("从头播放"));
    m_playSelected->setProperty("primary",true);
    m_playSelected->setObjectName("playSelected");
    m_playSelected->setEnabled(false);
    connect(m_playSelected,&QPushButton::clicked,this,[this]{
        if (selected()) open(*selected(),0);
    });
    actions->addWidget(m_playSelected,1);
    actions->addWidget(m_csv,1);
    panel->addLayout(actions);
    panel->addSpacing(4);
    auto* tabs = new QTabWidget;
    m_stages = stageTree("catalogStages");
    m_details = new QPlainTextEdit;
    m_details->setReadOnly(true);
    auto* stagesPage = new QWidget;
    auto* stageLayout = new QVBoxLayout(stagesPage);
    stageLayout->setContentsMargins(0,6,0,0);
    auto* hint = new QLabel(tr("点名称从该处播放，点箭头展开或收起"));
    hint->setObjectName("stageHint");
    stageLayout->addWidget(hint);
    stageLayout->addWidget(m_stages,1);
    tabs->addTab(stagesPage,tr("实验阶段"));
    tabs->addTab(m_details,tr("数据详情"));
    panel->addWidget(tabs,1);
    split->setSizes({600,415});
    body->addWidget(split,1);
    connect(m_stages,&QTreeWidget::itemClicked,this,[this](QTreeWidgetItem* row) {
        if (selected()) open(*selected(),row->data(0,BeginRole).toLongLong());
    });
    m_progress = new QProgressBar;
    m_progress->setRange(0,100);
    m_progress->hide();
    layout->addWidget(m_progress);
    m_status = new QLabel(tr("请选择实验或加载单包"));
    m_status->setWordWrap(true);
    m_status->setTextFormat(Qt::PlainText);
    layout->addWidget(m_status);
    m_transport = new QWidget;
    m_transport->setObjectName("activeTransport");
    auto* controls = new QHBoxLayout(m_transport);
    controls->setContentsMargins(0,0,0,0);
    m_position = new QSlider(Qt::Horizontal);
    m_position->setRange(0,100000);
    m_time = new QLabel("00:00 / 00:00");
    controls->addWidget(m_position,1);
    controls->addWidget(m_time);
    m_cancel = new QPushButton(tr("取消加载"));
    m_pause = new QPushButton(tr("暂停"));
    m_stop = new QPushButton(tr("停止"));
    m_start = new QPushButton(tr("播放当前包"));
    for (QPushButton* button : {m_cancel,m_pause,m_stop,m_start}) {
        controls->addWidget(button);
        button->setAutoDefault(false);
    }
    layout->addWidget(m_transport);
    connect(m_position,&QSlider::sliderPressed,this,[this]{m_dragging=true;});
    connect(m_position,&QSlider::sliderReleased,this,[this]{
        m_dragging=false;
        m_source->seek(qRound64(m_source->bagInfo().durationNs() * (m_position->value()/100000.0)));
    });
    connect(m_start,&QPushButton::clicked,this,[this]{playAt(0);});
    connect(m_pause,&QPushButton::clicked,this,[this]{
        if (m_source->state()==PlaybackState::Playing) m_source->pause();
        else m_source->play();
    });
    connect(m_stop,&QPushButton::clicked,m_source,&LocalRosbagPlaybackSource::stop);
    connect(m_cancel,&QPushButton::clicked,this,[this]{
        m_auto = false;
        m_source->cancelLoad();
    });

    auto* frame = new QFrame(window);
    m_panel = frame;
    m_panel->setObjectName("phasePanel");
    auto* stages = new QVBoxLayout(frame);
    stages->setContentsMargins(7,4,7,4);
    stages->setSpacing(2);
    auto* heading = new QHBoxLayout;
    heading->setSpacing(2);
    m_stageTitle = new QPushButton;
    m_stageTitle->setObjectName("phaseTitle");
    m_stageTitle->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    m_stageTitle->setCursor(Qt::PointingHandCursor);
    m_stageTitle->setAutoDefault(false);
    m_stageTitle->setFixedHeight(scale.scaled(29));
    auto* titleLayout = new QHBoxLayout(m_stageTitle);
    titleLayout->setContentsMargins(0,0,6,0);
    titleLayout->addStretch();
    m_taskTime = new QLabel;
    m_taskTime->setObjectName("phaseTaskTime");
    m_taskTime->setAttribute(Qt::WA_TransparentForMouseEvents);
    titleLayout->addWidget(m_taskTime);
    heading->addWidget(m_stageTitle,1);
    m_toggle = new PanelToggle;
    m_toggle->setObjectName("phaseToggle");
    m_toggle->setCheckable(true);
    m_toggle->setCursor(Qt::PointingHandCursor);
    m_toggle->setFixedSize(scale.scaled(29),scale.scaled(29));
    m_toggle->setToolTip(tr("展开实验阶段"));
    m_toggle->setAccessibleName(m_toggle->toolTip());
    heading->addWidget(m_toggle);
    stages->addLayout(heading);
    connect(m_stageTitle,&QPushButton::clicked,this,[this]{
        if (m_toggle->isChecked() && m_nav->rootIndex().isValid())
            playAt(m_nav->rootIndex().data(BeginRole).toLongLong());
        else
            m_toggle->click();
    });
    m_nav = stageTree("phaseNavigation");
    m_nav->setHeaderHidden(true);
    m_nav->setFrameShape(QFrame::NoFrame);
    m_nav->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_nav->setMinimumHeight(0);
    m_nav->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
    m_nav->hide();
    stages->addWidget(m_nav,1);
    connect(m_toggle,&QToolButton::toggled,this,[this](bool expanded){
        m_toggle->setToolTip(expanded ? tr("收起实验阶段") : tr("展开实验阶段"));
        m_toggle->setAccessibleName(m_toggle->toolTip());
        m_nav->setVisible(expanded);
        highlightStage();
        resizeStages();
        if (expanded && m_marked) m_nav->scrollToItem(m_marked);
    });
    const auto onExpansion = [this] {
        resizeStages();
        highlightStage();
    };
    connect(m_nav,&QTreeWidget::itemExpanded,this,onExpansion);
    connect(m_nav,&QTreeWidget::itemCollapsed,this,onExpansion);
    leavePlayback();
    connect(m_nav,&QTreeWidget::itemClicked,this,[this](QTreeWidgetItem* row){
        playAt(row->data(0,BeginRole).toLongLong());
    });
    for (QPushButton* button : findChildren<QPushButton*>()) button->setAutoDefault(false);
    connect(m_search,&QLineEdit::returnPressed,this,[this]{m_list->setFocus();});
    updateState(PlaybackState::Empty,{});
}

void RosbagPlaybackDialog::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);
    if (!m_scan) refresh();
}

void RosbagPlaybackDialog::refresh()
{
    if (m_root.isEmpty()) {
        m_refreshStatus->clear();
        return;
    }
    if (m_scan) m_scan->requestInterruption();
    auto* scan = new CatalogScanner(m_root,this);
    m_scan = scan;
    m_export->setEnabled(false);
    m_refreshStatus->setProperty("scanning",true);
    m_refreshStatus->setText(tr("正在查找 bag…"));
    if (m_catalog.entries().isEmpty()) m_emptyList->setText(tr("正在查找实验数据…"));
    connect(scan,&CatalogScanner::progress,this,[this,scan](const QString& message) {
        if (m_scan == scan) m_refreshStatus->setText(message);
    });
    connect(scan,&CatalogScanner::snapshot,this,
            [this,scan](const QJsonArray& rows,const QString& status,bool complete) {
        if (m_scan != scan) return;
        const bool normal = complete && status.startsWith("新扫描") && status.count("·")==1;
        m_refreshStatus->setText(normal ? QString() : m_refreshStatus->fontMetrics().elidedText(status,Qt::ElideRight,230));
        m_counts->setToolTip(status);
        m_refreshStatus->setToolTip(status);
        m_refreshStatus->setProperty("scanning",!complete);
        if (complete || m_catalog.entries().size() < rows.size()) applySnapshot(rows);
        m_export->setEnabled(complete && !rows.isEmpty() && QDir(m_root).exists());
    });
    connect(scan,&QThread::finished,this,[this,scan] {
        if (m_scan == scan) m_scan = nullptr;
        scan->deleteLater();
    });
    scan->start();
}

void RosbagPlaybackDialog::applySnapshot(const QJsonArray& rows)
{
    const QByteArray previousHash = m_catalog.contentHash();
    m_catalog.replace(m_root,rows);
    if (previousHash == m_catalog.contentHash()) return; // keep expanded rows and scroll position
    QStringList dates, labels;
    for (const Bag& bag : m_catalog.entries()) {
        if (!bag.date.isEmpty()) dates << bag.date;
        labels << bag.labels;
    }
    const auto loadChoices = [](QComboBox* box, const QString& all, QStringList values) {
        QSignalBlocker block(box);
        const QString previous = box->currentText();
        values.removeDuplicates();
        box->clear();
        box->addItem(all);
        box->addItems(values);
        box->setCurrentIndex(qMax(0,box->findText(previous)));
        box->setMinimumWidth(box->sizeHint().width());
        box->updateGeometry();
    };
    loadChoices(m_date,tr("全部日期"),dates);
    loadChoices(m_type,tr("全部类型"),labels);
    filter();
    layout()->activate();
}

void RosbagPlaybackDialog::filter()
{
    const QString key = m_list->currentItem() ? m_list->currentItem()->data(1,Qt::UserRole).toString() : QString();
    QString query = m_search->text().toLower().simplified();
    query.replace(QRegularExpression(QStringLiteral("任务号 +(?=[0-9])")), QStringLiteral("任务号"));
    const QStringList terms = query.split(' ', Qt::SkipEmptyParts);
    QSet<QString> seen;
    m_list->clear();
    QTreeWidgetItem* saved = nullptr;
    const QVector<Bag>& bags = m_catalog.entries();
    for (int i=0; i<bags.size(); ++i) {
        const Bag& bag = bags[i];
        if (m_date->currentIndex()>0 && bag.date!=m_date->currentText()) continue;
        if (m_type->currentIndex()>0 && !bag.labels.contains(m_type->currentText())) continue;
        bool matches = true;
        for (const QString& term : terms) {
            if (term.startsWith("任务号") && term.size()>3)
                matches &= bag.labels.contains("任务号 " + term.mid(3));
            else matches &= bag.search.contains(term);
        }
        if (!matches || (m_merge->isChecked() && !bag.group.isEmpty() && seen.contains(bag.group))) continue;
        seen.insert(bag.group);
        auto* row = new QTreeWidgetItem(m_list, {bag.date + " " + bag.clock,
            bag.problem.isEmpty() ? bag.title : "⚠ " + bag.problem,
            playbackClockText(qint64(bag.duration)*1000000000)});
        row->setData(0,Qt::UserRole,i);
        row->setData(1,Qt::UserRole,bag.key);
        row->setToolTip(0,bag.key);
        row->setToolTip(1,bag.title);
        if (bag.key == key) saved = row;
    }
    m_counts->setText(tr("%1 条").arg(m_list->topLevelItemCount()));
    m_list->setCurrentItem(saved ? saved : m_list->topLevelItem(0));
    if (!m_list->currentItem()) preview();
}

const RosbagPlaybackDialog::Bag* RosbagPlaybackDialog::selected() const
{
    const QTreeWidgetItem* item = m_list->currentItem();
    if (!item) return nullptr;
    const int index = item->data(0, Qt::UserRole).toInt();
    return index >= 0 && index < m_catalog.entries().size() ? &m_catalog.entries()[index] : nullptr;
}

void RosbagPlaybackDialog::preview()
{
    const Bag* bag = selected();
    m_stages->clear();
    m_details->clear();
    m_bagPath->clear();
    m_playSelected->setEnabled(bag && bag->problem.isEmpty());
    m_detailsPane->setVisible(bag!=nullptr);
    m_list->setVisible(bag!=nullptr);
    m_emptyList->setVisible(!bag);
    bool canExport = false;
    if (bag && bag->readable) {
        for (const CsvChoice& choice : csvChoices()) {
            if (bag->topicCounts.contains(choice.topic)) { canExport = true; break; }
        }
    }
    m_csv->setEnabled(canExport);
    m_csv->setToolTip(canExport ? tr("从选中的包直接导出，无需开始回放")
                               : tr("请选取清单有效且含可导出话题的包"));
    if (!bag) {
        m_emptyList->setText(!m_catalog.entries().isEmpty() ? tr("没有匹配的实验，请修改关键词或筛选条件")
            : m_refreshStatus->property("scanning").toBool() ? tr("正在查找实验数据…")
            : tr("未找到 ROS 2 bag，请更换实验文件夹"));
        return;
    }
    m_summary->setText(bag->problem.isEmpty() ? bag->title : bag->problem);
    m_bagPath->setText(bag->date + "  " + bag->clock + tr("    时长 ") +
                       playbackClockText(qint64(bag->duration)*1000000000));
    m_detailsPane->findChild<QLabel*>("stageHint")->setText(bag->stages.isEmpty() ?
        tr("没有可定位的实验阶段") : tr("点名称从该处播放，点箭头展开或收起"));
    m_bagPath->setToolTip(bag->path);
    m_details->setPlainText(bag->detail);
    const RosbagInfo info = m_source->bagInfo();
    if (info.directory == bag->path && !info.warnings.isEmpty())
        m_details->appendPlainText(info.warnings.join('\n'));
    populate(m_stages,*bag,true);
}

void RosbagPlaybackDialog::chooseBag()
{
    const QString path = QFileDialog::getExistingDirectory(this,tr("选择 ROS2 bag 目录"),m_root);
    if (path.isEmpty()) return;
    m_auto = true;
    m_target = 0;
    m_pending = {};
    m_pending.path = path;
    m_pending.key = QFileInfo(path).fileName();
    for (const Bag& bag : m_catalog.entries()) if (bag.path == path) m_pending = bag;
    leavePlayback();
    emit playbackLoading();
    m_source->loadAndValidate(path);
}

void RosbagPlaybackDialog::exportCsv()
{
    if (!selected() || !selected()->readable || !validPath(*selected())) return;
    const Bag bag = *selected(); // A scan may replace the catalog while the dialog is open.
    CsvExportDialog dialog(bag,this);
    dialog.exec();
}

bool RosbagPlaybackDialog::validPath(const Bag& bag)
{
    const QString base = QDir(m_root).canonicalPath();
    const QString path = QDir(bag.path).canonicalPath();
    const QString relative = QDir(base).relativeFilePath(path);
    if (base.isEmpty() || path.isEmpty() || QDir::isAbsolutePath(relative)
        || relative == ".." || relative.startsWith("../")) {
        m_status->show();
        m_status->setText(tr("路径不存在或超出实验根目录，请刷新"));
        return false;
    }
    return true;
}

void RosbagPlaybackDialog::open(const Bag& bag, qint64 stamp)
{
    if (!bag.problem.isEmpty()) { m_status->setText(bag.problem); m_status->show(); return; }
    if (!validPath(bag)) return;
    const RosbagInfo info = m_source->bagInfo();
    if (info.directory == bag.path && m_source->state() != PlaybackState::Error) {
        m_active = bag;
        playAt(stamp);
        return;
    }
    m_pending = bag;
    m_target = stamp;
    m_auto = true;
    leavePlayback();
    emit playbackLoading();
    m_source->loadAndValidate(bag.path);
}

void RosbagPlaybackDialog::updateInfo(const RosbagInfo& info)
{
    m_active = m_pending;
    QStringList channels;
    for (const RosbagChannelInfo& c : info.channels)
        if (c.present) channels << QStringLiteral("%1  %2").arg(c.topic).arg(c.messageCount);
    if (!selected() || selected()->path != info.directory)
        m_details->setPlainText((channels + info.warnings).join('\n'));
    else if (!info.warnings.isEmpty()) m_details->appendPlainText(info.warnings.join('\n'));
    m_status->setToolTip((channels + info.warnings).join('\n'));
    if (m_auto && info.directory == m_pending.path) {
        m_auto = false;
        playAt(m_target);
    }
}

void RosbagPlaybackDialog::playAt(qint64 stamp)
{
    const RosbagInfo info = m_source->bagInfo();
    if (!info.isValid() || m_active.path != info.directory) return;
    if (stamp && (stamp < info.startTimeNs || stamp > info.endTimeNs)) {
        m_status->setText(tr("阶段超出播放范围，请刷新实验目录"));
        show();
        return;
    }
    emit playbackStarting();
    if (m_nav->property("key").toString() != m_active.path) {
        m_marked = nullptr;
        m_currentStamp = -1;
        populate(m_nav, m_active, false);
        // A lone task is the heading. Show its motions directly, with no second fold.
        QTreeWidgetItem* first = m_nav->topLevelItem(0);
        const bool single = m_nav->topLevelItemCount()==1 && first->data(0,TaskRole).toBool()
                            && first->childCount()>0;
        m_nav->setRootIndex(single ? m_nav->model()->index(0,0) : QModelIndex());
        m_taskTime->setText(single ? first->text(1) : QString());
        m_nav->setProperty("key",m_active.path);
    }
    if (!m_active.stages.isEmpty()) {
        highlightStage();
        m_panel->show();
        resizeStages();
    }
    m_source->seek(stamp ? stamp - info.startTimeNs : 0);
    if (m_source->state() != PlaybackState::Playing) m_source->play();
    hide();
}

void RosbagPlaybackDialog::resizeStages()
{
    int rows = 0;
    QTreeWidgetItem* first = m_nav->topLevelItem(0);
    if (m_nav->rootIndex().isValid()) first = first->child(0);
    for (QTreeWidgetItem* row = first; row && rows < 6; row = m_nav->itemBelow(row))
        ++rows;
    const int rowHeight = qMax(m_nav->fontMetrics().height()+8,m_nav->sizeHintForRow(0));
    const int height = m_toggle->height()+8
        + (m_toggle->isChecked() ? 7+qMin(6,rows)*rowHeight : 0);
    m_panel->resize(theme::UiScaleManager::instance().scaled(276),height);
    m_panel->setProperty("preferredHeight",height);
    emit stagePanelChanged();
}

void RosbagPlaybackDialog::leavePlayback()
{
    m_panel->hide();
    emit stagePanelChanged();
    m_marked = nullptr;
    m_nav->clear();
    m_nav->setProperty("key",QString());
}

void RosbagPlaybackDialog::updatePosition(qint64 relative, qint64 duration)
{
    if (!m_dragging && duration>0) m_position->setValue(int(100000.0*relative/duration));
    const QString time = playbackClockText(relative) + " / " + playbackClockText(duration);
    m_time->setText(time);
    m_currentStamp = m_source->bagInfo().startTimeNs + relative;
    highlightStage();
}

void RosbagPlaybackDialog::highlightStage()
{
    if (!m_nav->topLevelItemCount()) return;
    QTreeWidgetItem* root = activeChild(m_nav->invisibleRootItem(), m_currentStamp);
    const bool single = m_nav->rootIndex().isValid();
    QTreeWidgetItem* match = single ? nullptr : root;
    QString title = tr("实验阶段");
    if (root) {
        const bool task = root->data(0, TaskRole).toBool();
        QTreeWidgetItem* motion = task ? activeChild(root, m_currentStamp) : root;
        if (task) title = root->data(0, LabelRole).toString();
        if (motion) {
            title += QStringLiteral("  ·  ") + motion->data(0, LabelRole).toString();
            if (!task || single || root->isExpanded()) {
                match = motion;
                if (motion->isExpanded()) {
                    if (QTreeWidgetItem* fragment = activeChild(motion, m_currentStamp))
                        match = fragment;
                }
            }
        }
    }
    const bool open = m_toggle->isChecked();
    if (open) title = single ? m_nav->rootIndex().data(LabelRole).toString() : tr("实验阶段");
    if (m_stageTitle->text() != title) m_stageTitle->setText(title);
    m_taskTime->setVisible(open && single);
    m_stageTitle->setToolTip(open && single ? tr("从%1的起点播放").arg(title) : m_toggle->toolTip());
    if (match != m_marked || m_nav->currentItem()!=match) {
        m_marked = match;
        m_nav->setCurrentItem(match);
        if (match) m_nav->scrollToItem(match);
        else m_nav->clearSelection();
    }
}

void RosbagPlaybackDialog::updateState(PlaybackState state,const QString& text)
{
    const bool loading = state == PlaybackState::Validating;
    m_progress->setVisible(loading);
    m_cancel->setVisible(loading);
    const bool playing = state==PlaybackState::Playing;
    const bool paused = state==PlaybackState::Paused;
    const bool ready = state==PlaybackState::Ready || state==PlaybackState::Stopped ||
                       state==PlaybackState::Completed;
    m_pause->setText(paused ? tr("继续") : tr("暂停"));
    m_pause->setEnabled(playing || paused);
    m_stop->setEnabled(playing || paused || state==PlaybackState::Completed);
    m_position->setEnabled(playing || paused || ready);
    m_start->setEnabled(ready);
    m_start->setText(state==PlaybackState::Completed ? tr("重播当前包") : tr("播放当前包"));
    m_transport->setVisible(loading || playing || paused || ready);
    m_position->setVisible(!loading);
    m_time->setVisible(!loading);
    m_pause->setVisible(playing || paused);
    m_stop->setVisible(playing || paused);
    m_start->setVisible(ready);
    m_status->setVisible(state!=PlaybackState::Empty);
    m_status->setText((loading || state==PlaybackState::Error ? QString() :
                      tr("当前回放  ") + m_source->bagInfo().name + "  ") + text);
}
}
