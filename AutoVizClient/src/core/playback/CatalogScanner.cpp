#include "CatalogScanner.h"
#include "CatalogAnalysis.h"
#include "PlaybackCache.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QMap>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>
#include <QVariant>
#include <algorithm>

namespace autoviz::playback {
namespace {
struct Candidate {
    QString path, key;
    QStringList files;
    QByteArray signature, duplicateKey;
    bool busy = false;
};

// Inexpensive change detection. Only possible duplicates need a full content hash.
Candidate identify(const QDir& root, const QDir& dir)
{
    Candidate result;
    result.path = dir.absolutePath();
    result.key = root.relativeFilePath(result.path);
    if (result.key.isEmpty()) result.key = ".";
    QCryptographicHash signature(QCryptographicHash::Sha256);
    QCryptographicHash shape(QCryptographicHash::Sha256);
    signature.addData("catalog-v1");
    bool hasStorage = false, hasManifest = false;
    const QFileInfoList list = dir.entryInfoList(QDir::Files | QDir::Hidden | QDir::NoSymLinks,QDir::Name);
    for (const QFileInfo& file : list) {
        const QString name = file.fileName();
        const QString lower = name.toLower();
        const bool metadata = name == "metadata.yaml";
        if (lower.endsWith(".db3-wal") || lower.endsWith(".db3-journal")) {
            if (file.size() > 0) result.busy = true;
            continue;
        }
        if (!metadata && !lower.endsWith(".db3") && !lower.endsWith(".db3.zstd")
            && !lower.endsWith(".mcap") && !lower.endsWith(".mcap.zstd")) continue;
        if (!metadata) hasStorage = true;
        result.files << file.absoluteFilePath();
        signature.addData(name.toUtf8().toHex() + ':' + QByteArray::number(file.size()) + ':'
                          + QByteArray::number(file.lastModified().toMSecsSinceEpoch()) + ';');
        shape.addData(QByteArray::number(file.size()) + ';');
        if (metadata && file.size() <= 16*1024*1024) {
            QFile f(file.absoluteFilePath());
            if (f.open(QIODevice::ReadOnly)) {
                const QByteArray yaml = f.readAll();
                signature.addData(yaml);
                shape.addData(yaml);
                hasManifest = yaml.contains("rosbag2_bagfile_information");
            }
        }
    }
    if (!hasStorage && !hasManifest) result.files.clear();
    result.signature = signature.result();
    result.duplicateKey = shape.result();
    return result;
}

QString digest(const Candidate& candidate, const std::function<bool()>& cancelled)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const QString& path : candidate.files) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return {};
        hash.addData(QByteArray::number(f.size()) + ':');
        while (!f.atEnd()) {
            if (cancelled()) return {};
            const QByteArray bytes = f.read(1024*1024);
            if (bytes.isEmpty()) return {};
            hash.addData(bytes);
        }
    }
    return QString::fromLatin1(hash.result().toHex());
}

// Optional legacy annotations only. Never use this page for discovery, paths,
// executable commands, failure decisions, or time navigation.
QHash<QString,QJsonObject> annotations(const QDir& root)
{
    QHash<QString,QJsonObject> result;
    QFile f(root.filePath("实验Bag目录.html"));
    if (QFileInfo(f).isSymLink() || f.size() > 64*1024*1024 || !f.open(QIODevice::ReadOnly)) return result;
    const QByteArray page = f.readAll();
    const QByteArray tag = "<script type=\"application/json\" id=\"catalog-data\">";
    const int pos = page.indexOf(tag);
    if (pos < 0) return result;
    const int start = pos + tag.size(), end = page.indexOf("</script>",start);
    if (end < start) return result;
    const QJsonArray rows = QJsonDocument::fromJson(page.mid(start,end-start)).object()["bags"].toArray();
    for (const QJsonValue& value : rows) {
        const QJsonObject row = value.toObject();
        if (!row["reports"].toArray().isEmpty() || !row["note"].toString().isEmpty())
            result.insert(row["key"].toString(),row);
    }
    return result;
}

struct Stored {
    QByteArray signature;
    QJsonObject data;
};

