#include "PlaybackCache.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <zstd.h>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QVariant>

namespace autoviz::playback {
namespace {
QByteArray fingerprint(const QDir& dir, const QStringList& parts)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QStringList inputs = parts;
    inputs.prepend("metadata.yaml");
    for (const QString& part : inputs) {
        const QFileInfo info(dir.filePath(part));
        hash.addData(info.canonicalFilePath().toUtf8());
        hash.addData(QByteArray::number(info.size()) + ':' +
                     QByteArray::number(info.lastModified().toMSecsSinceEpoch()) + ';');
    }
    return hash.result();
}

// Only one attached DB at a time, including when the bag has >10 splits.
// Destination IDs follow manifest order then original row ID, preserving ties.
bool merge(QSqlDatabase& db, const QDir& dir, const QStringList& parts,
           const QString& topics, const PlaybackCache::Cancelled& cancelled,
           const PlaybackCache::Progress& progress, QString& error)
{
    if (!db.open()) { error = db.lastError().text(); return false; }
    QSqlQuery q(db);
    const auto exec = [&](const QString& sql) {
        if (q.exec(sql)) return true;
        error = q.lastError().text();
        return false;
    };
    if (!exec("CREATE TABLE topics(id INTEGER PRIMARY KEY, name TEXT, type TEXT,"
              "serialization_format TEXT, UNIQUE(name,type,serialization_format))") ||
        !exec("CREATE TABLE messages(id INTEGER PRIMARY KEY,topic_id INTEGER,timestamp INTEGER,data BLOB)"))
        return false;
    const QString tmp = db.databaseName() + ".part";
    for (int i = 0; i < parts.size(); ++i) {
        if (cancelled()) return false;
        const QString label = QObject::tr("分卷 %1/%2 · %3").arg(i + 1).arg(parts.size()).arg(parts[i]);
        progress(65 * i / parts.size(), QObject::tr("正在解压 %1").arg(label));
        if (QStorageInfo(QFileInfo(tmp).absolutePath()).bytesAvailable() < 32 * 1024 * 1024) {
            error = QObject::tr("回放缓存空间不足，%1").arg(label);
            return false;
        }
        if (!PlaybackCache::decompress(dir.filePath(parts[i]), tmp, cancelled, error)) {
            error = label + " " + error;
            return false;
        }
        progress(65 * i / parts.size(), QObject::tr("正在校验并合并 %1").arg(label));
        q.prepare("ATTACH DATABASE ? AS part");
        q.addBindValue(tmp);
        if (!q.exec() || !exec("PRAGMA part.quick_check") || !q.next() || q.value(0).toString() != "ok") {
            error = label + QObject::tr(" SQLite 校验失败 ") + q.lastError().text();
            return false;
        }
        q.finish();
        if (!exec("INSERT OR IGNORE INTO topics(name,type,serialization_format) "
                  "SELECT name,type,serialization_format FROM part.topics WHERE name IN " + topics) ||
            !exec("SELECT count(*) FROM part.messages m JOIN part.topics t ON t.id=m.topic_id "
                  "WHERE t.name IN " + topics) || !q.next()) {
            error.prepend(label + " ");
            return false;
        }
        const qint64 count = q.value(0).toLongLong();
        q.finish();
        if (cancelled()) return false;
        if (!exec("INSERT INTO messages(topic_id,timestamp,data) SELECT dst.id,m.timestamp,m.data "
                  "FROM part.messages m JOIN part.topics t ON t.id=m.topic_id "
                  "JOIN main.topics dst USING(name,type,serialization_format) ORDER BY m.id") ||
            q.numRowsAffected() != count || !exec("DETACH DATABASE part") || !QFile::remove(tmp)) {
            error.prepend(label + QObject::tr(" 合并或校验计数失败 "));
            return false;
        }
    }
    return !cancelled() && exec("CREATE INDEX time_idx ON messages(timestamp)");
}
}

