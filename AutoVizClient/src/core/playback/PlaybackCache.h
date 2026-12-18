#pragma once
#include <QHash>
#include <QTemporaryDir>
#include <functional>
#include <memory>

namespace autoviz::playback {

// Owned by the playback worker. Close all SQL connections before destruction.
class PlaybackCache {
public:
    using Cancelled = std::function<bool()>;
    using Progress = std::function<void(int, const QString&)>;
    static QString cacheRoot();
    static bool decompress(const QString& input, const QString& output,
                           const Cancelled& cancelled, QString& error);
    void discard(const QString& prepared);
    QString prepare(const QString& directory, const QStringList& files,
                    const QString& supportedTopics, const Cancelled& cancelled,
                    const Progress& progress, QString& error);

private:
    std::unique_ptr<QTemporaryDir> m_session;
    QHash<QByteArray, QString> m_prepared;
};
}
