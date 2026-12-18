#include <QAction>
#include <QApplication>
#include <QDirIterator>
#include <QSet>
#include <QDir>
#include <QToolButton>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QLabel>
#include <QMainWindow>
#include <QSettings>
#include <QTest>
#include <QTreeWidget>
#include "core/datacenter/DataManager.h"
#include "core/playback/LocalRosbagPlaybackSource.h"
#include "ui/playback/RosbagPlaybackDialog.h"

using namespace autoviz::playback;
#define CHECK(condition) do { if (!(condition)) { qCritical() << "Failed" << __LINE__ << #condition; return 1; } } while(false)
template<typename Predicate> bool waitUntil(Predicate predicate, int timeout = 90000)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeout) QTest::qWait(20);
    return predicate();
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    app.setOrganizationName("AutoVizTests");
    app.setApplicationName("Catalog");
    CHECK(argc == 2);
    const QDir root(QDir(app.arguments().at(1)).absolutePath());
    QSettings().setValue("playback/root", root.absolutePath());
    autoviz::datacenter::DataManager manager;
    manager.activateInputSource(autoviz::datacenter::VisualizationInputSource::Ros2Bag);
    LocalRosbagPlaybackSource source(&manager);
    QMainWindow window;
    window.resize(1080,720);
    window.show();
    autoviz::ui::playback::RosbagPlaybackDialog dialog(&source,&window);
    QString error;
    int reused = 0;
    qint64 wanted = 0;
    bool reached = false;
    QObject::connect(&source,&LocalRosbagPlaybackSource::errorOccurred,[&](QString message) {
        error = message;
        qWarning() << message;
    });
    QObject::connect(&source,&LocalRosbagPlaybackSource::positionChanged,[&](qint64 offset,qint64) {
        if (wanted && offset == wanted) reached = true;
    });
    QObject::connect(&source,&LocalRosbagPlaybackSource::validationProgress,[&](int,QString msg) {
        if (msg.contains("复用")) ++reused;
    });
    dialog.show();
    QTest::qWait(100);
    auto* search = dialog.findChild<QLineEdit*>("catalogSearch");
    auto* list = dialog.findChild<QTreeWidget*>("catalogBags");
    auto* tree = dialog.findChild<QTreeWidget*>("catalogStages");
    auto* dock = window.findChild<QWidget*>("phasePanel");
    auto* toggle = window.findChild<QToolButton*>("phaseToggle");
    auto* nav = window.findChild<QTreeWidget*>("phaseNavigation");
    CHECK(search && tree && list && dock && toggle && nav);
    auto* status = dialog.findChild<QLabel*>("catalogScanStatus");
    CHECK(status && waitUntil([&]{return !status->property("scanning").toBool();},600000));
    // Check the live fixture directory, including copies hidden by the default filter.
    QSet<QString> recorded;
    QDirIterator files(root.absolutePath(), {"*.db3", "*.db3.zstd", "*.mcap", "*.mcap.zstd"},
                       QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        files.next();
        recorded.insert(root.relativeFilePath(files.fileInfo().absolutePath()));
    }
    auto* merge = dialog.findChild<QAction*>("catalogMergeDuplicates");
    CHECK(merge && merge->isChecked() && !recorded.isEmpty());
    const int collapsed = list->topLevelItemCount();
    merge->setChecked(false);
    QSet<QString> listed;
    for (int i=0; i<list->topLevelItemCount(); ++i)
        listed.insert(list->topLevelItem(i)->data(1,Qt::UserRole).toString());
    CHECK(listed.size()==list->topLevelItemCount());
    CHECK((recorded - listed).isEmpty());
    merge->setChecked(true);
    CHECK(collapsed > 0 && collapsed <= listed.size() && list->topLevelItemCount()==collapsed);
    qInfo() << "Catalog paths: OK" << recorded.size() << "visible after folding:" << collapsed;
    search->setText("08_15-09_01_37");
    CHECK(tree->topLevelItemCount()==4);
    CHECK(tree->topLevelItem(1)->childCount()==342);
    CHECK(tree->topLevelItem(3)->childCount()==359);
    QTest::qWait(60);
    if (qEnvironmentVariableIsSet("AUTOVIZ_TEST_SCREENSHOT"))
        dialog.grab().save(qEnvironmentVariable("AUTOVIZ_TEST_SCREENSHOT"));
    const QRect rect = tree->visualItemRect(tree->topLevelItem(1));
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, QPoint(rect.left()-8, rect.center().y()));
    CHECK(tree->topLevelItem(1)->isExpanded());
    QTest::qWait(1000);
    CHECK(tree->topLevelItem(1)->isExpanded());
    CHECK(source.state() == PlaybackState::Empty);
    auto* child = tree->topLevelItem(1)->child(2);
    const qint64 stamp = child->data(0,Qt::UserRole).toLongLong();
    QTest::mouseClick(tree->viewport(),Qt::LeftButton,{},tree->visualItemRect(child).center());
    CHECK(waitUntil([&]{return !error.isEmpty() || source.state()==PlaybackState::Playing;}));
    CHECK(error.isEmpty() && source.bagInfo().startTimeNs <= stamp);
    CHECK(nav->currentItem()==nav->topLevelItem(1));
    dialog.show();
    search->setText("11_12-05_35_08");
    CHECK(list->topLevelItemCount()==1 && source.state()==PlaybackState::Playing);
    CHECK(tree->topLevelItemCount()>=5);
    auto* stage = tree->topLevelItem(4);
    wanted = 518533242048LL;
    QTest::mouseClick(tree->viewport(),Qt::LeftButton,{},tree->visualItemRect(stage).center());
    CHECK(waitUntil([&]{return reached || !error.isEmpty();}));
    CHECK(error.isEmpty() && dock->isVisible() && !dialog.isVisible());
    CHECK(waitUntil([&]{return source.state()==PlaybackState::Playing;}));
    source.stop();
    CHECK(waitUntil([&]{return source.state()==PlaybackState::Stopped;}));
    reached = false;
    toggle->click();
    QTest::qWait(80);
    nav->scrollToItem(nav->topLevelItem(4));
    QTest::mouseClick(nav->viewport(),Qt::LeftButton,{},nav->visualItemRect(nav->topLevelItem(4)).center());
    CHECK(waitUntil([&]{return reached && source.state()==PlaybackState::Playing;}));
    qInfo() << "Stage seek after stop: OK" << wanted;
    for (const QString& suffix : {"02_54_39","07_42_09","02_54_39"}) {
        dialog.show();
        search->setText("09_12-" + suffix);
        CHECK(list->topLevelItemCount()>=1);
        QTest::qWait(40);
        QTreeWidgetItem* original = list->topLevelItem(list->topLevelItemCount()-1);
        CHECK(original->data(1,Qt::UserRole).toString().endsWith(suffix));
        const QPoint point = list->visualItemRect(original).center();
        QTest::mouseClick(list->viewport(),Qt::LeftButton,{},point);
        QTest::mouseDClick(list->viewport(),Qt::LeftButton,{},point);
        CHECK(waitUntil([&]{
            return !error.isEmpty() || (source.bagInfo().name.endsWith(suffix) &&
                                        source.state()==PlaybackState::Playing);
        }));
        CHECK(error.isEmpty());
        reached = false;
        wanted = source.bagInfo().durationNs()*3/4;
        source.seek(wanted);
        CHECK(waitUntil([&]{ return reached; }));
        qInfo() << "Double click, seek 75%: OK" << suffix;
    }
    CHECK(reused==1);
    qInfo() << "Session cache: OK";
    bool cancelled = false;
    QObject::connect(&source,&LocalRosbagPlaybackSource::validationProgress,[&](int,QString text){
        if (!cancelled && text.contains("正在解压")) {
            cancelled = true;
            source.cancelLoad();
        }
    });
    source.loadAndValidate(root.filePath("20260912/rosbag2_2026_09_12-03_07_33"));
    CHECK(waitUntil([&]{return !error.isEmpty() || (cancelled && source.state()==PlaybackState::Empty);}));
    CHECK(error.isEmpty() && !source.bagInfo().isValid());
    qInfo() << "Cancel extraction: OK";
    return 0;
}
