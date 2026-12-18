#include "app/MainWindow.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QKeySequence>
#include <QSettings>
#include <QSizePolicy>
#include <QSplitter>
#include <QStringList>
#include <QTextStream>
#include <QStatusBar>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

#include "core/datacenter/DataManager.h"
#include "core/model/RuntimeStatusTypes.h"
#include "core/network/RemoteVisualizationSource.h"
#include "core/playback/LocalRosbagPlaybackSource.h"
#include "core/render/SceneManager.h"
#include "ui/MainViewDisplayConfigDialog.h"
#include "ui/VisualizationView.h"
#include "ui/charts/ControlPanelStyle.h"
#include "ui/charts/ControlPanelWidget.h"
#include "ui/status/BottomStatusPanel.h"
#include "ui/network/ConnectionDialog.h"
#include "ui/playback/RosbagPlaybackDialog.h"
#include "ui/theme/UiScaleManager.h"
#include "ui/theme/UiThemeManager.h"
#include "utils/Logger.h"

namespace {
constexpr qint64 kMainViewAutoSwitchDebounceMs = 800;

QString topicStatusSummary(const autoviz::datacenter::VisualizationSnapshot& snapshot)
{
    if (snapshot.topicStatuses.isEmpty()) {
        return QStringLiteral("Topic 状态：等待");
    }

    int onlineCount = 0;
    int waitingCount = 0;
    QStringList details;
    for (const auto& status : snapshot.topicStatuses) {
        const bool online = status.messageCount > 0 && !status.timedOut;
        if (online) {
            ++onlineCount;
        } else {
            ++waitingCount;
        }
        details << QStringLiteral("%1: %2")
                       .arg(status.name, online ? QStringLiteral("在线") : QStringLiteral("等待/超时"));
    }

    return QStringLiteral("Server Adapter：%1 个通道，在线 %2，等待/超时 %3\n%4")
        .arg(snapshot.topicStatuses.size())
        .arg(onlineCount)
        .arg(waitingCount)
        .arg(details.join(QStringLiteral("\n")));
}

QString compactTopicStatusSummary(const autoviz::datacenter::VisualizationSnapshot& snapshot)
{
    if (snapshot.topicStatuses.isEmpty()) {
        return QStringLiteral("Topic 状态：等待");
    }

    int onlineCount = 0;
    int waitingCount = 0;
    for (const auto& status : snapshot.topicStatuses) {
        if (status.messageCount > 0 && !status.timedOut) {
            ++onlineCount;
        } else {
            ++waitingCount;
        }
    }
    return QStringLiteral("Adapter：%1 个通道，在线 %2，等待/超时 %3")
        .arg(snapshot.topicStatuses.size())
        .arg(onlineCount)
        .arg(waitingCount);
}

bool runModeHasMainViewCandidate(autoviz::model::RunVisualizationMode runMode,
                                 autoviz::render::MainViewMode* mode)
{
    if (mode == nullptr) {
        return false;
    }
    switch (runMode) {
    case autoviz::model::RunVisualizationMode::HorizontalMotion:
        *mode = autoviz::render::MainViewMode::TopDownXY;
        return true;
    case autoviz::model::RunVisualizationMode::VerticalMotion:
        *mode = autoviz::render::MainViewMode::VerticalProfile;
        return true;
    case autoviz::model::RunVisualizationMode::EmergencyStop:
    case autoviz::model::RunVisualizationMode::Idle:
    case autoviz::model::RunVisualizationMode::Unknown:
    default:
        return false;
    }
}
}

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
    , m_requestedMainViewMode(autoviz::render::MainViewMode::Auto)
    , m_effectiveMainViewMode(autoviz::render::MainViewMode::TopDownXY)
    , m_pendingAutoMainViewMode(autoviz::render::MainViewMode::TopDownXY)
{
    m_dataManager = new autoviz::datacenter::DataManager();
    setupUi();

    Logger::instance().setLogHandler([this](const QString& message) {
        if (m_bottomStatusPanel != nullptr) {
            m_bottomStatusPanel->appendLog(message);
        }
    });

    connectActions();
    initializeRemoteDataSource();
    initializeLocalPlaybackSource();
    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setInterval(50);
    connect(m_refreshTimer, &QTimer::timeout, this, [this]() { refreshVisualization(); });
    m_refreshTimer->start();
    refreshVisualization();
    Logger::instance().info("AutoViz Client 初始化完成，UI 仅依赖内部模型和远程协议。");
}

MainWindow::~MainWindow()
{
    Logger::instance().clearLogHandler();
    if (m_remoteSource != nullptr) {
        m_remoteSource->disconnectFromServer();
    }
    delete m_playbackSource;
    m_playbackSource = nullptr;
    delete m_dataManager;
}