class Index {
    const QString connection = QUuid::createUuid().toString();
    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE",connection);
    QString root;
public:
    QString error;
    QMap<QString,Stored> rows;
    Index(const QString& path,const QString& filename) : root(path)
    {
        QDir().mkpath(QFileInfo(filename).absolutePath());
        db.setDatabaseName(filename);
        db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=3000");
        if (!db.open()) { error = db.lastError().text(); return; }
        QSqlQuery q(db);
        if (!q.exec("CREATE TABLE IF NOT EXISTS bags(root TEXT, rel TEXT, stamp BLOB, data BLOB,"
                    " PRIMARY KEY(root,rel))")) { error = q.lastError().text(); return; }
        q.prepare("SELECT rel,stamp,data FROM bags WHERE root=?");
        q.addBindValue(root);
        if (!q.exec()) { error = q.lastError().text(); return; }
        while (q.next()) {
            const QJsonObject row = QJsonDocument::fromJson(q.value(2).toByteArray()).object();
            if (row["key"].toString() == q.value(0).toString() && row["stages"].isArray())
                rows.insert(q.value(0).toString(),Stored{q.value(1).toByteArray(),row});
        }
    }
    ~Index()
    {
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connection);
    }
    void save(const Candidate& candidate, const QJsonObject& item)
    {
        if (!error.isEmpty()) return;
        QSqlQuery q(db);
        q.prepare("INSERT OR REPLACE INTO bags(root,rel,stamp,data) VALUES(?,?,?,?)");
        q.addBindValue(root);
        q.addBindValue(candidate.key);
        q.addBindValue(candidate.signature);
        q.addBindValue(QJsonDocument(item).toJson(QJsonDocument::Compact));
        if (!q.exec()) error = q.lastError().text();
    }
    void removeMissing(const QSet<QString>& found)
    {
        if (!error.isEmpty()) return;
        QSqlQuery q(db);
        q.prepare("DELETE FROM bags WHERE root=? AND rel=? AND stamp=?");
        for (auto it = rows.cbegin(); it != rows.cend(); ++it) {
            if (found.contains(it.key())) continue;
            q.bindValue(0,root);
            q.bindValue(1,it.key());
            q.bindValue(2,it->signature);
            if (!q.exec()) { error = q.lastError().text(); return; }
        }
    }
};

QJsonArray sortedRows(QVector<QJsonObject> rows)
{
    std::sort(rows.begin(),rows.end(),[](const QJsonObject& a,const QJsonObject& b){
        const qint64 left = a["start_ns"].toString().toLongLong();
        const qint64 right = b["start_ns"].toString().toLongLong();
        if (left != right) return left > right;
        return a["key"].toString() > b["key"].toString();
    });
    QJsonArray result;
    for (const QJsonObject& row : rows) result.append(row);
    return result;
}
}

CatalogScanner::CatalogScanner(const QString& root,QObject* parent,const QString& indexFile)
    : QThread(parent),m_root(QDir(root).absolutePath()),m_indexFile(indexFile) {}

QString CatalogScanner::databasePath()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath("catalog.sqlite");
}