QString PlaybackCache::cacheRoot()
{
    const QString custom = qEnvironmentVariable("AUTOVIZ_PLAYBACK_CACHE");
    if (!custom.isEmpty()) return custom;
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/playback";
}

bool PlaybackCache::decompress(const QString& input, const QString& output,
                               const Cancelled& cancelled, QString& error)
{
    QFile source(input), destination(output);
    if (!source.open(QIODevice::ReadOnly) || !destination.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        error = QObject::tr("无法打开压缩分卷或临时文件");
        return false;
    }
    std::unique_ptr<ZSTD_DStream, decltype(&ZSTD_freeDStream)> stream(ZSTD_createDStream(), ZSTD_freeDStream);
    if (!stream || ZSTD_isError(ZSTD_initDStream(stream.get()))) {
        error = QObject::tr("无法初始化 zstd");
        return false;
    }
    QByteArray compressed(int(ZSTD_DStreamInSize()), Qt::Uninitialized);
    QByteArray decoded(int(ZSTD_DStreamOutSize()), Qt::Uninitialized);
    size_t remaining = 1;
    while (!source.atEnd()) {
        const qint64 bytes = source.read(compressed.data(), compressed.size());
        if (bytes <= 0) { error = source.errorString(); return false; }
        ZSTD_inBuffer in{compressed.constData(), size_t(bytes), 0};
        while (in.pos < in.size) {
            if (cancelled()) return false;
            ZSTD_outBuffer out{decoded.data(), size_t(decoded.size()), 0};
            remaining = ZSTD_decompressStream(stream.get(), &out, &in);
            if (ZSTD_isError(remaining)) {
                error = QObject::tr("解压失败：%1").arg(QString::fromLatin1(ZSTD_getErrorName(remaining)));
                return false;
            }
            if (destination.write(decoded.constData(), qint64(out.pos)) != qint64(out.pos)) {
                error = destination.errorString();
                return false;
            }
        }
    }
    if (remaining != 0) { error = QObject::tr("解压失败：分卷不完整"); return false; }
    if (!destination.flush()) { error = destination.errorString(); return false; }
    return true;
}

void PlaybackCache::discard(const QString& prepared)
{
    if (prepared.isEmpty()) return;
    for (auto it = m_prepared.begin(); it != m_prepared.end(); ++it) {
        if (it.value() != prepared) continue;
        m_prepared.erase(it);
        QFile::remove(prepared);
        QDir().rmdir(QFileInfo(prepared).absolutePath());
        return;
    }
}

QString PlaybackCache::prepare(const QString& directory, const QStringList& files,
                               const QString& topics, const Cancelled& cancelled,
                               const Progress& progress, QString& error)
{
    const QDir dir(directory);
    const QByteArray key = fingerprint(dir, files);
    if (m_prepared.contains(key) && QFileInfo::exists(m_prepared.value(key))) {
        progress(65, QObject::tr("复用本次回放缓存"));
        return m_prepared.value(key);
    }
    if (!m_session) {
        const QString root = cacheRoot();
        if (QDir().mkpath(root))
            m_session = std::make_unique<QTemporaryDir>(root + "/session-XXXXXX");
    }
    if (!m_session || !m_session->isValid()) {
        error = QObject::tr("无法创建回放临时目录");
        return {};
    }
    QTemporaryDir attempt(m_session->filePath("bag-XXXXXX"));
    if (!attempt.isValid()) { error = attempt.errorString(); return {}; }
    const QString path = attempt.filePath("merged.db3");
    const QString name = QStringLiteral("merge_%1").arg(reinterpret_cast<quintptr>(this));
    bool ok;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(path);
        ok = merge(db, dir, files, topics, cancelled, progress, error);
        db.close();
    }
    QSqlDatabase::removeDatabase(name);
    if (!ok || cancelled()) return {};
    if (fingerprint(dir, files) != key) {
        error = QObject::tr("解压期间源文件发生变化，请重新加载");
        return {};
    }
    attempt.setAutoRemove(false); // now owned by the enclosing session
    m_prepared.insert(key, path);
    return path;
}
}