void MainWindow::setupUi()
{
    setWindowTitle(tr("AutoViz"));
    const auto& scale = autoviz::ui::theme::UiScaleManager::instance();
    resize(scale.scaled(1460), scale.scaled(920));

    setupMenuBar();
    setupStatusBar();
    setupMainLayout();
    // Qt5 下整棵控件树的深浅 QSS 重抛光会破坏响应性；当前固定使用 main 的浅色基线。
    changeTheme(autoviz::ui::theme::ThemeMode::Light);
    restoreDefaultLayout();
    loadMainViewDisplaySettings();
}

void MainWindow::setupMainLayout()
{
    const auto& scale = autoviz::ui::theme::UiScaleManager::instance();
    m_visualizationView = new VisualizationView(this);
    m_sceneManager = new autoviz::render::SceneManager(m_visualizationView, this);
    m_sceneManager->initializeScene();

    m_controlPanel = new autoviz::ui::charts::ControlPanelWidget(this);
    m_bottomStatusPanel = new BottomStatusPanel(this);

    auto* central = new QWidget(this);
    auto* centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);

    m_rootSplitter = new QSplitter(Qt::Horizontal, central);
    m_rootSplitter->setChildrenCollapsible(false);
    m_rootSplitter->setHandleWidth(scale.scaled(3));

    m_leftSplitter = new QSplitter(Qt::Vertical, m_rootSplitter);
    m_leftSplitter->setChildrenCollapsible(false);
    m_leftSplitter->setHandleWidth(scale.scaled(3));
    m_visualizationView->setMinimumHeight(scale.scaled(240));
    m_leftSplitter->addWidget(m_visualizationView);
    m_leftSplitter->addWidget(m_bottomStatusPanel);
    m_bottomStatusPanel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    m_leftSplitter->setStretchFactor(0, 1);
    m_leftSplitter->setStretchFactor(1, 0);

    m_controlPanel->setMinimumWidth(scale.scaled(340));
    m_rootSplitter->addWidget(m_leftSplitter);
    m_rootSplitter->addWidget(m_controlPanel);
    m_rootSplitter->setStretchFactor(0, 7);
    m_rootSplitter->setStretchFactor(1, 3);

    centralLayout->addWidget(m_rootSplitter);
    setCentralWidget(central);
}

void MainWindow::setupMenuBar()
{
    QMenu* fileMenu = menuBar()->addMenu(tr("文件"));
    m_openConfigurationDirectoryAction = fileMenu->addAction(tr("打开配置目录"));
    fileMenu->addSeparator();
    m_exitAction = fileMenu->addAction(tr("退出"));

    m_viewMenu = menuBar()->addMenu(tr("视图"));
    m_resetViewAction = m_viewMenu->addAction(tr("重置视图"));
    m_fitVisibleDataAction = m_viewMenu->addAction(tr("适配可见数据"));
    m_fitVisibleDataAction->setShortcut(QKeySequence(Qt::Key_F));
    m_clearHistoryTrailAction = m_viewMenu->addAction(tr("清空历史轨迹"));
    m_restoreLayoutAction = m_viewMenu->addAction(tr("恢复默认布局"));
    m_viewMenu->addSeparator();
    m_mainViewDisplayManageAction = m_viewMenu->addAction(tr("主视图显示管理..."));
    setupMainViewModeMenu();

    setupConnectionMenu();
    m_playbackAction = menuBar()->addAction(tr("回放数据"));

    QMenu* helpMenu = menuBar()->addMenu(tr("帮助"));
    m_aboutAction = helpMenu->addAction(tr("关于"));
}

void MainWindow::setupConnectionMenu()
{
    m_connectionMenu = menuBar()->addMenu(tr("连接"));
    m_connectServerAction = m_connectionMenu->addAction(tr("连接 Server..."));
    m_disconnectServerAction = m_connectionMenu->addAction(tr("断开连接"));
    m_disconnectServerAction->setEnabled(false);
}

void MainWindow::setupMainViewModeMenu()
{
    m_mainViewModeMenu = m_viewMenu->addMenu(tr("主视图模式"));
    m_mainViewModeActionGroup = new QActionGroup(this);
    m_mainViewModeActionGroup->setExclusive(true);

    m_autoMainViewModeAction = m_mainViewModeMenu->addAction(tr("自动"));
    m_topDownMainViewModeAction = m_mainViewModeMenu->addAction(tr("俯视 XY"));
    m_verticalProfileMainViewModeAction = m_mainViewModeMenu->addAction(tr("垂向剖面"));

    for (auto* action : {m_autoMainViewModeAction, m_topDownMainViewModeAction, m_verticalProfileMainViewModeAction}) {
        action->setCheckable(true);
        m_mainViewModeActionGroup->addAction(action);
    }
    m_autoMainViewModeAction->setChecked(true);

    connect(m_autoMainViewModeAction, &QAction::triggered, this, [this]() {
        setRequestedMainViewMode(autoviz::render::MainViewMode::Auto);
    });
    connect(m_topDownMainViewModeAction, &QAction::triggered, this, [this]() {
        setRequestedMainViewMode(autoviz::render::MainViewMode::TopDownXY);
    });
    connect(m_verticalProfileMainViewModeAction, &QAction::triggered, this, [this]() {
        setRequestedMainViewMode(autoviz::render::MainViewMode::VerticalProfile);
    });
}

