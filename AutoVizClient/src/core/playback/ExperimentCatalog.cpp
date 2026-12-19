#include "ExperimentCatalog.h"
#include "RobotWsCdrDecoder.h"
#include <QCryptographicHash>
#include <QDir>
#include <QDateTime>
#include <QSaveFile>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <algorithm>
#include <utility>

namespace autoviz::playback {
namespace {
QStringList strings(const QJsonValue& value)
{
    QStringList result;
    for (const QJsonValue& v : value.toArray()) result << v.toString();
    return result;
}

bool readParts(const QJsonArray& array, QVector<ExperimentPart>& parts, int limit = -1)
{
    for (const QJsonValue& v : array) {
        const QJsonObject object = v.toObject();
        ExperimentPart part;
        part.label = object["label"].toString();
        part.isTask = object["source"].toString() == "/task_params";
        part.begin = object["start_ns"].toString().toLongLong();
        part.end = object["end_ns"].toString().toLongLong();
        if (part.begin <= 0 || part.end < part.begin || part.label.isEmpty()) return false;
        for (const QJsonValue& idx : object["parts"].toArray()) {
            if (idx.toInt(-1) < 0 || idx.toInt() >= limit) return false;
            part.parts.push_back(idx.toInt());
        }
        if (limit >= 0 && part.parts.isEmpty()) return false;
        parts.push_back(part);
    }
    return true;
}
}

QVector<NavigationPart> Experiment::navigation() const
{
    // A task message is a start marker. Its publication stops long before motion ends.
    QVector<NavigationPart> roots, tasks;
    for (const ExperimentPart& stage : stages) {
        if (stage.isTask) tasks.append({stage.label, stage.begin, stage.end, true, {}});
    }
    for (int i = 1; i < tasks.size(); ++i)
        tasks[i-1].end = qMin(tasks[i-1].end, tasks[i].begin - 1);

    for (const ExperimentPart& stage : stages) {
        if (stage.isTask) continue;
        // A command can already be active at a task boundary. Split its visible
        // interval so a child never seeks back into the preceding task.
        auto next = std::upper_bound(tasks.begin(), tasks.end(), stage.begin,
            [](qint64 stamp, const NavigationPart& task) { return stamp < task.begin; });
        for (;;) {
            NavigationPart* parent = next == tasks.begin() ? nullptr : &*(next - 1);
            const qint64 start = parent ? qMax(stage.begin, parent->begin) : stage.begin;
            const qint64 end = next == tasks.end() ? stage.end : qMin(stage.end, next->begin - 1);
            NavigationPart motion{stage.label, start, end, false, {}};
            for (int index : stage.parts) {
                const ExperimentPart& event = events.at(index);
                const qint64 first = qMax(start, event.begin);
                const qint64 last = qMin(end, event.end);
                if (first <= last)
                    motion.children.append({QString(), first, last, false, {}});
            }
            if (!motion.children.isEmpty()) {
                motion.begin = motion.children.first().begin;
                motion.end = motion.children.last().end;
                if (motion.children.size() == 1) motion.children.clear();
                if (parent) {
                    parent->end = qMax(parent->end, motion.end);
                    parent->children.append(std::move(motion));
                } else {
                    roots.append(std::move(motion));
                }
            }
            if (next == tasks.end() || next->begin > stage.end) break;
            ++next;
        }
    }
    roots += tasks;
    return roots;
}

bool ExperimentCatalog::exportHtml(const QString& path, QString& error) const
{
    QFile page(":/catalog/page.html");
    if (!page.open(QIODevice::ReadOnly)) { error = page.errorString(); return false; }
    const QJsonObject data{{"bags",m_rows},{"root",m_root},
        {"updated",QDateTime::currentDateTimeUtc().addSecs(8*3600).toString("yyyy-MM-dd HH:mm:ss")}};
    QByteArray json = QJsonDocument(data).toJson(QJsonDocument::Compact);
    json.replace("<","\\u003c");
    const QByteArray bytes = page.readAll().replace("__CATALOG_DATA__",json);
    QSaveFile output(path);
    if (!path.endsWith(".html",Qt::CaseInsensitive)) {
        error = QObject::tr("请选择 .html 文件");
        return false;
    }
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit()) {
        error = output.errorString();
        return false;
    }
    return true;
}

