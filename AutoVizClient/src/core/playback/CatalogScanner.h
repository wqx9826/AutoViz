#pragma once
#include <QJsonArray>
#include <QThread>

namespace autoviz::playback {

class CatalogScanner final : public QThread {
    Q_OBJECT
public:
    explicit CatalogScanner(const QString& root, QObject* parent = nullptr,
                            const QString& indexFile = databasePath());
    static QString databasePath();

signals:
    void progress(const QString& message);
    void snapshot(const QJsonArray& bags, const QString& status, bool complete);

protected:
    void run() override;

private:
    QString m_root, m_indexFile;
};
}