void MainWindow::setupStatusBar()
{
    const auto& scale = autoviz::ui::theme::UiScaleManager::instance();
    statusBar()->setFont(scale.font(scale.fontSizeSmall()));
    statusBar()->showMessage(tr("AutoViz Client 初始化中"));
}

void MainWindow::connectActions()
{
    connect(m_playbackAction, &QAction::triggered, this, &MainWindow::openRosbagPlaybackDialog);
    connect(m_mainViewDisplayManageAction, &QAction::triggered, this, &MainWindow::openMainViewDisplayConfigDialog);
    connect(m_openConfigurationDirectoryAction,
            &QAction::triggered,
            this,
            &MainWindow::openConfigurationDirectory);
    connect(m_connectServerAction, &QAction::triggered, this, &MainWindow::openConnectionDialog);
    connect(m_disconnectServerAction, &QAction::triggered, this, [this]() {
        if (m_remoteSource != nullptr) {
            m_remoteSource->disconnectFromServer();
        }
    });
    connect(m_visualizationView, &VisualizationView::manualNavigationStarted, this, [this]() {
        if (m_sceneManager == nullptr || !m_sceneManager->vehicleCenteredMode()) {
            return;
        }
        // 用户主动平移或缩放意味着需要固定当前观察位置；否则回放的下一帧会再次把
        // 画布拉回车辆。重新开启“车辆居中显示”即可恢复跟车。
        m_sceneManager->setVehicleCenteredMode(false);
        if (m_mainViewDisplayConfigDialog != nullptr) {
            m_mainViewDisplayConfigDialog->setVehicleCenteredMode(false);
        }
        saveMainViewDisplaySettings();
    });
    connect(m_exitAction, &QAction::triggered, this, &QWidget::close);
    connect(m_resetViewAction, &QAction::triggered, this, [this]() {
        m_sceneManager->refitVisibleData();
        statusBar()->showMessage(tr("视图已重置"), 2000);
    });
    connect(m_fitVisibleDataAction, &QAction::triggered, this, [this]() {
        m_sceneManager->refitVisibleData();
        statusBar()->showMessage(tr("已适配当前可见数据"), 2000);
    });
    connect(m_clearHistoryTrailAction, &QAction::triggered, this, [this]() {
        m_dataManager->clearHistoryTrail();
        statusBar()->showMessage(tr("历史轨迹已清空"), 2000);
    });
    connect(m_restoreLayoutAction, &QAction::triggered, this, [this]() { restoreDefaultLayout(); });
    connect(m_aboutAction, &QAction::triggered, this, [this]() {
        QMessageBox::about(this,
                           tr("关于 AutoViz"),
                           tr("AutoViz Client\n\n面向规划控制数据的跨平台可视化工具。\n"
                              "Client 只依赖 AutoViz Protocol，不依赖 ROS。"));
    });
}

void MainWindow::restoreDefaultLayout()
{
    if (m_rootSplitter == nullptr || m_leftSplitter == nullptr) {
        return;
    }
    const auto& scale = autoviz::ui::theme::UiScaleManager::instance();
    m_rootSplitter->setSizes({scale.scaled(1020), scale.scaled(440)});
    m_leftSplitter->setSizes({scale.scaled(700), scale.scaled(260)});
}

void MainWindow::changeTheme(autoviz::ui::theme::ThemeMode mode)
{
    auto& theme = autoviz::ui::theme::UiThemeManager::instance();
    Q_UNUSED(mode)
    theme.setMode(autoviz::ui::theme::ThemeMode::Light);
    const auto palette = theme.effectivePalette();
    qApp->setStyleSheet(loadThemeStyleSheet(autoviz::ui::theme::ThemeMode::Light));

    if (m_visualizationView != nullptr) {
        m_visualizationView->applyTheme(palette);
    }
    if (m_controlPanel != nullptr) {
        m_controlPanel->setStyleSheet(autoviz::ui::charts::style::panelStyleSheet());
        m_controlPanel->update();
    }
    if (m_bottomStatusPanel != nullptr) {
        m_bottomStatusPanel->update();
    }
    if (m_mainViewDisplayConfigDialog != nullptr) {
        m_mainViewDisplayConfigDialog->update();
    }

}

