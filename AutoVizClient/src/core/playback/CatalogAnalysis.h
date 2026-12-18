#pragma once
#include <QJsonObject>
#include <functional>

namespace autoviz::playback {
// Each call owns its SQLite connection and reads at most one decompressed part at a time.
QJsonObject analyzeBag(const QString& directory, const std::function<bool()>& cancelled);
}
