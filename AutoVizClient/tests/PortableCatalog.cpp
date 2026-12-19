// No external recordings, scripts, or network needed. Exercise the actual SQLite driver.
#include "core/playback/CatalogScanner.h"
#include "core/playback/BagCsvExport.h"
#include "core/playback/ExperimentCatalog.h"
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtEndian>

namespace {
using namespace autoviz::playback;
#define CHECK(expr) do { if (!(expr)) { qCritical() << "Failed:" << __LINE__ << #expr; return 1; } } while (false)

bool writeFile(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

QByteArray manifest(bool compressed)
{
    QByteArray yaml = R"(rosbag2_bagfile_information:
  version: 5
  storage_identifier: sqlite3
  starting_time: {nanoseconds_since_epoch: 1800000000000000000}
  duration: {nanoseconds: 1000000000}
  topics_with_message_count:
    - topic_metadata: {name: /chassis_command, type: custom_msgs/msg/ChassisCommand}
      message_count: 1
  relative_file_paths: ["分卷 1.db3%1"]
)";
    yaml.replace("%1",compressed ? ".zstd" : "");
    if (compressed) yaml += "  compression_format: zstd\n  compression_mode: FILE\n";
    return yaml;
}

// Zstd single-segment frame with a single raw block. Does not require an encoder.
QByteArray frame(const QByteArray& input)
{
    QByteArray result = QByteArray::fromHex("28b52ffdA0");
    const quint32 size = qToLittleEndian(quint32(input.size()));
    const quint32 block = qToLittleEndian(quint32(input.size()*8+1));
    result.append(reinterpret_cast<const char*>(&size),4);
    result.append(reinterpret_cast<const char*>(&block),3);
    return result + input;
}
}