QString MainWindow::loadThemeStyleSheet(autoviz::ui::theme::ThemeMode mode) const
{
    Q_UNUSED(mode)
    const QString fileName = QStringLiteral("light.qss");
    const QStringList candidates = {
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("../configs/themes/%1").arg(fileName)),
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("configs/themes/%1").arg(fileName)),
        QDir::current().filePath(QStringLiteral("configs/themes/%1").arg(fileName)),
    };

    for (const auto& path : candidates) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            continue;
        }
        QTextStream stream(&file);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
        stream.setCodec("UTF-8");
#endif
        return stream.readAll();
    }
    return autoviz::ui::theme::UiThemeManager::instance().styleSheet();
}

void MainWindow::setRequestedMainViewMode(autoviz::render::MainViewMode mode)
{
    m_requestedMainViewMode = mode;
    m_pendingAutoMainViewModeSinceMs = 0;

    if (m_autoMainViewModeAction != nullptr) {
        m_autoMainViewModeAction->setChecked(mode == autoviz::render::MainViewMode::Auto);
    }
    if (m_topDownMainViewModeAction != nullptr) {
        m_topDownMainViewModeAction->setChecked(mode == autoviz::render::MainViewMode::TopDownXY);
    }
    if (m_verticalProfileMainViewModeAction != nullptr) {
        m_verticalProfileMainViewModeAction->setChecked(mode == autoviz::render::MainViewMode::VerticalProfile);
    }

    if (mode == autoviz::render::MainViewMode::Auto) {
        const auto snapshot = m_dataManager->getSnapshot();
        autoviz::render::MainViewMode candidate;
        if (runModeHasMainViewCandidate(snapshot.runVisualizationMode, &candidate)) {
            m_effectiveMainViewMode = candidate;
            m_pendingAutoMainViewMode = candidate;
            if (m_sceneManager != nullptr) {
                m_sceneManager->setMainViewMode(m_effectiveMainViewMode);
            }
        }
        return;
    }

    m_effectiveMainViewMode = mode;
    if (m_sceneManager != nullptr) {
        m_sceneManager->setMainViewMode(m_effectiveMainViewMode);
    }
}

