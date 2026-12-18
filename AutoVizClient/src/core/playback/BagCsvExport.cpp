#include "BagCsvExport.h"
#include "BagManifest.h"
#include "CdrReader.h"
#include "CsvSchemas.h"
#include "SummaryCsv.h"
#include "PlaybackCache.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <QVariant>
#include <map>
#include <memory>

namespace autoviz::playback {
namespace {
using namespace csv;
const QString kBehavior = "/behavior_tree_state";
const QString kInstruction = "/instruction_type";

QString filename(const Schema& spec)
{
    if (spec.topic == kBehavior || spec.topic == kInstruction)
        return "behavior_instruction_state.csv";
    return spec.topic.mid(1) + ".csv";
}

QByteArray header(const Schema& spec)
{
    QByteArray line = QByteArray::fromHex("efbbbf") + "时间,时间戳";
    const bool combined = filename(spec) == "behavior_instruction_state.csv";
    if (combined) line += ",消息类型";
    for (const Schema& schema : schemas()) {
        if (filename(schema) != filename(spec)) continue;
        for (const Field& f : schema.fields) { line += ','; line += f.header; }
    }
    return line + '\n';
}

QByteArray textCell(QString value)
{
    // Keep message text literal when opened in a spreadsheet.
    const QString trimmed = value.trimmed();
    if (!trimmed.isEmpty() && QString("=+-@").contains(trimmed.front())) value.prepend('\'');
    value.replace('"',"\"\"");
    return '"' + value.toUtf8() + '"';
}

bool appendValue(CdrReader& r, Kind type, QByteArray& line, QString& error)
{
    switch (type) {
    case Kind::U8: { quint8 n; if (!r.u8(n,&error)) return false; line += QByteArray::number(n); break; }
    case Kind::I8: { qint8 n; if (!r.i8(n,&error)) return false; line += QByteArray::number(n); break; }
    case Kind::I16: { qint16 n; if (!r.i16(n,&error)) return false; line += QByteArray::number(n); break; }
    case Kind::I64: { qint64 n; if (!r.i64(n,&error)) return false; line += QByteArray::number(n); break; }
    case Kind::U32: { quint32 n; if (!r.u32(n,&error)) return false; line += QByteArray::number(n); break; }
    case Kind::F64: {
        double n;
        if (!r.f64Raw(n,&error)) return false;
        line += QByteArray::number(n,'g',17);
        break;
    }
    case Kind::Bool: { bool n; if (!r.boolean(n,&error)) return false; line += (n ? "True" : "False"); break; }
    case Kind::Text: { QString s; if (!r.string(s,&error)) return false; line += textCell(s); break; }
    }
    return true;
}

bool makeRow(const Schema& spec, qint64 ns, const QByteArray& bytes, QByteArray& line, QString& error, Values* values)
{
    CdrReader r(bytes);
    if (!r.begin(&error)) return false;
    const ChassisCdrLayout layout = chassisCdrLayout(bytes);
    const ChassisCommandCdrLayout command = chassisCommandCdrLayout(bytes);
    if ((spec.topic == "/chassis_states" && layout == ChassisCdrLayout::Invalid)
        || (spec.topic == "/chassis_command" && command == ChassisCommandCdrLayout::Invalid)) {
        error = QStringLiteral("未知底盘消息布局（%1 字节）").arg(bytes.size());
        return false;
    }
    if (!values) {
        const QDateTime time = QDateTime::fromMSecsSinceEpoch(ns/1000000,Qt::OffsetFromUTC,8*3600);
        line = time.toString("yyyy-MM-dd HH:mm:ss.zzz").toLatin1() + ',' + QByteArray::number(ns/1000000000)
            + '.' + QByteArray::number(ns%1000000000).rightJustified(9,'0');
        if (spec.topic == kBehavior || spec.topic == kInstruction) line += ',' + spec.title.toUtf8();
        if (spec.topic == kInstruction) line += ','; // Empty behavior_tree_state column.
    } else values->reserve(spec.fields.size());
    for (const Field& f : spec.fields) {
        if (!values) line += ',';
        if (f.group == Group::Heading && (layout == ChassisCdrLayout::Legacy ||
                                          layout == ChassisCdrLayout::LegacyWithTail)) continue;
        if (f.group == Group::Tail && (layout == ChassisCdrLayout::Legacy ||
                                       layout == ChassisCdrLayout::Current)) continue;
        if (f.group == Group::Vertical && layout != ChassisCdrLayout::CurrentWithAllThrusterMotors) continue;
        if (f.group == Group::AfterDiveSpeed && command == ChassisCommandCdrLayout::LegacyWithDiveSpeed) {
            double retired;
            if (!r.f64Raw(retired,&error)) return false;
        }
        if (!appendValue(r,f.kind,values ? (*values)[f.key] : line,error)) return false;
    }
    if (values) return r.finished(&error);
    if (spec.topic == kBehavior) line += ",,,,";
    line += '\n';
    return r.finished(&error);
}

struct Output {
    QTemporaryDir& folder;
    CsvResult& result;
    std::map<QString,std::unique_ptr<QFile>> files;
    QMap<QString,qint64> counts;
    std::unique_ptr<SummaryCsv> summary;

