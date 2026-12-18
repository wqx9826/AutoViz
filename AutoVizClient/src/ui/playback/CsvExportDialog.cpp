#include "CsvExportDialog.h"
#include "FilterCombo.h"
#include "core/playback/RosbagPlaybackTypes.h"
#include "ui/theme/UiScaleManager.h"
#include <QCheckBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QThread>
#include <QUrl>
#include <QVBoxLayout>

namespace autoviz::ui::playback {
using namespace autoviz::playback;

CsvExportDialog::CsvExportDialog(const Experiment& bag,QWidget* parent)
    : QDialog(parent),m_bag(bag)
{
    setObjectName("csvOptions");
    setWindowTitle(tr("导出 CSV"));
    const auto& scale = theme::UiScaleManager::instance();
    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(scale.scaled(12));
    layout->setContentsMargins(20,18,20,18);
    auto* name = new QLabel(QDir(bag.path).dirName());
    name->setTextFormat(Qt::PlainText);
    name->setWordWrap(true);
    name->setFont(scale.font(scale.fontSizeTitle(),QFont::DemiBold));
    layout->addWidget(name);
    m_options = new QWidget;
    layout->addWidget(m_options);
    auto* options = new QVBoxLayout(m_options);
    options->setContentsMargins(0,0,0,0);
    options->setSpacing(14);
    auto* form = new QGridLayout;
    form->setHorizontalSpacing(20);
    form->setVerticalSpacing(12);
    options->addLayout(form);
    m_format = new FilterCombo;
    m_format->setObjectName("csvFormat");
    if (supportsSummary(bag.topicCounts)) m_format->addItem(tr("分析总表  ·  一个 CSV 文件"),true);
    m_format->addItem(tr("原始明细  ·  按话题分文件"),false);
    form->addWidget(new QLabel(tr("导出内容")),0,0);
    form->addWidget(m_format,0,1);
    m_range = new FilterCombo;
    m_range->setObjectName("csvRange");
    m_range->addItem(tr("整个数据包"),-1);
    for (int i=0; i<bag.stages.size(); ++i) {
        const ExperimentPart& stage = bag.stages.at(i);
        m_range->addItem(stage.label + "    " + playbackClockText(stage.begin-bag.origin,true)
                         + " – " + playbackClockText(stage.end-bag.origin,true),i);
    }
    form->addWidget(new QLabel(tr("时间范围")),1,0);
    form->addWidget(m_range,1,1);
    form->setColumnStretch(1,1);
    m_rateLabel = new QLabel(tr("采样频率"));
    form->addWidget(m_rateLabel,2,0);
    m_rate = new FilterCombo;
    m_rate->setObjectName("summaryRate");
    m_rate->addItem(tr("10 Hz  ·  每 0.1 秒一行，适合分享"),10);
    m_rate->addItem(tr("100 Hz  ·  每 0.01 秒一行，便于细查"),100);
    m_rate->addItem(tr("1 Hz  ·  每秒一行，查看趋势"),1);
    form->addWidget(m_rate,2,1);
    m_coordinates = new QCheckBox(tr("包含经纬度"));
    m_coordinates->setObjectName("summaryCoordinates");
    m_coordinates->setEnabled(bag.topicCounts.value("/raw_ins")>0);
    form->addWidget(m_coordinates,3,1);
    m_detail = new QWidget;
    options->addWidget(m_detail);
    auto* grid = new QGridLayout(m_detail);
    grid->setContentsMargins(0,0,0,0);
    grid->setVerticalSpacing(scale.scaled(9));
    grid->setHorizontalSpacing(scale.scaled(20));
    auto* all = new QCheckBox(tr("全选"));
    all->setObjectName("csvAll");
    grid->addWidget(all,1,0);
    grid->addWidget(new QLabel(tr("文件名")),1,1);
    grid->addWidget(new QLabel(tr("整包消息数")),1,2,Qt::AlignRight);
    int row = 2;
    for (const CsvChoice& choice : csvChoices()) {
        const qint64 count = bag.topicCounts.value(choice.topic);
        auto* check = new QCheckBox(choice.title);
        check->setProperty("topic",choice.topic);
        check->setToolTip(choice.topic);
        check->setEnabled(count > 0);
        check->setChecked(count > 0 && !choice.containsPosition);
        m_checks.append(check);
        grid->addWidget(check,row,0);
        auto* file = new QLabel(choice.filename);
        file->setEnabled(count > 0);
        grid->addWidget(file,row,1);
        grid->addWidget(new QLabel(count > 0 ? QString::number(count) : tr("未录制")),row,2,Qt::AlignRight);
        ++row;
        connect(check,&QCheckBox::toggled,this,&CsvExportDialog::updateSelection);
    }
    connect(all,&QCheckBox::clicked,this,[this](bool checked){
        for (QCheckBox* box : m_checks) if (box->isEnabled()) box->setChecked(checked);
    });
    auto* note = new QLabel(tr("时间按北京时间显示。定位和原始惯导含坐标，请确认后再分享。"));
    note->setWordWrap(true);
    note->setMinimumHeight(note->fontMetrics().lineSpacing()*2+4);
    grid->addWidget(note,row,0,1,3);
    m_status = new QLabel;
    m_status->setMinimumHeight(m_status->fontMetrics().lineSpacing()*2+4);
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(m_status);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    m_cancel = new QPushButton(tr("取消"));
    m_save = new QPushButton(tr("选择保存位置并导出"));
    m_save->setObjectName("csvSave");
    buttons->addWidget(m_cancel);
    buttons->addWidget(m_save);
    layout->addLayout(buttons);
    connect(m_cancel,&QPushButton::clicked,this,&CsvExportDialog::reject);
    connect(m_save,&QPushButton::clicked,this,&CsvExportDialog::start);
    m_save->setProperty("primary",true);
    setMinimumWidth(scale.scaled(470));
    connect(m_format,qOverload<int>(&QComboBox::currentIndexChanged),this,[this] {
        updateSelection();
        adjustSize();
    });
    updateSelection();
}

CsvExportDialog::~CsvExportDialog()
{
    if (m_worker) {
        m_worker->requestInterruption();
        m_worker->wait();
    }
}

void CsvExportDialog::updateSelection()
{
    const bool summary = m_format->currentData().toBool();
    m_rateLabel->setVisible(summary);
    m_rate->setVisible(summary);
    m_coordinates->setVisible(summary);
    m_detail->setVisible(!summary);
    if (summary) {
        if (m_bag.topicCounts.value("/behavior_tree_state") && m_range->findData(-2)<0)
            m_range->insertItem(1,tr("仅任务运行时段"),-2);
        m_save->setEnabled(true);
        m_status->setText(tr("按时间对齐指令、惯导、底盘反馈、电池和里程。时间为 UTC，缺失或过期的数据留空。"));
        return;
    }
    const int running = m_range->findData(-2);
    if (running>=0) {
        if (m_range->currentIndex()==running) m_range->setCurrentIndex(0);
        m_range->removeItem(running);
    }
    int available = 0, checked = 0;
    for (QCheckBox* box : m_checks) {
        if (box->isEnabled()) ++available;
        if (box->isChecked()) ++checked;
    }
    auto* all = findChild<QCheckBox*>("csvAll");
    all->setChecked(checked && checked == available);
    all->setEnabled(available>0);
    m_save->setEnabled(checked>0);
    m_status->setText(available ? tr("已选 %1 个话题。仅保存有数据的文件，行为树和指令共用一份 CSV。").arg(checked)
                                : tr("此包没有可导出的话题。"));
}

void CsvExportDialog::reject()
{
    if (!m_worker) { QDialog::reject(); return; }
    m_worker->requestInterruption();
    m_status->setText(tr("正在取消并清理临时文件…"));
}

void CsvExportDialog::start()
{
    if (m_worker) return;
    if (!m_result.path.isEmpty()) {
        const QFileInfo saved(m_result.path);
        if (QDesktopServices::openUrl(QUrl::fromLocalFile(saved.isFile() ? saved.absolutePath() : m_result.path))) accept();
        return;
    }
    CsvRequest request;
    request.source = m_bag.path;
    if (m_format->currentData().toBool()) {
        request.summaryHz = m_rate->currentData().toInt();
        request.includeCoordinates = m_coordinates->isChecked();
        request.runningOnly = m_range->currentData().toInt()==-2;
    }
    request.destination = QFileDialog::getExistingDirectory(this,tr("选择保存文件夹"),
                                                           QSettings().value("playback/csvOutput").toString());
    if (request.destination.isEmpty()) return;
    for (QCheckBox* check : m_checks)
        if (check->isChecked()) request.topics << check->property("topic").toString();
    const int selected = m_range->currentData().toInt();
    if (selected>=0) {
        const ExperimentPart& stage = m_bag.stages.at(selected);
        request.beginNs = stage.begin;
        request.endNs = stage.end;
    }
    m_options->setDisabled(true);
    m_save->setEnabled(false);
    m_status->setText(tr("正在准备导出…"));
    m_worker = QThread::create([this,request]{
        m_result = exportBagCsv(request,[]{return QThread::currentThread()->isInterruptionRequested();},
            [this](const QString& text){
                QMetaObject::invokeMethod(m_status,[this,text]{ m_status->setText(text); },Qt::QueuedConnection);
            });
    });
    m_worker->setParent(this);
    connect(m_worker,&QThread::finished,this,&CsvExportDialog::finish);
    m_worker->start();
}

void CsvExportDialog::finish()
{
    m_worker->wait();
    m_worker->deleteLater();
    m_worker = nullptr;
    m_options->setEnabled(true);
    m_save->setEnabled(true);
    if (m_result.cancelled) { m_status->setText(tr("已取消导出")); return; }
    if (!m_result.error.isEmpty()) { m_status->setText(m_result.error); return; }
    QSettings().setValue("playback/csvOutput",QFileInfo(m_result.path).absolutePath());
    m_options->hide();
    m_save->setText(tr("打开文件夹"));
    m_cancel->setText(tr("关闭"));
    qint64 rows = 0;
    for (qint64 n : m_result.rows) rows += n;
    m_status->setText(tr("已导出 %1 份 CSV，共 %2 行。\n%3")
                      .arg(m_result.rows.size()).arg(rows).arg(QDir::toNativeSeparators(m_result.path)));
    adjustSize();
}
}
