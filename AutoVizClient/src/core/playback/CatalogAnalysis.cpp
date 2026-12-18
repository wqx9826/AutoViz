#include "CatalogAnalysis.h"
#include "BagManifest.h"
#include "PlaybackCache.h"
#include "RobotWsCdrDecoder.h"

#include <QDateTime>
#include <QDir>
#include <QMap>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <QVariant>
#include <algorithm>

namespace autoviz::playback {
namespace {
const QString kCommand = "/chassis_command";
const QString kParams = "/task_params";
const QMap<QString, QString> kActions = {{"/move_action/_action/status", "运动"},
                                        {"/depth_command_action/_action/status", "深度"}};
const QString kInspection = "/navigation/inspection_response";
constexpr int kAscent = 256;

QJsonArray categories(const QJsonArray& topics)
{
    static const QMap<QString, QStringList> rules = {
        {"定位",{"/location","/raw_ins","/gnss/","/imu/","/fog/","/dvl/"}},
        {"底盘",{"/chassis_states","/chassis_command"}}, {"规划",{"/global_path","/local_path"}},
        {"运动任务",{"/move_action/"}}, {"深度",{"/depth/","/depth_command_action/"}},
        {"声呐",{"/sonar/","/sonar_frame_source/","/sonar_detection/"}}, {"相机",{"/visible_camera/"}},
        {"磁场",{"/magnetic/"}}, {"DVL",{"/dvl/"}}, {"目标检测",{"/targets/","/detection/"}},
        {"任务状态",{"/system_run_states","/task_params","/behavior_tree_state"}}};
    QStringList labels;
    for (const QJsonValue& row : topics) {
        const QJsonObject topic = row.toObject();
        if (topic["count"].toDouble() <= 0) continue;
        const QString name = topic["name"].toString();
        for (auto it = rules.cbegin(); it != rules.cend(); ++it)
            for (const QString& prefix : it.value())
                if (name == prefix || (prefix.endsWith('/') && name.startsWith(prefix))) labels << it.key();
    }
    labels.removeDuplicates();
    return QJsonArray::fromStringList(labels);
}

struct Run {
    QString topic;
    int value;
    qint64 first, last;
    int count;

    QString label(const QString& date) const
    {
        if (topic == kParams) return QStringLiteral("任务号 %1").arg(value);
        if (value == kAscent) return "紧急上浮";
        if (value == 2 && date <= "2026-08-19") return "模式 2（旧版含义待核）";
        static const QStringList modes = {"", "定深浮潜","着底","浮力调节","定深航行","模式 5",
            "自主爬行","遥控航行","遥控爬行","模式 9","航行中心转向","爬行中心转向"};
        return modes.value(value, QStringLiteral("模式 %1").arg(value));
    }
};

struct Analysis {
    QMap<QString, QVector<QPair<qint64, int>>> states;
    QVector<Run> runs;
    QMap<QString, qint64> counts;
    QString playbackError;

    bool addSignal(const QString& name, const QByteArray& bytes, qint64 time, QMap<QString,int>& active)
    {
        // Historical layouts have different tails but share these first three CDR octets.
        if (bytes.size() < 7 || bytes[0] != 0 || quint8(bytes[1]) > 1 || quint8(bytes[6]) > 1)
            return false;
        const int a = quint8(bytes[4]), b = quint8(bytes[5]);
        const bool flag = bytes[6] != 0;
        if (name == kCommand && b > 1) return false;
        const int value = name == kParams ? (a == 2 && flag ? b : 0) : (flag ? kAscent : b ? a : 0);
        const int previous = active.value(name, -1);
        if (!value) active.remove(name);
        else if (previous >= 0 && runs[previous].value == value) {
            Run& run = runs[previous];
            run.first = qMin(time, run.first);
            run.last = qMax(time, run.last);
            ++run.count;
        } else {
            active[name] = runs.size();
            runs.append(Run{name,value,time,time,1});
        }
        return true;
    }