    bool write(const Schema& spec,qint64 ns,const QByteArray& bytes)
    {
        QByteArray line;
        Values values;
        if (!makeRow(spec,ns,bytes,line,result.error,summary ? &values : nullptr)) {
            result.error.prepend(spec.topic + " @ " + QString::number(ns) + "  ");
            return false;
        }
        ++counts[spec.topic];
        if (summary) return summary->add(spec.topic,ns,std::move(values));
        const QString name = filename(spec);
        std::unique_ptr<QFile>& file = files[name];
        if (!file) {
            file = std::make_unique<QFile>(folder.filePath(name));
            const QByteArray headings = header(spec);
            if (!file->open(QIODevice::WriteOnly|QIODevice::NewOnly) || file->write(headings) != headings.size()) {
                result.error = file->errorString();
                return false;
            }
        }
        if (file->write(line) != line.size()) { result.error = file->errorString(); return false; }
        ++result.rows[name];
        return true;
    }
};

bool readPart(QSqlDatabase& db,const CsvRequest& request,Output& output,
              const std::function<bool()>& cancelled,const std::function<void(const QString&)>& progress)
{
    QString& error = output.result.error;
    if (!db.open()) { error = db.lastError().text(); return false; }
    QSqlQuery q(db);
    if (!q.exec("SELECT id,name,type,serialization_format FROM topics")) {
        error = q.lastError().text();
        return false;
    }
    QMap<int,const Schema*> selected;
    QStringList ids;
    while (q.next()) {
        const QString topic = q.value(1).toString();
        if (!request.topics.contains(topic)) continue;
        for (const Schema& schema : schemas()) {
            if (topic != schema.topic) continue;
            if (q.value(2).toString() != schema.type || q.value(3).toString() != "cdr") {
                error = topic + " 消息类型或编码不匹配";
                return false;
            }
            const int id = q.value(0).toInt();
            selected.insert(id,&schema);
            ids << QString::number(id);
        }
    }
    if (q.lastError().isValid()) { error = q.lastError().text(); return false; }
    if (ids.isEmpty()) return true;
    q.setForwardOnly(true);
    QString sql = QStringLiteral("SELECT topic_id,timestamp,data FROM messages WHERE topic_id IN (%1)").arg(ids.join(','));
    if (request.beginNs) sql += " AND timestamp BETWEEN ? AND ?";
    if (!q.prepare(sql + " ORDER BY timestamp,id")) { error = q.lastError().text(); return false; }
    if (request.beginNs) { q.addBindValue(request.summaryHz ? qMax<qint64>(0,request.beginNs-3000000000LL) : request.beginNs); q.addBindValue(request.endNs); }
    if (!q.exec()) { error = q.lastError().text(); return false; }
    qint64 count = 0;
    while (q.next()) {
        if (cancelled()) return false;
        const Schema* schema = selected.value(q.value(0).toInt());
        if (!output.write(*schema,q.value(1).toLongLong(),q.value(2).toByteArray())) return false;
        if (++count % 10000 == 0) progress(QStringLiteral("本卷已导出 %1 条消息").arg(count));
    }
    if (q.lastError().isValid()) { error = q.lastError().text(); return false; }
    return true;
}
}

QVector<CsvChoice> csvChoices()
{
    QVector<CsvChoice> result;
    for (const Schema& spec : csv::schemas())
        result.append({spec.topic,spec.title,filename(spec),spec.topic == "/location" || spec.topic == "/raw_ins"});
    return result;
}

CsvResult exportBagCsv(const CsvRequest& options, const std::function<bool()>& cancelled,
                       const std::function<void(const QString&)>& progress)
{
    CsvResult result;
    CsvRequest request = options;
    if (request.summaryHz) {
        if (request.summaryHz!=1 && request.summaryHz!=10 && request.summaryHz!=100) {
            result.error = "采样频率无效";
            return result;
        }
        request.topics = csv::summaryTopics();
    }
    const BagManifest bag = BagManifest::read(request.source);
    if (!bag.error.isEmpty()) { result.error = bag.error; return result; }
    const QDir dest(request.destination);
    const QString source = QDir(request.source).canonicalPath();
    const QString relative = QDir(source).relativeFilePath(dest.canonicalPath());
    if (request.destination.isEmpty() || !dest.exists() || relative == "." ||
        (!QDir::isAbsolutePath(relative) && relative != ".." && !relative.startsWith("../"))) {
        result.error = "请在原始 bag 目录之外选择保存位置";
        return result;
    }
    if (request.beginNs < 0 || request.endNs < request.beginNs || (!request.beginNs && request.endNs)) {
        result.error = "导出范围无效";
        return result;
    }
    QTemporaryDir folder(dest.filePath(".autoviz-XXXXXX"));
    if (!folder.isValid()) { result.error = folder.errorString(); return result; }
    Output output{folder,result,{},{},{}};
    const QString table = folder.filePath("分析总表.csv");
    if (request.summaryHz) {
        output.summary = std::make_unique<csv::SummaryCsv>(request,result,cancelled);
        if (!output.summary->open(table)) return result;
    }
    const QString connection = QUuid::createUuid().toString();
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE",connection);
        db.setConnectOptions("QSQLITE_OPEN_READONLY");
        for (int i=0; i<bag.parts.size() && !cancelled(); ++i) {
            progress(QStringLiteral("正在处理第 %1 / %2 卷").arg(i+1).arg(bag.parts.size()));
            QString path = QDir(request.source).filePath(bag.parts[i]);
            std::unique_ptr<QTemporaryDir> temp;
            if (bag.compressed) {
                const QString cache = PlaybackCache::cacheRoot();
                if (!QDir().mkpath(cache)) { result.error = "无法创建解压缓存"; break; }
                temp = std::make_unique<QTemporaryDir>(cache + "/csv-XXXXXX");
                if (!temp->isValid()) { result.error = temp->errorString(); break; }
                const QString part = temp->filePath("part.db3");
                if (!PlaybackCache::decompress(path,part,cancelled,result.error)) break;
                path = part;
            }
            db.setDatabaseName(path);
            const bool ok = readPart(db,request,output,cancelled,progress);
            db.close();
            if (!ok) break;
        }
    }
    QSqlDatabase::removeDatabase(connection);
    if (cancelled()) { result.cancelled = true; return result; }
    if (!result.error.isEmpty()) return result;
    if (!request.beginNs) {
        for (const QJsonValue& v : bag.topics) {
            const QJsonObject item = v.toObject();
            const QString topic = item["name"].toString();
            if (request.topics.contains(topic) && output.counts.value(topic) != qint64(item["count"].toDouble())) {
                result.error = topic + " 消息数与清单不一致，已取消导出";
                return result;
            }
        }
    }
    const QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz");
    if (output.summary) {
        if (!output.summary->finish() || cancelled()) { result.cancelled = cancelled(); return result; }
        const QString target = dest.filePath(QDir(request.source).dirName()+"_分析总表_"+stamp+".csv");
        if (!QFile::rename(table,target)) { result.error = "无法保存分析总表，请检查目录权限"; return result; }
        result.path = target;
        return result;
    }
    if (output.files.empty()) { result.error = "所选范围内没有这些话题的消息"; return result; }
    for (auto& entry : output.files) {
        if (!entry.second->flush()) { result.error = entry.second->errorString(); return result; }
    }
    output.files.clear();
    const QString name = QDir(request.source).dirName() + "_CSV_" + stamp;
    const QString target = dest.filePath(name);
    if (!QDir().rename(folder.path(),target)) { result.error = "无法保存 CSV 目录，请检查目录权限或重试"; return result; }
    folder.setAutoRemove(false);
    result.path = target;
    return result;
}
}
