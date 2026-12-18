#pragma once
#include <QMap>
#include <QVector>
#include <QStringList>
#include <functional>

namespace autoviz::playback {
struct CsvChoice {
    QString topic, title, filename;
    bool containsPosition;
};
bool supportsSummary(const QMap<QString,qint64>& counts);
struct CsvRequest {
    QString source, destination;
    QStringList topics;
    qint64 beginNs = 0, endNs = 0; // Inclusive bag timestamps. Both zero means entire bag.
    int summaryHz = 0; // Zero selects the original per-topic files.
    bool includeCoordinates = false;
    bool runningOnly = false;
};
struct CsvResult {
    QString path, error;
    QMap<QString,qint64> rows;
    bool cancelled = false;
};
QVector<CsvChoice> csvChoices();
CsvResult exportBagCsv(const CsvRequest& request, const std::function<bool()>& cancelled,
                       const std::function<void(const QString&)>& progress);
}