void ExperimentCatalog::replace(const QString& root, const QJsonArray& rows)
{
    m_rows = rows;
    m_root = root;
    QVector<Experiment> entries;
    const QDir directory(root);
    for (const QJsonValue& value : rows) {
        const QJsonObject item = value.toObject();
        Experiment bag;
        bag.key = item["key"].toString();
        bag.path = QDir::cleanPath(directory.absoluteFilePath(bag.key));
        bag.group = item["group"].toString();
        bag.origin = item["start_ns"].toString().toLongLong();
        bag.date = item["date"].toString();
        bag.clock = item["start"].toString().mid(11,8);
        bag.duration = qRound(item["duration"].toDouble());
        bag.problem = strings(item["issues"]).join(" · ");

        if (bag.key.isEmpty() || QDir::isAbsolutePath(bag.key) ||
            bag.key.contains('\\') || bag.key.split('/').contains("..") ||
            !readParts(item["events"].toArray(), bag.events) ||
            !readParts(item["stages"].toArray(), bag.stages, bag.events.size())) {
            bag.problem = QObject::tr("无效的索引条目");
            bag.stages.clear();
            bag.events.clear();
        }
        bag.readable = bag.problem.isEmpty();
        if (bag.readable) bag.problem = item["playback_error"].toString();
        QStringList notes, channels, ids;
        if (!item["note"].toString().isEmpty()) notes << item["note"].toString();
        for (const QJsonValue& report : item["reports"].toArray()) {
            const QJsonObject obj = report.toObject();
            notes << obj["title"].toString() << obj["excerpt"].toString();
        }
        const QStringList supported = RobotWsCdrDecoder::supportedTopics();
        bool playable = false;
        for (const QJsonValue& topic : item["topics"].toArray()) {
            const QJsonObject obj = topic.toObject();
            if (obj["count"].toDouble() <= 0) continue;
            const QString name = obj["name"].toString();
            bag.topicCounts.insert(name,qint64(obj["count"].toDouble()));
            channels << name + "  " + QString::number(obj["count"].toInt());
            if (supported.contains(name)) playable = true;
        }
        if (!playable && bag.problem.isEmpty()) bag.problem = QObject::tr("没有可回放通道");
        for (const ExperimentPart& stage : bag.stages) {
            if (stage.isTask) ids << stage.label;
            else bag.labels << stage.label;
        }
        ids.removeDuplicates();
        bag.labels.removeDuplicates();
        if (bag.labels.isEmpty()) bag.labels = strings(item["categories"]);
        bag.title = bag.labels.isEmpty() ? item["name"].toString() : bag.labels.join(" · ");
        bag.labels += ids;
        const QStringList states = {"未知","已接收","执行中","取消中","成功","已取消","中止"};
        QStringList tasks;
        for (const QJsonValue& task : item["tasks"].toArray()) {
            const QJsonObject obj = task.toObject();
            const QJsonArray changes = obj["changes"].toArray();
            if (changes.isEmpty()) continue;
            bool running = false;
            for (const QJsonValue& change : changes)
                running |= change.toArray().at(1).toInt() == 2;
            tasks << obj["action"].toString() + " " + obj["uuid"].toString().left(8)
                     + " · " + states.value(changes.last().toArray().at(1).toInt())
                     + (running ? "" : "（未见执行过程）");
        }
        if (!item["compression"].toString().isEmpty())
            notes << QStringLiteral("zstd · %1 卷").arg(item["splits"].toInt());
        notes << ids << item["signal_error"].toString() << item["task_note"].toString();
        notes.removeAll("");
        if (!bag.problem.isEmpty()) notes.prepend(bag.problem);
        bag.detail = (QStringList{bag.key} + notes + tasks + channels).join('\n');
        bag.search = (item["name"].toString() + ' ' + bag.detail + ' ' + bag.date + ' ' + bag.title + ' ' +
                      strings(item["categories"]).join(' ')).toLower();
        entries.append(bag);
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QJsonDocument(rows).toJson(QJsonDocument::Compact));
    for (const Experiment& bag : entries) {
        hash.addData(bag.path.toUtf8());
        hash.addData(bag.problem.toUtf8());
    }
    m_hash = hash.result();
    m_entries.swap(entries);
}
}
