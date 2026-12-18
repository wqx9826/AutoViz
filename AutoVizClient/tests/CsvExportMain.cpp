#include "core/playback/BagCsvExport.h"
#include <QCoreApplication>
#include <QDebug>
#include <QDir>

using namespace autoviz::playback;
int main(int argc,char** argv)
{
    QCoreApplication app(argc,argv);
    const QStringList args = app.arguments();
    if (args.size()<3) {
        qWarning() << "Usage: AutoVizCsvTests BAG OUT [topic1,topic2|all] [start_ns end_ns]";
        return 2;
    }
    CsvRequest request;
    request.source = QDir(args.at(1)).absolutePath();
    request.destination = QDir(args.at(2)).absolutePath();
    if (args.size()>3 && args.at(3)!="all") request.topics = args.at(3).split(',');
    else for (const CsvChoice& choice : csvChoices()) request.topics << choice.topic;
    if (args.size()==6) { request.beginNs = args.at(4).toLongLong(); request.endNs = args.at(5).toLongLong(); }
    request.summaryHz = qEnvironmentVariableIntValue("SUMMARY_HZ");
    request.includeCoordinates = qEnvironmentVariableIsSet("WITH_COORDINATES");
    request.runningOnly = qEnvironmentVariableIsSet("RUNNING_ONLY");
    int checks = 0;
    const int limit = qEnvironmentVariableIntValue("AUTOVIZ_TEST_CANCEL");
    const CsvResult result = exportBagCsv(request,[&]{return limit && ++checks > limit;},[](const QString&){});
    if (result.cancelled) { qInfo() << "Cancelled"; return 3; }
    if (!result.error.isEmpty()) { qWarning() << result.error; return 1; }
    qInfo() << result.path << result.rows;
    return 0;
}
