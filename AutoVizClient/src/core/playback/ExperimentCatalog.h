#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QMap>
#include <QVector>
#include <QStringList>

namespace autoviz::playback {
struct ExperimentPart {
    QString label;
    qint64 begin = 0;
    qint64 end = 0;
    QVector<int> parts;
    bool isTask = false;
};

// Presentation intervals only. Original stages and event indices stay intact for export.
struct NavigationPart {
    QString label;
    qint64 begin, end;
    bool isTask;
    QVector<NavigationPart> children;
};

struct Experiment {
    QString key, path, date, clock, title, detail, search, group, problem;
    qint64 origin = 0;
    int duration = 0;
    QStringList labels;
    QMap<QString,qint64> topicCounts;
    bool readable = false;
    QVector<ExperimentPart> events, stages;
    QVector<NavigationPart> navigation() const;
};

// Catalog timestamps are absolute nanoseconds, never JSON floating point.
class ExperimentCatalog {
public:
    void replace(const QString& bagRoot, const QJsonArray& rows);
    bool exportHtml(const QString& path, QString& error) const;
    const QByteArray& contentHash() const { return m_hash; }
    const QVector<Experiment>& entries() const { return m_entries; }

private:
    QString m_root;
    QJsonArray m_rows;
    QByteArray m_hash;
    QVector<Experiment> m_entries;
};
}