void MainWindow::updateMainViewMode(const autoviz::datacenter::VisualizationSnapshot& snapshot)
{
    if (m_sceneManager == nullptr) {
        return;
    }

    if (m_verticalProfileMainViewModeAction != nullptr) {
        // 手动查看 T-Z 不依赖 Server capability；无数据时 SceneManager 显示等待态。
        m_verticalProfileMainViewModeAction->setEnabled(true);
        m_verticalProfileMainViewModeAction->setToolTip(tr("手动查看垂向剖面（可在无实时数据时使用）"));
    }

    if (m_requestedMainViewMode != autoviz::render::MainViewMode::Auto) {
        // A manual selection must remain stable while snapshots refresh.  A source
        // may not have announced its capabilities yet (for example, immediately
        // after opening the client), but the user can still inspect the T-Z view.
        // Capability-based fallback applies only to automatic mode below.
        m_effectiveMainViewMode = m_requestedMainViewMode;
        m_sceneManager->setMainViewMode(m_effectiveMainViewMode);
        return;
    }

    autoviz::render::MainViewMode candidate;
    if (!runModeHasMainViewCandidate(snapshot.runVisualizationMode, &candidate)) {
        m_sceneManager->setMainViewMode(m_effectiveMainViewMode);
        return;
    }

    if (candidate == m_effectiveMainViewMode) {
        m_pendingAutoMainViewModeSinceMs = 0;
        m_sceneManager->setMainViewMode(m_effectiveMainViewMode);
        return;
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (m_pendingAutoMainViewModeSinceMs == 0 || m_pendingAutoMainViewMode != candidate) {
        m_pendingAutoMainViewMode = candidate;
        m_pendingAutoMainViewModeSinceMs = nowMs;
        // 垂向 Action 的首帧必须立即可见；它的曲线已经在后台从 action 起始时刻采样，
        // 再额外等待防抖只会制造可感知的启动延迟。
        if (candidate == autoviz::render::MainViewMode::VerticalProfile) {
            m_effectiveMainViewMode = candidate;
            m_pendingAutoMainViewModeSinceMs = 0;
        }
        m_sceneManager->setMainViewMode(m_effectiveMainViewMode);
        return;
    }

    if (nowMs - m_pendingAutoMainViewModeSinceMs >= kMainViewAutoSwitchDebounceMs) {
        m_effectiveMainViewMode = candidate;
        m_pendingAutoMainViewModeSinceMs = 0;
    }
    m_sceneManager->setMainViewMode(m_effectiveMainViewMode);
}

void MainWindow::refreshVisualization()
{
    const auto snapshot = m_dataManager->getSnapshot();
    updateMainViewMode(snapshot);
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const bool isBagPlayback = snapshot.runtimeStatus.inputSource
                               == autoviz::datacenter::VisualizationInputSource::Ros2Bag;
    // 本地高速回放时限制昂贵的 QGraphicsScene 全量重建为 10 Hz；状态和控制数据
    // 仍按主 UI 的 20 Hz 刷新。
    if (!isBagPlayback || nowMs - m_lastPlaybackSceneRefreshMs >= 100) {
        m_sceneManager->updateScene(snapshot);
        if (isBagPlayback) m_lastPlaybackSceneRefreshMs = nowMs;
    }
    m_controlPanel->updateSnapshot(snapshot);
    m_bottomStatusPanel->updateSnapshot(snapshot);
    updateMainViewOverlay(snapshot);
    updateMainViewDisplayDialog(snapshot);
    if (snapshot.runtimeStatus.inputSource == autoviz::datacenter::VisualizationInputSource::Remote) {
        const QString channelSummary = compactTopicStatusSummary(snapshot);
        statusBar()->showMessage(m_serverConnected
                                     ? QStringLiteral("%1；%2").arg(m_connectionStatus, channelSummary)
                                     : m_connectionStatus);
        statusBar()->setToolTip(QStringLiteral("%1\n%2")
                                    .arg(m_connectionStatus, topicStatusSummary(snapshot)));
    }
    else if (snapshot.runtimeStatus.inputSource == autoviz::datacenter::VisualizationInputSource::Ros2Bag) {
        statusBar()->showMessage(QStringLiteral("本地回放：%1；%2").arg(m_playbackBagName, m_playbackStateText));
        statusBar()->setToolTip(statusBar()->currentMessage());
    }
}

void MainWindow::initializeLocalPlaybackSource()
{
    m_playbackSource = new autoviz::playback::LocalRosbagPlaybackSource(m_dataManager, this);
    connect(m_playbackSource, &autoviz::playback::LocalRosbagPlaybackSource::bagLoaded,
            this, [this](const autoviz::playback::RosbagInfo& info) { m_playbackBagName = info.name; });
    connect(m_playbackSource, &autoviz::playback::LocalRosbagPlaybackSource::playbackStateChanged,
            this, [this](autoviz::playback::PlaybackState state, const QString& text) {
                m_playbackStateText = text;
                m_visualizationView->setPlaybackState(state);
                if (state == autoviz::playback::PlaybackState::Stopped) {
                    m_controlPanel->clearHistory();
                }
            });
    connect(m_playbackSource, &autoviz::playback::LocalRosbagPlaybackSource::playbackRateChanged,
            m_visualizationView, &VisualizationView::setPlaybackRate);
    connect(m_playbackSource, &autoviz::playback::LocalRosbagPlaybackSource::positionChanged,
            this, [this](qint64 positionNs, qint64 durationNs) {
                m_visualizationView->setPlaybackPosition(positionNs, durationNs);
                if (positionNs < m_lastPlaybackPositionNs) {
                    m_controlPanel->clearHistory();
                    m_lastPlaybackSceneRefreshMs = 0;
                }
                m_lastPlaybackPositionNs = positionNs;
            });
    connect(m_visualizationView, &VisualizationView::playbackRateChanged,
            m_playbackSource, &autoviz::playback::LocalRosbagPlaybackSource::setPlaybackRate);
    connect(m_visualizationView, &VisualizationView::playbackPauseRequested, this, [this](bool pause) {
        if (pause) m_playbackSource->pause();
        else m_playbackSource->play();
    });
    connect(m_visualizationView, &VisualizationView::playbackSkipRequested, this, [this](int seconds) {
        resetPlaybackView();
        m_playbackSource->skipSeconds(seconds);
    });
    connect(m_visualizationView, &VisualizationView::playbackSeekRequested, this, [this](qint64 positionNs) {
        resetPlaybackView();
        m_playbackSource->seek(positionNs);
    });
    connect(m_visualizationView, &VisualizationView::playbackRestartRequested, this, [this] {
        resetPlaybackView();
        m_playbackSource->restart();
    });
}

void MainWindow::resetPlaybackView()
{
    m_controlPanel->clearHistory();
    // 跳转或重播时断开旧轨迹与曲线，自动视图重新根据目标位置的运行模式切换。
    m_lastPlaybackPositionNs = 0;
    m_lastPlaybackSceneRefreshMs = 0;
    m_pendingAutoMainViewModeSinceMs = 0;
    if (m_sceneManager != nullptr) {
        m_sceneManager->resetPlaybackSession();
        if (m_requestedMainViewMode == autoviz::render::MainViewMode::Auto) {
            m_effectiveMainViewMode = autoviz::render::MainViewMode::TopDownXY;
            m_pendingAutoMainViewMode = m_effectiveMainViewMode;
            m_sceneManager->setMainViewMode(m_effectiveMainViewMode);
        }
    }
}

void MainWindow::openRosbagPlaybackDialog()
{
    if (m_playbackDialog == nullptr) {
        m_playbackDialog = new autoviz::ui::playback::RosbagPlaybackDialog(m_playbackSource, this);
        m_visualizationView->setStagePanel(m_playbackDialog->stagePanel());
        connect(m_playbackDialog,&autoviz::ui::playback::RosbagPlaybackDialog::stagePanelChanged,
                this,[this]{m_visualizationView->setStagePanel(m_playbackDialog->stagePanel());});
        const auto activatePlayback = [this]() {
            m_dataManager->activateInputSource(autoviz::datacenter::VisualizationInputSource::Ros2Bag);
            if (m_remoteSource != nullptr) m_remoteSource->disconnectFromServer();
            m_dataManager->resetVisualizationData(autoviz::datacenter::VisualizationInputSource::Ros2Bag);
            resetPlaybackView();
        };
        connect(m_playbackDialog, &autoviz::ui::playback::RosbagPlaybackDialog::playbackLoading,
                this, activatePlayback);
        connect(m_playbackDialog, &autoviz::ui::playback::RosbagPlaybackDialog::playbackStarting,
                this, activatePlayback);
    }
    m_playbackDialog->show();m_playbackDialog->raise();m_playbackDialog->activateWindow();
}

void MainWindow::initializeRemoteDataSource()
{
    m_dataManager->activateInputSource(
        autoviz::datacenter::VisualizationInputSource::Remote);
    m_dataManager->resetVisualizationData(
        autoviz::datacenter::VisualizationInputSource::Remote);
    m_remoteSource = new autoviz::network::RemoteVisualizationSource(m_dataManager, this);
    connect(m_remoteSource,
            &autoviz::network::RemoteVisualizationSource::connectionStateChanged,
            this,
            [this](const QString& text, bool connected) {
                m_connectionStatus = text;
                m_serverConnected = connected;
                m_disconnectServerAction->setEnabled(connected);
                statusBar()->showMessage(text);
                Logger::instance().info(text);
            });

    QSettings settings(QStringLiteral("AutoViz"), QStringLiteral("AutoViz"));
    const QString host = settings.value(QStringLiteral("server/host"),
                                        QStringLiteral("127.0.0.1")).toString();
    const quint16 port = static_cast<quint16>(
        settings.value(QStringLiteral("server/port"), 39090).toUInt());
    const bool autoConnect = settings.value(QStringLiteral("server/auto_connect"), true).toBool();
    if (autoConnect) {
        m_remoteSource->connectToServer(host, port, true);
    } else {
        m_connectionStatus = tr("未连接 Server（%1:%2）").arg(host).arg(port);
        statusBar()->showMessage(m_connectionStatus);
    }
}

void MainWindow::openConnectionDialog()
{
    QSettings settings(QStringLiteral("AutoViz"), QStringLiteral("AutoViz"));
    if (m_connectionDialog == nullptr) {
        m_connectionDialog = new autoviz::ui::ConnectionDialog(this);
    }
    m_connectionDialog->setConnection(
        settings.value(QStringLiteral("server/host"), QStringLiteral("127.0.0.1")).toString(),
        static_cast<quint16>(settings.value(QStringLiteral("server/port"), 39090).toUInt()),
        settings.value(QStringLiteral("server/auto_connect"), true).toBool());
    if (m_connectionDialog->exec() != QDialog::Accepted) {
        return;
    }
    settings.setValue(QStringLiteral("server/host"), m_connectionDialog->host());
    settings.setValue(QStringLiteral("server/port"), m_connectionDialog->port());
    settings.setValue(QStringLiteral("server/auto_connect"), m_connectionDialog->autoConnect());
    if (m_playbackDialog) m_playbackDialog->leavePlayback();
    if (m_playbackSource) m_playbackSource->cancelLoad();
    m_dataManager->activateInputSource(
        autoviz::datacenter::VisualizationInputSource::Remote);
    m_dataManager->resetVisualizationData(
        autoviz::datacenter::VisualizationInputSource::Remote);
    // 连接切换属于会话级别变化：与回放起点切换相同，需要一并清空 SceneManager
    // 内残留的垂向段/上一次运行模式记忆以及 ControlPanel 历史曲线，否则新连接
    // 的首个垂向请求会因为跳变检测失效或旧 startTimestampMs 残留而卡在 t=0。
    m_controlPanel->clearHistory();
    m_pendingAutoMainViewModeSinceMs = 0;
    if (m_sceneManager != nullptr) {
        m_sceneManager->resetPlaybackSession();
        if (m_requestedMainViewMode == autoviz::render::MainViewMode::Auto) {
            m_effectiveMainViewMode = autoviz::render::MainViewMode::TopDownXY;
            m_pendingAutoMainViewMode = m_effectiveMainViewMode;
            m_sceneManager->setMainViewMode(m_effectiveMainViewMode);
        }
    }
    m_remoteSource->connectToServer(m_connectionDialog->host(),
                                    m_connectionDialog->port(),
                                    m_connectionDialog->autoConnect());
}

void MainWindow::openConfigurationDirectory()
{
    const QString deployedDirectory =
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("configs"));
    const QString directory = QDir(deployedDirectory).exists()
                                  ? deployedDirectory
                                  : QDir::current().filePath(QStringLiteral("configs"));
    if (!QDir(directory).exists()) {
        statusBar()->showMessage(tr("未找到 Client 配置目录"), 3000);
        return;
    }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(directory))) {
        statusBar()->showMessage(tr("无法打开配置目录：%1").arg(directory), 3000);
    }
}

