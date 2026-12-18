#pragma once
#include "BagCsvExport.h"
#include <QFile>
#include <QHash>

namespace autoviz::playback::csv {
using Values = QHash<QByteArray,QByteArray>;
QStringList summaryTopics();

class SummaryCsv {
public:
    SummaryCsv(const CsvRequest& request, CsvResult& result, const std::function<bool()>& cancelled);
    bool open(const QString& path);
    bool add(const QString& topic,qint64 stamp,Values values);
    bool finish();
private:
    bool advance(qint64 until);
    bool sample();
    void updateMileage(const Values& values);
    const CsvRequest& m_request;
    CsvResult& m_result;
    std::function<bool()> m_cancelled;
    QFile m_file;
    struct Frame {
        qint64 stamp = -1;
        Values values;
    };
    QVector<Frame> m_frames;
    qint64 m_next = -1, m_last = -1, m_step;
    double m_mileage = 0, m_x = 0, m_y = 0;
    QByteArray m_originX, m_originY;
    bool m_hasPosition = false;
};
}