    QString scanPart(QSqlDatabase& db, const QString& path, const std::function<bool()>& cancelled)
    {
        db.setDatabaseName(path);
        if (!db.open()) return db.lastError().text();
        QSqlQuery q(db);
        if (!q.exec("SELECT id,name,type,serialization_format FROM topics")) return q.lastError().text();
        QMap<int,QString> names;
        QStringList ids;
        while (q.next()) {
            const QString name = q.value(1).toString();
            if (name != kCommand && name != kParams && !kActions.contains(name) && name != kInspection) continue;
            if (q.value(2).toString() != RobotWsCdrDecoder::expectedType(name) || q.value(3).toString() != "cdr")
                return name + " 类型或编码不匹配";
            const int id = q.value(0).toInt();
            names[id] = name;
            ids << QString::number(id);
        }
        if (ids.isEmpty()) return {};
        q.setForwardOnly(true);
        if (!q.exec(QStringLiteral("SELECT topic_id,timestamp,data FROM messages WHERE topic_id IN (%1) ORDER BY id")
                    .arg(ids.join(',')))) return q.lastError().text();
        QMap<QString,int> active;
        while (q.next()) {
            if (cancelled()) return "已取消";
            const QString name = names.value(q.value(0).toInt());
            const qint64 time = q.value(1).toLongLong();
            const QByteArray bytes = q.value(2).toByteArray();
            ++counts[name];
            if (name == kParams || name == kCommand) {
                if (!addSignal(name,bytes,time,active)) return name + " CDR 前缀异常";
                continue;
            }
            if (name == kInspection && !playbackError.isEmpty()) continue;
            RobotWsCdrDecoder::ActionDiagnosticCache diagnostics;
            ::autoviz::VisualizationSnapshot scratch;
            QString error;
            if (!RobotWsCdrDecoder::decode(name,RobotWsCdrDecoder::expectedType(name),bytes,time,
                                           &scratch,&error,&diagnostics)) {
                if (name != kInspection) return name + " " + error;
                playbackError = name + " " + error;
                continue;
            }
            for (auto it = diagnostics.cbegin(); it != diagnostics.cend(); ++it)
                states[kActions.value(name) + it.key()].append(qMakePair(time,it->nativeStatus));
        }
        return q.lastError().text();
    }