void MainWindow::openMainViewDisplayConfigDialog()
{
    if (m_mainViewDisplayConfigDialog == nullptr) {
        m_mainViewDisplayConfigDialog = new MainViewDisplayConfigDialog(this);
        connect(m_mainViewDisplayConfigDialog,
                &MainViewDisplayConfigDialog::layerVisibilityChanged,
                this,
                [this](const autoviz::render::LayerVisibility& visibility) {
                    m_sceneManager->setLayerVisibility(visibility);
                    saveMainViewDisplaySettings();
                });
        connect(m_mainViewDisplayConfigDialog,
                &MainViewDisplayConfigDialog::vehicleCenteredModeChanged,
                this,
                [this](bool enabled) {
                    m_sceneManager->setVehicleCenteredMode(enabled);
                    saveMainViewDisplaySettings();
                });
    }

    const auto snapshot = m_dataManager->getSnapshot();
    m_mainViewDisplayConfigDialog->setLayerVisibility(m_sceneManager->layerVisibility());
    m_mainViewDisplayConfigDialog->setVehicleCenteredMode(m_sceneManager->vehicleCenteredMode());
    updateMainViewDisplayDialog(snapshot);
    m_mainViewDisplayConfigDialog->show();
    m_mainViewDisplayConfigDialog->raise();
    m_mainViewDisplayConfigDialog->activateWindow();
}