void CatalogScanner::run()
{
    const QDir root(m_root);
    Index cache(m_root,m_indexFile);
    const auto cancelled = [this]{return isInterruptionRequested();};
    const auto offline = [&] {
        QVector<QJsonObject> old;
        for (const Stored& record : cache.rows) {
            QJsonObject item = record.data;
            item["issues"] = QJsonArray{"目录离线或不可读"};
            old << item;
        }
        emit snapshot(sortedRows(old),tr("目录离线或不可读，已保留索引"),true);
    };
    if (!root.exists() || !root.isReadable()) { offline(); return; }
    const QHash<QString,QJsonObject> notes = annotations(root);
    QVector<Candidate> found;
    QSet<QString> keys, visited;
    QHash<QByteArray,int> shapes;
    QStringList pending{m_root};
    const QString cacheDir = QDir(PlaybackCache::cacheRoot()).absolutePath();
    QElapsedTimer update;
    update.start();
    bool complete = true;
    while (!pending.isEmpty()) {
        if (cancelled()) return;
        const QDir dir(pending.takeLast());
        const QString actual = dir.canonicalPath();
        if (!dir.isReadable() || actual.isEmpty()) { complete = false; continue; }
        if (visited.contains(actual) || actual == cacheDir) continue;
        visited.insert(actual);
        const QFileInfoList children = dir.entryInfoList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot
                                                        | QDir::NoSymLinks,QDir::Name);
        for (const QFileInfo& child : children) {
#ifdef Q_OS_WIN
            if (child.isJunction()) continue;
#endif
            pending << child.absoluteFilePath();
        }
        const Candidate candidate = identify(root,dir);
        if (!candidate.files.isEmpty()) {
            found.append(candidate);
            keys.insert(candidate.key);
            ++shapes[candidate.duplicateKey];
        }
        if (update.elapsed() > 200) {
            emit progress(tr("发现 %1 个目录").arg(found.size()));
            update.restart();
        }
    }
    if (!root.exists() || !root.isReadable()) { offline(); return; }
    std::stable_sort(found.begin(),found.end(),[&](const Candidate& a,const Candidate& b){
        return cache.rows.contains(a.key) && !cache.rows.contains(b.key);
    });
    QVector<QJsonObject> results;
    int scanned = 0, reused = 0;
    QElapsedTimer batch;
    batch.start();
    for (const Candidate& c : found) {
        if (cancelled()) return;
        const Stored previous = cache.rows.value(c.key);
        const bool hit = previous.signature == c.signature && !c.busy;
        const bool duplicate = shapes.value(c.duplicateKey) > 1;
        if (update.elapsed() > 150 || results.isEmpty()) {
            emit progress(tr("正在检索 %1 / %2").arg(results.size()+1).arg(found.size()));
            update.restart();
        }
        QJsonObject item;
        if (c.busy) {
            item = {{"issues",QJsonArray{"录制中或存在未合并的 SQLite 日志"}},{"name",QDir(c.path).dirName()},
                    {"categories",QJsonArray{}},{"topics",QJsonArray{}},{"tasks",QJsonArray{}},
                    {"events",QJsonArray{}},{"stages",QJsonArray{}},{"reports",QJsonArray{}},
                    {"start",""},{"date",""},{"duration",0},{"task_note",""},{"note",""}};
        } else if (hit) {
            item = previous.data;
            ++reused;
        } else {
            item = analyzeBag(c.path,cancelled);
            ++scanned;
        }
        if (cancelled()) return;
        item["key"] = c.key;
        const bool needHash = duplicate && item["group"].toString().isEmpty() && item["issues"].toArray().isEmpty();
        if (needHash) item["group"] = digest(c,cancelled);
        if (cancelled()) return;
        if ((!hit || needHash) && !c.busy) {
            const Candidate after = identify(root,QDir(c.path));
            if (after.signature != c.signature || after.busy) {
                item["issues"] = QJsonArray{"扫描期间文件变化，请刷新"};
            } else if ((item["issues"].toArray().isEmpty() || !item["metadata"].toBool())
                       && item["signal_error"].toString().isEmpty()) {
                cache.save(c,item);
            }
        }
        if (!duplicate) item.remove("group");
        const QJsonObject note = notes.value(c.key);
        if (!note.isEmpty() && note["start_ns"] == item["start_ns"]) {
            QJsonArray reports;
            for (const QJsonValue& report : note["reports"].toArray()) {
                const QJsonObject entry = report.toObject();
                reports.append(QJsonObject{{"title",entry["title"].toString()},
                                           {"excerpt",entry["excerpt"].toString()}});
            }
            item["reports"] = reports;
            item["note"] = note["note"].toString();
        }
        results << item;
        if (batch.elapsed() > 700 && results.size() < found.size()) {
            emit snapshot(sortedRows(results),tr("正在检索 %1 / %2").arg(results.size()).arg(found.size()),false);
            batch.restart();
        }
    }
    if (cancelled()) return;
    if (!root.exists() || !root.isReadable()) { offline(); return; }
    if (complete) cache.removeMissing(keys);
    QString status = tr("新扫描 %1 · 复用 %2").arg(scanned).arg(reused);
    if (!complete) status += tr(" · 部分目录不可读");
    if (!cache.error.isEmpty()) status += tr(" · 缓存不可用 %1").arg(cache.error);
    emit snapshot(sortedRows(results),status,true);
}
}