    void finish(QJsonObject& item, qint64 origin)
    {
        QVector<qint64> cuts;
        QJsonArray tasks;
        for (auto it = states.begin(); it != states.end(); ++it) {
            auto& observations = it.value();
            std::stable_sort(observations.begin(),observations.end(),[](const auto& a,const auto& b){
                return a.first < b.first;
            });
            QJsonArray changes, stamps;
            int last = -1;
            bool running = false;
            for (const auto& row : observations) {
                if (row.second == last) continue;
                last = row.second;
                running |= last == 2;
                changes.append(QJsonArray{(row.first-origin)/1e9,last});
                stamps.append(QString::number(row.first));
            }
            if (running)
                for (const QJsonValue& t : stamps) cuts << t.toString().toLongLong();
            tasks.append(QJsonObject{{"action",it.key().left(2)},{"uuid",it.key().mid(2)},
                                     {"changes",changes},{"stamps",stamps}});
        }
        std::sort(cuts.begin(),cuts.end());
        std::stable_sort(runs.begin(),runs.end(),[](const Run& a,const Run& b){return a.first < b.first;});
        const QString date = item["date"].toString();
        QJsonArray events, stages;
        int window = -1;
        for (const Run& run : runs) {
            const int next = int(std::upper_bound(cuts.cbegin(),cuts.cend(),run.first) - cuts.cbegin());
            const QString label = run.label(date);
            QJsonObject event{{"source",run.topic},{"label",label},{"start_ns",QString::number(run.first)},
                              {"end_ns",QString::number(run.last)},{"count",run.count},
                              {"start",(run.first-origin)/1e9},{"end",(run.last-origin)/1e9}};
            event["value"] = run.value == kAscent ? QJsonValue("ascent") : QJsonValue(run.value);
            const int index = events.size();
            events.append(event);
            if (!stages.isEmpty() && run.topic == kCommand && window == next) {
                QJsonObject prior = stages.last().toObject();
                const qint64 gap = run.first - prior["end_ns"].toString().toLongLong();
                if (prior["label"].toString() == label && gap >= 0 && gap <= 500000000LL) {
                    QJsonArray parts = prior["parts"].toArray();
                    parts.append(index);
                    prior["parts"] = parts;
                    prior["count"] = prior["count"].toInt() + run.count;
                    prior["end_ns"] = event["end_ns"];
                    prior["end"] = event["end"];
                    stages.replace(stages.size()-1,prior);
                    continue;
                }
            }
            event["parts"] = QJsonArray{index};
            stages.append(event);
            window = next;
        }
        item["tasks"] = tasks;
        item["task_note"] = tasks.isEmpty() ? "未观察到运动或深度任务状态" : "";
        item["events"] = events;
        item["stages"] = stages;
        item["playback_error"] = playbackError;
    }
};

// For an incomplete recording, show a read-only summary without offering playback.
QString inspectOrphan(QSqlDatabase& db, const QDir& directory, BagManifest& manifest)
{
    const QStringList files = directory.entryList({"*.db3"},QDir::Files | QDir::NoSymLinks);
    if (files.size() != 1) return {};
    const QString path = directory.filePath(files.first());
    if (BagManifest::hasJournal(path)) return "存在未合并日志";
    db.setDatabaseName(path);
    if (!db.open()) return db.lastError().text();
    QSqlQuery q(db);
    if (!q.exec("SELECT min(timestamp),max(timestamp) FROM messages") || !q.next()) return q.lastError().text();
    manifest.startNs = q.value(0).toLongLong();
    manifest.durationNs = q.value(1).toLongLong() - manifest.startNs;
    if (!q.exec("SELECT name,type,count(messages.id) FROM topics LEFT JOIN messages ON topics.id=messages.topic_id GROUP BY topics.id"))
        return q.lastError().text();
    while (q.next()) manifest.topics.append(QJsonObject{{"name",q.value(0).toString()},
        {"type",q.value(1).toString()},{"count",q.value(2).toDouble()}});
    manifest.parts = files;
    return q.lastError().text();
}
}

QJsonObject analyzeBag(const QString& directory, const std::function<bool()>& cancelled)
{
    const QDir dir(directory);
    BagManifest manifest = BagManifest::read(directory);
    const bool orphan = !dir.exists("metadata.yaml");
    const QString connection = QUuid::createUuid().toString();
    QString error = manifest.error;
    Analysis analysis;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE",connection);
        db.setConnectOptions("QSQLITE_OPEN_READONLY");
        if (orphan) {
            const QString problem = inspectOrphan(db,dir,manifest);
            db.close();
            error = problem.isEmpty() ? QString() : problem;
        }
        for (const QString& part : manifest.parts) {
            if (!error.isEmpty() || cancelled()) break;
            QString path = dir.filePath(part);
            std::unique_ptr<QTemporaryDir> temp;
            if (manifest.compressed) {
                const QString root = PlaybackCache::cacheRoot();
                if (!QDir().mkpath(root)) { error = "无法创建解压缓存目录"; break; }
                temp = std::make_unique<QTemporaryDir>(root + "/scan-XXXXXX");
                if (!temp->isValid()) { error = temp->errorString(); break; }
                const QString output = temp->filePath("part.db3");
                if (!PlaybackCache::decompress(path,output,cancelled,error)) break;
                path = output;
            }
            error = analysis.scanPart(db,path,cancelled);
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(connection);
    QJsonArray issues;
    if (orphan) issues.append("缺少 metadata.yaml");
    if (!error.isEmpty()) issues.append(error);
    const QDateTime start = QDateTime::fromSecsSinceEpoch(manifest.startNs / 1000000000LL,Qt::OffsetFromUTC,8*3600);
    QJsonObject item{{"name",dir.dirName()},{"start_ns",QString::number(manifest.startNs)},
                     {"duration",manifest.durationNs / 1e9},{"metadata",!orphan},
                     {"date",manifest.startNs > 0 ? start.date().toString(Qt::ISODate) : QString()},
                     {"start",manifest.startNs > 0 ? start.toString(Qt::ISODate) : QString()},
                     {"topics",manifest.topics},{"categories",categories(manifest.topics)},
                     {"splits",int(manifest.parts.size())},{"compression",manifest.compressed ? "zstd" : ""},
                     {"issues",issues},{"reports",QJsonArray{}},{"note",""},{"signal_error",""}};
    for (const QJsonValue& v : manifest.topics) {
        const QJsonObject t = v.toObject();
        const QString name = t["name"].toString();
        if ((name == kParams || name == kCommand || kActions.contains(name))
            && analysis.counts.value(name) != qint64(t["count"].toDouble()) && issues.isEmpty())
            item["signal_error"] = name + " 消息计数与元数据不符";
    }
    analysis.finish(item,manifest.startNs);
    return item;
}
}
