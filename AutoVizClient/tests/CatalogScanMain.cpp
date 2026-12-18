#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>
#include <QDebug>
#include "core/playback/CatalogScanner.h"
#include "core/playback/ExperimentCatalog.h"

int testPortableCatalog();

int main(int argc,char** argv)
{
    QCoreApplication app(argc,argv);
    app.setOrganizationName("AutoViz");
    app.setApplicationName("AutoViz");
    if (app.arguments().size() == 2 && app.arguments().last() == "--self-test") return testPortableCatalog();
    if (argc != 3 && argc != 4) {
        qWarning() << "usage: AutoVizCatalogScan ROOT NEW_SNAPSHOT.json [NEW_PAGE.html]";
        return 2;
    }
    const QString output = app.arguments().at(2);
    if (QFile::exists(output)) { qWarning() << "Snapshot already exists"; return 2; }
    if (argc == 4 && QFile::exists(app.arguments().at(3))) return 2;
    autoviz::playback::CatalogScanner scanner(app.arguments().at(1));
    bool success = false;
    QObject::connect(&scanner,&autoviz::playback::CatalogScanner::snapshot,&app,
                     [&](const QJsonArray& data,const QString& status,bool done) {
        qInfo() << data.size() << status;
        if (!done) return;
        QSaveFile file(output);
        const QByteArray bytes = QJsonDocument(data).toJson(QJsonDocument::Compact);
        success = file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit();
        if (success && argc == 4) {
            autoviz::playback::ExperimentCatalog catalog;
            catalog.replace(QDir(app.arguments().at(1)).absolutePath(),data);
            QString error;
            success = catalog.exportHtml(app.arguments().at(3),error);
            if (!success) qWarning() << error;
        }
    });
    QObject::connect(&scanner,&QThread::finished,&app,&QCoreApplication::quit);
    scanner.start();
    app.exec();
    scanner.wait();
    return success ? 0 : 1;
}
