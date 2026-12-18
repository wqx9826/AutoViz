#include "BagManifest.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <yaml.h>

namespace autoviz::playback {
namespace {
QString scalar(yaml_node_t* node)
{
    if (!node || node->type != YAML_SCALAR_NODE) return {};
    return QString::fromUtf8(reinterpret_cast<const char*>(node->data.scalar.value),
                             int(node->data.scalar.length));
}

struct Document {
    yaml_document_t doc{};
    ~Document() { yaml_document_delete(&doc); }

    yaml_node_t* field(yaml_node_t* map, const char* name)
    {
        if (!map || map->type != YAML_MAPPING_NODE) return nullptr;
        for (auto* pair = map->data.mapping.pairs.start; pair < map->data.mapping.pairs.top; ++pair) {
            if (scalar(yaml_document_get_node(&doc, pair->key)) == QLatin1String(name))
                return yaml_document_get_node(&doc, pair->value);
        }
        return nullptr;
    }

    QVector<yaml_node_t*> list(yaml_node_t* node)
    {
        QVector<yaml_node_t*> result;
        if (node && node->type == YAML_SEQUENCE_NODE) {
            for (auto* it = node->data.sequence.items.start; it < node->data.sequence.items.top; ++it)
                result.push_back(yaml_document_get_node(&doc, *it));
        }
        return result;
    }
};
}

bool BagManifest::hasJournal(const QString& path)
{
    return QFileInfo(path + "-wal").size() > 0 || QFileInfo(path + "-journal").size() > 0;
}

BagManifest BagManifest::read(const QString& directory)
{
    BagManifest result;
    const QDir dir(directory);
    QFile file(dir.filePath("metadata.yaml"));
    const auto fail = [&](const QString& message) { result.error = message; return result; };
    if (QFileInfo(file).isSymLink() || !file.open(QIODevice::ReadOnly))
        return fail(QObject::tr("缺少可读的 metadata.yaml"));
    if (file.size() > 16 * 1024 * 1024) return fail(QObject::tr("metadata.yaml 超过 16 MB"));
    const QByteArray text = file.readAll();
    yaml_parser_t parser;
    if (!yaml_parser_initialize(&parser)) return fail(QObject::tr("无法初始化 YAML 解析器"));
    yaml_parser_set_input_string(&parser, reinterpret_cast<const unsigned char*>(text.constData()), text.size());
    Document data;
    const bool ok = yaml_parser_load(&parser, &data.doc);
    yaml_parser_delete(&parser);
    if (!ok) return fail(QObject::tr("metadata.yaml 语法错误"));
    yaml_node_t* root = data.field(yaml_document_get_root_node(&data.doc), "rosbag2_bagfile_information");
    if (!root) return fail(QObject::tr("缺少 rosbag2_bagfile_information"));
    const auto value = [&](const char* name) { return scalar(data.field(root, name)); };
    result.startNs = scalar(data.field(data.field(root, "starting_time"), "nanoseconds_since_epoch")).toLongLong();
    result.durationNs = scalar(data.field(data.field(root, "duration"), "nanoseconds")).toLongLong();
    const QString mode = value("compression_mode").toUpper();
    result.compressed = mode == "FILE";
    for (yaml_node_t* row : data.list(data.field(root, "topics_with_message_count"))) {
        yaml_node_t* meta = data.field(row, "topic_metadata");
        result.topics.append(QJsonObject{{"name", scalar(data.field(meta, "name"))},
                                         {"type", scalar(data.field(meta, "type"))},
                                         {"count", scalar(data.field(row, "message_count")).toDouble()}});
    }
    if (value("version") != "5") return fail(QObject::tr("仅支持 rosbag2 metadata version 5"));
    if (value("storage_identifier") != "sqlite3") return fail(QObject::tr("仅支持 SQLite3 存储"));
    if (!result.compressed && !mode.isEmpty() && mode != "NONE")
        return fail(QObject::tr("不支持的压缩模式 %1").arg(mode));
    if (result.compressed && value("compression_format") != "zstd")
        return fail(QObject::tr("仅支持 zstd 文件压缩"));
    QSet<QString> paths;
    for (yaml_node_t* node : data.list(data.field(root, "relative_file_paths"))) {
        const QString name = scalar(node);
        const QFileInfo fi(dir.filePath(name));
        if (name.contains('/') || name.contains('\\') || name.contains(':') || name.contains(QChar(0))
            || !name.endsWith(result.compressed ? ".db3.zstd" : ".db3", Qt::CaseInsensitive)
            || fi.isSymLink() || !fi.isFile() || !fi.isReadable() || fi.canonicalPath() != dir.canonicalPath())
            return fail(QObject::tr("分卷缺失、路径或格式无效：%1").arg(name));
        if (paths.contains(fi.canonicalFilePath())) return fail(QObject::tr("重复分卷 %1").arg(name));
        if (hasJournal(fi.absoluteFilePath())) return fail(QObject::tr("录制中或存在未合并的日志 %1").arg(name));
        paths.insert(fi.canonicalFilePath());
        result.parts << name;
        result.totalBytes += fi.size();
    }
    if (result.parts.isEmpty()) return fail(QObject::tr("未找到 relative_file_paths"));
    return result;
}
}
