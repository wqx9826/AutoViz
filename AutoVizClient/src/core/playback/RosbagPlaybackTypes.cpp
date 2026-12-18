#include "core/playback/RosbagPlaybackTypes.h"

namespace autoviz::playback {

QString playbackClockText(qint64 ns, bool precise)
{
    const qint64 ms = qMax<qint64>(0, (ns + (precise ? 500000 : 0)) / 1000000);
    const QString time = QStringLiteral("%1:%2").arg(ms/60000,2,10,QChar('0'))
                                              .arg(ms/1000%60,2,10,QChar('0'));
    return precise ? time + QStringLiteral(".%1").arg(ms%1000,3,10,QChar('0')) : time;
}

QString playbackStateText(PlaybackState state)
{
    switch (state) {
    case PlaybackState::Validating: return QStringLiteral("正在验证");
    case PlaybackState::Ready: return QStringLiteral("已就绪");
    case PlaybackState::Playing: return QStringLiteral("正在播放");
    case PlaybackState::Paused: return QStringLiteral("已暂停");
    case PlaybackState::Stopped: return QStringLiteral("已停止");
    case PlaybackState::Completed: return QStringLiteral("播放完成");
    case PlaybackState::Error: return QStringLiteral("错误");
    case PlaybackState::Empty:
    default: return QStringLiteral("未加载");
    }
}

}  // namespace autoviz::playback
