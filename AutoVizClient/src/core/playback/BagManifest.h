#pragma once

#include <QJsonArray>
#include <QStringList>

namespace autoviz::playback {

// Shared by indexing and playback. Only files named by the manifest belong to a recording.
struct BagManifest {
    QStringList parts;
    QJsonArray topics;
    qint64 startNs = 0;
    qint64 durationNs = 0;
    qint64 totalBytes = 0;
    bool compressed = false;
    QString error;

    static BagManifest read(const QString& directory);
    static bool hasJournal(const QString& path);
};

}