int testPortableCatalog()
{
    QTemporaryDir temp;
    CHECK(temp.isValid());
    qputenv("AUTOVIZ_PLAYBACK_CACHE",temp.filePath("cache").toUtf8());
    const QDir root(temp.filePath("外场 测试"));
    const QString first = root.filePath("甲/随意 命名");
    const QString second = root.filePath("B/不同/层级/随意 命名");
    const QString part = first + "/分卷 1.db3";
    const QString meta = first + "/metadata.yaml";
    CHECK(QDir().mkpath(first));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE","fixture");
        db.setDatabaseName(part);
        CHECK(db.open());
        QSqlQuery q(db);
        CHECK(q.exec("CREATE TABLE topics(id INTEGER PRIMARY KEY,name TEXT,type TEXT,serialization_format TEXT)"));
        CHECK(q.exec("CREATE TABLE messages(id INTEGER PRIMARY KEY,topic_id INTEGER,timestamp INTEGER,data BLOB)"));
        CHECK(q.exec("INSERT INTO topics VALUES(1,'/chassis_command','custom_msgs/msg/ChassisCommand','cdr')"));
        CHECK(q.prepare("INSERT INTO messages VALUES(1,1,1800000000123456789,?)"));
        q.addBindValue(QByteArray::fromHex("00010000040100").leftJustified(64,'\0'));
        CHECK(q.exec());
    }
    QSqlDatabase::removeDatabase("fixture");
    const QByteArray bytes = readFile(part);
    CHECK(!bytes.isEmpty() && bytes.size() < 131072);
    CHECK(writeFile(meta,manifest(false)));
    QJsonArray rows;
    QString status;
    const auto scan = [&](const QString& path) {
        CatalogScanner scanner(path,nullptr,temp.filePath("索引.sqlite"));
        rows = {};
        status.clear();
        QObject::connect(&scanner,&CatalogScanner::snapshot,&scanner,
            [&](const QJsonArray& data,const QString& msg,bool complete) {
                if (complete) { rows = data; status = msg; }
            },Qt::DirectConnection);
        scanner.start();
        scanner.wait();
    };
    scan(root.path());
    CHECK(rows.size() == 1 && rows.at(0).toObject()["key"] == "甲/随意 命名");
    const QJsonArray stages = rows.at(0).toObject()["stages"].toArray();
    CHECK(stages.size() == 1 && stages.at(0).toObject()["start_ns"] == "1800000000123456789");
    CHECK(stages.at(0).toObject()["label"] == "定深航行");
    scan(first);
    CHECK(rows.size() == 1 && rows.at(0).toObject()["key"] == ".");
    ExperimentCatalog catalog;
    catalog.replace(first,rows);
    CHECK(catalog.entries().size() == 1 && catalog.entries().first().path == first);
    CHECK(catalog.entries().first().problem.isEmpty());
    const auto standalone = catalog.entries().first().navigation();
    CHECK(standalone.size()==1 && !standalone.first().isTask && standalone.first().label=="定深航行");
    Experiment overlap;
    overlap.events = {{"定深航行", 10, 45, {}}, {"定深航行", 47, 50, {}}};
    overlap.stages = {{"定深航行", 10, 50, {0,1}}, {"任务号 2", 20, 21, {}, true},
                      {"任务号 2", 40, 41, {}, true}, {"任务号 3", 60, 61, {}, true}};
    const auto grouped = overlap.navigation();
    CHECK(grouped.size()==4 && !grouped[0].isTask && grouped[0].end==19);
    CHECK(grouped[1].isTask && grouped[1].children.size()==1 && grouped[1].children[0].begin==20);
    CHECK(grouped[1].end==39 && grouped[2].begin==40 && grouped[2].end==50);
    CHECK(grouped[2].children.size()==1 && grouped[2].children[0].children.size()==2);
    CHECK(grouped[2].children[0].children[0].begin==40 && grouped[3].children.isEmpty());
    CHECK(overlap.events[0].begin==10 && overlap.events[0].end==45);
    CHECK(QDir().mkpath(second));
    CHECK(writeFile(second+"/metadata.yaml",manifest(true)));
    CHECK(writeFile(second+"/分卷 1.db3.zstd",frame(bytes)));
    const QString out = temp.filePath("导出 CSV");
    CHECK(QDir().mkpath(out));
    const auto ignore = [](const QString&){};
    for (const QString& source : {first,second}) {
        const QString parent = QDir(out).filePath(source == first ? "A" : "B");
        CHECK(QDir().mkpath(parent));
        CsvRequest request{source,parent,{"/chassis_command"},1800000000123456789LL,1800000000123456789LL};
        const CsvResult written = exportBagCsv(request,[]{return false;},ignore);
        CHECK(written.error.isEmpty() && written.rows.value("chassis_command.csv")==1);
        const QByteArray content = readFile(QDir(written.path).filePath("chassis_command.csv"));
        CHECK(content.startsWith(QByteArray::fromHex("efbbbf")+"时间,时间戳,模式,动作使能"));
        CHECK(content.contains(",1800000000.123456789,4,True,False,"));
        CHECK(content.count('\n')==2);
        CsvRequest summary = request;
        summary.summaryHz = 10;
        const CsvResult report = exportBagCsv(summary,[]{return false;},ignore);
        CHECK(report.error.isEmpty());
        const QList<QByteArray> lines = readFile(report.path).split('\n');
        CHECK(lines.size()==3 && lines[0].split(',').size()==58);
        const QList<QByteArray> values = lines[1].split(',');
        CHECK(values.size()==58 && values[1]=="1800000000.123456789" && values[4]=="4");
        CHECK(values[2].isEmpty() && values[3].isEmpty());
        CHECK(exportBagCsv(summary,[]{return true;},ignore).cancelled);
        request.beginNs++;
        request.endNs++;
        CHECK(!exportBagCsv(request,[]{return false;},ignore).error.isEmpty());
        CHECK(exportBagCsv(request,[]{return true;},ignore).cancelled);
        CHECK(QDir(parent).entryList(QDir::Dirs|QDir::Hidden|QDir::NoDotAndDotDot).size()==1);
        request.destination = source;
        CHECK(!exportBagCsv(request,[]{return false;},ignore).error.isEmpty());
    }
    CHECK(QDir(out).entryList(QDir::Dirs|QDir::Hidden|QDir::NoDotAndDotDot).size()==2);
    scan(root.path());
    CHECK(rows.size() == 2 && status.contains("新扫描 1 · 复用 1"));
    for (const QJsonValue& row : rows) {
        CHECK(row.toObject()["issues"].toArray().isEmpty() && row.toObject()["stages"].toArray() == stages);
        CHECK(row.toObject()["group"].toString().isEmpty());
    }
    scan(root.path());
    CHECK(status.contains("新扫描 0 · 复用 2"));
    CHECK(readFile(part) == bytes && readFile(meta) == manifest(false));
    const QString moved = root.filePath("移动后");
    CHECK(QDir().rename(second,moved));
    scan(root.path());
    CHECK(rows.size() == 2 && status.contains("复用 1"));
    CHECK(rows.at(0).toObject()["key"] == "移动后" || rows.at(1).toObject()["key"] == "移动后");
    const QString offline = temp.filePath("离线");
    CHECK(QDir().rename(root.path(),offline));
    scan(root.path());
    CHECK(rows.size() == 2 && status.contains("离线"));
    CHECK(QDir().rename(offline,root.path()));
    CHECK(QDir(moved).removeRecursively());
    scan(root.path());
    CHECK(rows.size() == 1 && status.contains("复用 1"));
    CHECK(writeFile(meta,"broken: [\n"));
    scan(root.path());
    CHECK(rows.size() == 1 && !rows.at(0).toObject()["issues"].toArray().isEmpty());
    CHECK(writeFile(meta,manifest(false).replace("分卷 1.db3","../分卷 1.db3")));
    scan(root.path());
    CHECK(rows.size() == 1 && !rows.at(0).toObject()["issues"].toArray().isEmpty());
    CHECK(writeFile(meta,manifest(false)));
    scan(root.path());
    CHECK(rows.size() == 1 && rows.at(0).toObject()["issues"].toArray().isEmpty());
    CHECK(QFile::remove(meta));
    scan(root.path());
    CHECK(rows.size() == 1 && rows.at(0).toObject()["issues"].toArray().contains("缺少 metadata.yaml"));
    CHECK(QFile::remove(part));
    scan(root.path());
    CHECK(rows.isEmpty() && status.contains("新扫描 0"));
    qInfo() << "Portable catalog OK";
    return 0;
}