void MainWindow::updateMainViewOverlay(const autoviz::datacenter::VisualizationSnapshot& snapshot)
{
    QStringList receivedChannels;
    const auto& status = snapshot.runtimeStatus;
    if (status.hasVehicleLocationData) {
        receivedChannels << QStringLiteral("location");
    }
    if (status.hasVehicleChassisData) {
        receivedChannels << QStringLiteral("chassis");
    }
    if (status.hasGlobalPathData) {
        receivedChannels << QStringLiteral("global_path");
    }
    if (status.hasLocalPathData) {
        receivedChannels << QStringLiteral("local_path");
    }
    if (status.hasReferenceLineData) {
        receivedChannels << QStringLiteral("reference_line");
    }
    if (status.hasObstacleData) {
        receivedChannels << QStringLiteral("obstacles");
    }
    if (status.hasControlCmdData) {
        receivedChannels << QStringLiteral("control_cmd");
    }

    QString overlayMessage;
    switch (status.inputSource) {
    case autoviz::datacenter::VisualizationInputSource::Ros1:
        overlayMessage = QStringLiteral("当前数据源：ROS1 实时数据");
        break;
    case autoviz::datacenter::VisualizationInputSource::Ros2:
        overlayMessage = QStringLiteral("当前数据源：ROS2 实时数据");
        break;
    case autoviz::datacenter::VisualizationInputSource::Ros2Bag:
        overlayMessage = QStringLiteral("当前数据源：ROS2 Bag 本地回放");
        if (!m_playbackBagName.isEmpty()) overlayMessage += QStringLiteral("\n数据包：%1").arg(m_playbackBagName);
        break;
    case autoviz::datacenter::VisualizationInputSource::Remote:
        overlayMessage = QStringLiteral("当前数据源：AutoViz Server");
        break;
    case autoviz::datacenter::VisualizationInputSource::Mock:
    default:
        overlayMessage = QStringLiteral("当前数据源：内部 Mock 数据");
        break;
    }

    if (status.inputSource == autoviz::datacenter::VisualizationInputSource::Mock) {
        overlayMessage += QStringLiteral("\n当前状态：Mock 数据已加载");
    } else if (status.inputSource == autoviz::datacenter::VisualizationInputSource::Ros2Bag) {
        overlayMessage += QStringLiteral("\n当前状态：%1").arg(m_playbackStateText.isEmpty() ? QStringLiteral("已就绪") : m_playbackStateText);
    } else if (receivedChannels.isEmpty()) {
        overlayMessage += QStringLiteral("\n当前状态：等待实时数据");
    } else {
        overlayMessage += QStringLiteral("\n当前状态：已接收 %1 个通道").arg(receivedChannels.size());
    }
    const auto formatGridSpacing = [](double spacingMeters) {
        return QString::number(spacingMeters, 'f', 0);
    };
    overlayMessage += QStringLiteral("\n网格：细格 %1m / 粗格 %2m（基础 1m / 5m）")
                          .arg(formatGridSpacing(m_visualizationView->minorGridSpacingMeters()),
                               formatGridSpacing(m_visualizationView->majorGridSpacingMeters()));
    overlayMessage += QStringLiteral("\n运行模式：%1").arg(autoviz::model::toDisplayString(snapshot.runVisualizationMode));
    QStringList capabilities{QStringLiteral("XY")};
    if (status.hasVerticalMotionCapability) {
        capabilities << QStringLiteral("T-Z");
    }
    if (status.hasUnderwaterSystemCapability) {
        capabilities << QStringLiteral("水下系统");
    }
    if (status.hasPlatformDiagnosticsCapability) {
        capabilities << QStringLiteral("平台诊断");
    }
    overlayMessage += QStringLiteral("\n能力：%1").arg(capabilities.join(QStringLiteral(" / ")));
    overlayMessage += QStringLiteral("\n主视图：%1（%2）")
                          .arg(autoviz::render::toDisplayString(m_effectiveMainViewMode),
                               m_requestedMainViewMode == autoviz::render::MainViewMode::Auto ? QStringLiteral("自动") : QStringLiteral("手动"));

    m_visualizationView->setOverlayMessage(overlayMessage);
    if (m_effectiveMainViewMode != autoviz::render::MainViewMode::VerticalProfile) {
        m_visualizationView->setVerticalStatusMessage(QString());
    }
}

