#include <QApplication>
#include <QDir>
#include <QDialog>
#include <QFileDialog>
#include <QPushButton>
#include <QCheckBox>
#include <QTimer>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QSlider>
#include <QMenuBar>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QTreeWidget>

#include "app/MainWindow.h"
#include "core/playback/LocalRosbagPlaybackSource.h"
#include "ui/VisualizationView.h"
#include "ui/theme/UiScaleManager.h"

using autoviz::playback::LocalRosbagPlaybackSource;
using autoviz::playback::PlaybackState;
#define CHECK(condition) do { if (!(condition)) { qCritical() << "Failed" << __LINE__ << #condition; return 1; } } while (false)

template<class Predicate> bool waitFor(Predicate ready, int timeout = 30000)
{
    QElapsedTimer timer;
    timer.start();
    while (!ready() && timer.elapsed() < timeout) QTest::qWait(15);
    return ready();
}

int main(int argc, char** argv)
{
    CHECK(argc == 2);
    QTemporaryDir config;
    CHECK(config.isValid());
    qputenv("XDG_CONFIG_HOME", config.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    app.setOrganizationName("AutoViz");
    app.setApplicationName("AutoViz");
    QSettings settings;
    CHECK(settings.fileName().startsWith(config.path() + '/'));
    settings.setValue("server/auto_connect", false);
    const QString root = QDir(app.arguments().at(1)).absolutePath();
    autoviz::ui::theme::UiScaleManager& scale = autoviz::ui::theme::UiScaleManager::instance();
    scale.initialize();
    app.setFont(scale.font(scale.fontSizeNormal()));
    MainWindow window;
    window.resize(1440, 900);
    window.show();
    LocalRosbagPlaybackSource* source = window.findChild<LocalRosbagPlaybackSource*>();
    VisualizationView* view = window.findChild<VisualizationView*>();
    CHECK(source && view);
    QWidget* controls = view->findChild<QWidget*>("playbackSpeedOverlay");
    CHECK(controls && !controls->isVisible());
    QToolButton* pause = controls->findChild<QToolButton*>("playbackPause");
    QToolButton* back = controls->findChild<QToolButton*>("playbackBack");
    QToolButton* forward = controls->findChild<QToolButton*>("playbackForward");
    QToolButton* restart = controls->findChild<QToolButton*>("playbackRestart");
    QDoubleSpinBox* rate = controls->findChild<QDoubleSpinBox*>("playbackRateSpin");
    QSlider* progress = controls->findChild<QSlider*>("playbackProgress");
    QLabel* elapsed = controls->findChild<QLabel*>("playbackElapsed");
    QLabel* total = controls->findChild<QLabel*>("playbackDuration");
    CHECK(pause && back && forward && restart && rate && progress && elapsed && total);
    for (QToolButton* button : {pause, back, forward, restart}) {
        CHECK(button->text().isEmpty() && !button->accessibleName().isEmpty());
    }
    qint64 position = -1;
    int resets = 0;
    QObject::connect(source, &LocalRosbagPlaybackSource::positionChanged, &window,
                     [&](qint64 value, qint64) { position = value; if (!value) ++resets; });
    for (QAction* action : window.menuBar()->actions())
        if (action->text() == "回放数据") action->trigger();
    QLineEdit* search = window.findChild<QLineEdit*>("catalogSearch");
    QTreeWidget* bags = window.findChild<QTreeWidget*>("catalogBags");
    auto* dock = window.findChild<QWidget*>("phasePanel");
    auto* toggle = window.findChild<QToolButton*>("phaseToggle");
    auto* csv = window.findChild<QPushButton*>("exportCsv");
    CHECK(search && bags && dock && toggle && csv);
    const QString preview = qEnvironmentVariable("AUTOVIZ_CONTROLS_PREVIEW");
    auto* first = window.findChild<QPushButton*>("firstFolder");
    auto* transport = window.findChild<QWidget*>("activeTransport");
    QTest::qWait(100);
    CHECK(first && first->isVisible() && !search->isVisible() && transport && !transport->isVisible());
    if (!preview.isEmpty()) first->window()->grab().save(preview+"/welcome.png");
    QTimer::singleShot(100,&window,[&] {
        auto* picker = window.findChild<QFileDialog*>();
        if (picker) {
            picker->setDirectory(root);
            static_cast<QDialog*>(picker)->accept();
        }
    });
    first->click();
    CHECK(settings.value("playback/root").toString()==root && search->isVisible());
    auto* status = window.findChild<QLabel*>("catalogScanStatus");
    CHECK(status && waitFor([&]{return !status->property("scanning").toBool();},600000));
    QTest::qWait(120);
    for (const QString& id : {"catalogDate","catalogType"}) {
        QComboBox* box = window.findChild<QComboBox*>(id);
        CHECK(box && box->count()>1);
        for (int i=0; i<box->count(); ++i)
            CHECK(box->width()>=box->fontMetrics().horizontalAdvance(box->itemText(i))+box->fontMetrics().height()+24);
    }
    if (!preview.isEmpty()) search->window()->grab().save(preview+"/catalog.png");
    search->setText("no-matching-experiment-13428");
    CHECK(!csv->isVisible() && !bags->isVisible());
    search->setText("08_15-09_01_37");
    CHECK(csv->isVisible() && bags->isVisible());
    QTest::qWait(100);
    CHECK(bags->topLevelItemCount() == 1);
    CHECK(csv->isEnabled());
    QTemporaryDir destination;
    CHECK(destination.isValid());
    settings.setValue("playback/csvOutput",destination.path());
    bool optionsOk = false;
    QTimer::singleShot(80,&window,[&]{
        auto* panel = window.findChild<QDialog*>("csvOptions");
        if (!panel) return;
        auto* ranges = panel->findChild<QComboBox*>("csvRange");
        auto* format = panel->findChild<QComboBox*>("csvFormat");
        auto* rateBox = panel->findChild<QComboBox*>("summaryRate");
        auto* coords = panel->findChild<QCheckBox*>("summaryCoordinates");
        optionsOk = ranges && format && format->currentData().toBool() && ranges->currentData().toInt()==-1
                    && rateBox && rateBox->currentData().toInt()==10 && coords && !coords->isChecked();
        if (!optionsOk) { panel->reject(); return; }
        if (!preview.isEmpty()) panel->grab().save(preview+"/csv.png");
        format->setCurrentIndex(1);
        QTest::qWait(50);
        optionsOk &= ranges->count()==5 && !coords->isVisible();
        for (QCheckBox* box : panel->findChildren<QCheckBox*>()) {
            const QString topic = box->property("topic").toString();
            if (topic=="/location" || topic=="/raw_ins") optionsOk &= !box->isChecked();
        }
        if (!preview.isEmpty()) panel->grab().save(preview+"/detail.png");
        format->setCurrentIndex(0);
        optionsOk &= ranges->findData(1)>=0;
        auto* save = panel->findChild<QPushButton*>("csvSave");
        if (!optionsOk || !save) { panel->reject(); return; }
        ranges->setCurrentIndex(ranges->findData(1));
        QTimer::singleShot(100,panel,[panel] {
            auto* picker = panel->findChild<QFileDialog*>();
            if (picker) static_cast<QDialog*>(picker)->accept();
        });
        save->click();
        optionsOk &= waitFor([&]{return save->text()=="打开文件夹";});
        panel->reject();
    });
    csv->click();
    CHECK(optionsOk);
    const QDir output(destination.path());
    const QStringList files = output.entryList({"*.csv"},QDir::Files);
    CHECK(files.size()==1);
    QFile report(output.filePath(files.first()));
    CHECK(report.open(QIODevice::ReadOnly) && report.readLine().split(',').size()==58);
    const QList<QByteArray> row = report.readLine().split(',');
    CHECK(row.size()==58 && row[2].isEmpty() && row[3].isEmpty());
    auto* play = window.findChild<QPushButton*>("playSelected");
    CHECK(play && play->isVisible() && play->isEnabled() && !transport->isVisible());
    play->click();
    CHECK(waitFor([&]{ return source->state() == PlaybackState::Playing && position > 0; }));
    CHECK(controls->isVisible() && view->viewport()->rect().contains(controls->geometry()));
    CHECK(dock->isVisible() && !toggle->isChecked());
    CHECK(dock->geometry().top()>controls->geometry().bottom());
    if (!preview.isEmpty()) view->viewport()->grab().save(preview+"/collapsed.png");
    toggle->click();
    QTest::qWait(90);
    CHECK(view->viewport()->rect().contains(dock->geometry()));
    if (!preview.isEmpty()) view->viewport()->grab().save(preview+"/expanded.png");
    CHECK(rate->geometry().bottom() < pause->geometry().top());
    CHECK(pause->geometry().bottom() < progress->geometry().top());
    CHECK(controls->rect().contains(total->geometry()));
    const qint64 end = source->bagInfo().durationNs();
    CHECK(total->text() == autoviz::playback::playbackClockText(end));
    QSignalSpy seeks(source, &LocalRosbagPlaybackSource::requestSeek);
    const QPoint middle(progress->width() / 2, progress->height() / 2);
    const QPoint start(1, middle.y());
    const QPoint finish(progress->width() - 1, middle.y());
    if (!preview.isEmpty()) controls->grab().save(preview + "/playing.png");
    rate->setValue(2.5);
    const auto click = [](QToolButton* button) { QTest::mouseClick(button, Qt::LeftButton); };
    click(pause);
    CHECK(waitFor([&]{ return source->state() == PlaybackState::Paused && source->playbackRate() == 2.5; }));
    CHECK(pause->isChecked() && pause->toolTip() == "继续播放");
    if (!preview.isEmpty()) controls->grab().save(preview + "/paused.png");
    const qint64 pausedAt = position;
    QTest::mousePress(progress, Qt::LeftButton, {}, middle);
    CHECK(progress->isSliderDown() && elapsed->text() != "00:00");
    QTest::qWait(75);
    CHECK(seeks.isEmpty() && position == pausedAt);
    QTest::mouseRelease(progress, Qt::LeftButton, {}, QPoint(progress->width() / 3, middle.y()));
    CHECK(seeks.count() == 1);
    const qint64 target = seeks.last().at(0).toLongLong();
    CHECK(target > end * 3 / 10 && target < end * 4 / 10);
    CHECK(waitFor([&]{ return position == target && source->state() == PlaybackState::Paused; }));
    CHECK(elapsed->text() == autoviz::playback::playbackClockText(target));
    if (!preview.isEmpty()) controls->grab().save(preview + "/timeline.png");
    QTest::mouseClick(progress, Qt::LeftButton, {}, start);
    CHECK(waitFor([&]{ return position == 0 && progress->value() == 0; }));
    const qint64 initial = position;
    constexpr qint64 kStep = 15000000000LL;
    click(forward);
    click(forward);
    CHECK(waitFor([&]{ return position == initial + 2 * kStep; }));
    click(back);
    CHECK(waitFor([&]{ return position == initial + kStep; }));
    click(back);
    click(back);
    CHECK(waitFor([&]{ return position == 0; }));
    CHECK(source->state() == PlaybackState::Paused);
    click(pause);
    CHECK(waitFor([&]{ return source->state() == PlaybackState::Playing && position > 0; }));
    click(forward);
    CHECK(waitFor([&]{ return position >= kStep && source->state() == PlaybackState::Playing; }));
    QTest::mousePress(progress, Qt::LeftButton, {}, middle);
    const QString dragTime = elapsed->text();
    QTest::qWait(120);
    CHECK(dragTime == elapsed->text() && seeks.count() == 2);
    QTest::mouseRelease(progress, Qt::LeftButton, {}, middle);
    CHECK(waitFor([&]{ return position > end * 49 / 100 && position < end * 51 / 100; }));
    CHECK(source->state() == PlaybackState::Playing && rate->value() == 2.5);
    if (!preview.isEmpty()) controls->grab().save(preview + "/seeking.png");
    QTest::mouseClick(progress, Qt::LeftButton, {}, finish);
    CHECK(waitFor([&]{ return source->state() == PlaybackState::Completed; }));
    CHECK(progress->value() == progress->maximum() && elapsed->text() == total->text());
    QTest::mouseClick(progress, Qt::LeftButton, {}, middle);
    CHECK(waitFor([&]{ return source->state() == PlaybackState::Paused && position < end * 51 / 100; }));
    CHECK(controls->isVisible() && pause->isChecked());
    click(pause);
    CHECK(waitFor([&]{ return source->state() == PlaybackState::Playing; }));
    source->seek(end - kStep / 2);
    click(forward);
    CHECK(waitFor([&]{ return source->state() == PlaybackState::Completed; }));
    CHECK(position == end && !forward->isEnabled() && !pause->isEnabled());
    click(back);
    CHECK(waitFor([&]{ return position == end - kStep && source->state() == PlaybackState::Paused; }));
    CHECK(controls->isVisible() && pause->isEnabled() && forward->isEnabled());
    toggle->click();
    const int before = resets;
    click(restart);
    CHECK(waitFor([&]{ return resets > before && source->state() == PlaybackState::Playing; }));
    CHECK(position < kStep && source->playbackRate() == 2.5 && rate->value() == 2.5);
    const int playingResets = resets;
    click(restart);
    CHECK(waitFor([&]{ return resets > playingResets && source->state() == PlaybackState::Playing; }));
    CHECK(!toggle->isChecked() && !pause->isChecked());
    source->stop();
    CHECK(waitFor([&]{ return source->state() == PlaybackState::Stopped && !controls->isVisible(); }));
    // A single task needs only one fold. The title is also the jump target.
    for (QAction* action : window.menuBar()->actions())
        if (action->text()=="回放数据") action->trigger();
    CHECK(waitFor([&]{return !status->property("scanning").toBool();},600000));
    auto* stages = window.findChild<QTreeWidget*>("catalogStages");
    auto* nav = window.findChild<QTreeWidget*>("phaseNavigation");
    auto* title = dock->findChild<QPushButton*>("phaseTitle");
    auto* taskClock = dock->findChild<QLabel*>("phaseTaskTime");
    search->setText("11_29-02_35_09");
    QTest::qWait(100);
    CHECK(stages && nav && title && taskClock && stages->topLevelItemCount()==1);
    auto* only = stages->topLevelItem(0);
    CHECK(only->childCount()==4 && only->text(1)=="05:49.720");
    const qint64 singleTime = only->data(0,Qt::UserRole).toLongLong();
    const qint64 singleMotion = only->child(3)->data(0,Qt::UserRole).toLongLong();
    QTest::mouseClick(stages->viewport(),Qt::LeftButton,{},stages->visualItemRect(only->child(3)).center());
    CHECK(waitFor([&]{return source->state()==PlaybackState::Playing && source->bagInfo().name.endsWith("02_35_09")
                            && title->text().contains("自主爬行");},120000));
    CHECK(!toggle->isChecked() && !taskClock->isVisible() && title->text().contains("任务号 2"));
    QTest::qWait(90);
    if (!preview.isEmpty()) dock->grab().save(preview+"/single-closed.png");
    const int beforeOpen = seeks.count();
    toggle->click();
    QTest::qWait(100);
    CHECK(seeks.count()==beforeOpen && nav->rootIndex().isValid() && nav->model()->rowCount(nav->rootIndex())==4);
    CHECK(title->text()=="任务号 2" && taskClock->isVisible() && taskClock->text()=="05:49.720");
    CHECK(nav->currentItem()==nav->topLevelItem(0)->child(3));
    CHECK(nav->viewport()->rect().contains(nav->visualItemRect(nav->currentItem()).center()));
    if (!preview.isEmpty()) dock->grab().save(preview+"/single-open.png");
    const qint64 singleOrigin = source->bagInfo().startTimeNs;
    QTest::mouseClick(title,Qt::LeftButton);
    CHECK(seeks.count()==beforeOpen+1 && seeks.last().at(0).toLongLong()==singleTime-singleOrigin);
    CHECK(waitFor([&]{return nav->currentItem()==nav->topLevelItem(0)->child(0);}));
    QTest::mouseClick(nav->viewport(),Qt::LeftButton,{},nav->visualItemRect(nav->topLevelItem(0)->child(3)).center());
    CHECK(seeks.last().at(0).toLongLong()==singleMotion-singleOrigin);
    CHECK(waitFor([&]{return nav->currentItem()==nav->topLevelItem(0)->child(3) && position>=singleMotion-singleOrigin;}));
    QTest::qWait(80);
    if (!preview.isEmpty()) dock->grab().save(preview+"/single-selected.png");
    toggle->click();
    CHECK(!nav->isVisible() && !taskClock->isVisible() && title->text().contains("自主爬行"));
    qInfo() << "Single task header and motion jumps OK";
    // Two markers only 173 ms apart. Even at 8x, the collapsed task stays selected.
    for (QAction* action : window.menuBar()->actions())
        if (action->text()=="回放数据") action->trigger();
    CHECK(waitFor([&]{return !status->property("scanning").toBool();},600000));
    search->setText("11_29-00_50_58");
    QTest::qWait(100);
    CHECK(stages && stages->topLevelItemCount()==4);
    auto* firstTask = stages->topLevelItem(0);
    CHECK(firstTask->text(0)=="任务号 2" && firstTask->childCount()==2 && firstTask->isExpanded());
    CHECK(firstTask->child(0)->text(0)=="定深航行" && firstTask->child(1)->text(0)=="紧急上浮");
    for (int i=1; i<4; ++i) CHECK(stages->topLevelItem(i)->text(0)=="任务号 10");
    const qint64 taskTime = firstTask->data(0,Qt::UserRole).toLongLong();
    const qint64 motionTime = firstTask->child(0)->data(0,Qt::UserRole).toLongLong();
    CHECK(motionTime-taskTime==172808960LL);
    if (!preview.isEmpty()) search->window()->grab().save(preview+"/task-catalog.png");
    QTest::mouseClick(stages->viewport(),Qt::LeftButton,{},stages->visualItemRect(firstTask).center());
    CHECK(waitFor([&]{ return source->state()==PlaybackState::Playing && source->bagInfo().name.endsWith("00_50_58"); },120000));
    const qint64 origin = source->bagInfo().startTimeNs;
    CHECK(seeks.last().at(0).toLongLong()==taskTime-origin);
    rate->setValue(8.0);
    CHECK(waitFor([&]{return source->playbackRate()==8.0 && title->text().contains("定深航行");}));
    toggle->click();
    CHECK(nav->isVisible() && !nav->rootIndex().isValid() && nav->topLevelItemCount()==4);
    auto* taskRow = nav->topLevelItem(0);
    CHECK(!taskRow->isExpanded() && nav->currentItem()==taskRow && title->text()=="实验阶段");
    const int count = seeks.count();
    const auto arrow = [&]{
        const QRect box = nav->visualItemRect(taskRow);
        QTest::mouseClick(nav->viewport(),Qt::LeftButton,{},QPoint(box.left()-8,box.center().y()));
        QTest::qWait(100);
    };
    arrow();
    CHECK(taskRow->isExpanded() && seeks.count()==count && nav->currentItem()==taskRow->child(0));
    if (!preview.isEmpty()) dock->grab().save(preview+"/task-panel.png");
    QSignalSpy positions(source,&LocalRosbagPlaybackSource::positionChanged);
    const auto seekRow = [&](QTreeWidgetItem* row, qint64 time) {
        positions.clear();
        const int beforeClick = seeks.count();
        const QPoint pt = nav->visualItemRect(row).center();
        if (!nav->viewport()->rect().contains(pt)) return false;
        QTest::mouseClick(nav->viewport(),Qt::LeftButton,{},pt);
        if (seeks.count()!=beforeClick+1 || seeks.last().at(0).toLongLong()!=time-origin) return false;
        return waitFor([&]{
            for (const auto& sample : positions) if (sample.first().toLongLong()==time-origin) return true;
            return false;
        });
    };
    CHECK(seekRow(taskRow->child(0),motionTime));
    arrow();
    CHECK(!taskRow->isExpanded() && nav->currentItem()==taskRow);
    CHECK(seekRow(taskRow,taskTime));
    QTest::qWait(200);
    CHECK(nav->currentItem()==taskRow && !taskRow->isExpanded() && source->playbackRate()==8.0);
    CHECK(title->text()=="实验阶段" && !taskClock->isVisible());
    if (!preview.isEmpty()) dock->grab().save(preview+"/task-collapsed.png");
    qInfo() << "Task and motion seeks at 8x OK";
    qInfo() << "Playback controls OK";
    return 0;
}