void MainWindow::updateMainViewDisplayDialog(const autoviz::datacenter::VisualizationSnapshot& snapshot)
{
    if (m_mainViewDisplayConfigDialog == nullptr) {
        return;
    }

    MainViewDataAvailability availability;
    availability.hasVehicleData = snapshot.runtimeStatus.hasVehicleLocationData;
    availability.hasHistoryTrailData = !snapshot.historyTrail.points.isEmpty();
    availability.hasGlobalPathData = snapshot.runtimeStatus.hasGlobalPathData;
    availability.hasReferenceLineData = snapshot.runtimeStatus.hasReferenceLineData;
    availability.hasLocalPathData = snapshot.runtimeStatus.hasLocalPathData;
    availability.hasObstacleData = snapshot.runtimeStatus.hasObstacleData;

    m_mainViewDisplayConfigDialog->setLayerVisibility(m_sceneManager->layerVisibility());
    m_mainViewDisplayConfigDialog->setVehicleCenteredMode(m_sceneManager->vehicleCenteredMode());
    m_mainViewDisplayConfigDialog->setDataAvailability(availability);
}

void MainWindow::loadMainViewDisplaySettings()
{
    QSettings settings(QStringLiteral("AutoViz"), QStringLiteral("AutoViz"));
    autoviz::render::LayerVisibility visibility;
    visibility.showVehicle = settings.value(QStringLiteral("main_view/show_vehicle"), true).toBool();
    visibility.showHistoryTrail = settings.value(QStringLiteral("main_view/show_history_trail"), true).toBool();
    visibility.showGlobalPath = settings.value(QStringLiteral("main_view/show_global_path"), true).toBool();
    visibility.showReferenceLine = settings.value(QStringLiteral("main_view/show_reference_line"), true).toBool();
    visibility.showLocalPath = settings.value(QStringLiteral("main_view/show_local_path"), true).toBool();
    visibility.showObstacles = settings.value(QStringLiteral("main_view/show_obstacles"), true).toBool();
    const bool vehicleCenteredMode = settings.value(QStringLiteral("main_view/vehicle_centered_mode"), true).toBool();

    m_sceneManager->setLayerVisibility(visibility);
    m_sceneManager->setVehicleCenteredMode(vehicleCenteredMode);
}

void MainWindow::saveMainViewDisplaySettings() const
{
    QSettings settings(QStringLiteral("AutoViz"), QStringLiteral("AutoViz"));
    const auto visibility = m_sceneManager->layerVisibility();
    settings.setValue(QStringLiteral("main_view/show_vehicle"), visibility.showVehicle);
    settings.setValue(QStringLiteral("main_view/show_history_trail"), visibility.showHistoryTrail);
    settings.setValue(QStringLiteral("main_view/show_global_path"), visibility.showGlobalPath);
    settings.setValue(QStringLiteral("main_view/show_reference_line"), visibility.showReferenceLine);
    settings.setValue(QStringLiteral("main_view/show_local_path"), visibility.showLocalPath);
    settings.setValue(QStringLiteral("main_view/show_obstacles"), visibility.showObstacles);
    settings.setValue(QStringLiteral("main_view/vehicle_centered_mode"), m_sceneManager->vehicleCenteredMode());
}
