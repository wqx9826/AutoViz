#include <QApplication>
#include <QEventLoop>
#include <QGroupBox>
#include <QGraphicsPathItem>
#include <QGraphicsEllipseItem>
#include <QGraphicsScene>
#include <QLabel>
#include <QScrollArea>
#include <QScrollBar>
#include <QTableWidget>
#include <QTabWidget>
#include <QTextStream>
#include <QTimer>

#include <algorithm>
#include <limits>

#include "core/datacenter/DataManager.h"
#include "core/network/ProtocolModelConverter.h"
#include "core/render/SceneManager.h"
#include "core/playback/LocalRosbagPlaybackSource.h"
#include "ui/VisualizationView.h"
#include "ui/status/BottomStatusPanel.h"
#include "ui/theme/UiThemeManager.h"

namespace {

using autoviz::datacenter::VisualizationInputSource;
using autoviz::datacenter::VisualizationSnapshot;

bool runNetRenderingChecks(QTextStream& error)
{
    VisualizationView view;
    view.resize(900, 600);
    view.show();
    QApplication::processEvents();
    autoviz::render::SceneManager scene(&view);
    scene.initializeScene();
    auto& theme = autoviz::ui::theme::UiThemeManager::instance();
    theme.setMode(autoviz::ui::theme::ThemeMode::Light);
    view.applyTheme(theme.effectivePalette());
    const QVector<autoviz::model::Polyline2D> cases = {
        {{114, -10}, {114, 10}},
        {{110, -10}, {114, 0}, {118, -10}},
        {{114, -10}, {114, 0}, {114, 10}},
        {{110, 10}, {122, 4}, {118, -6}, {108, -14}},
    };
    int previewIndex = 0;
    for (const auto& points : cases) {
        ::autoviz::VisualizationSnapshot wire;
        auto* net = wire.mutable_final_targets()->add_target();
        net->set_target_id(3);
        net->set_final_class(2);
        net->mutable_reference_point()->set_x_m(114);
        net->mutable_reference_point()->set_y_m(0);
        net->set_radius_m(10);
        for (const auto& point : points) {
            auto* vertex = net->mutable_boundary_polyline()->add_point();
            vertex->set_x_m(point.x);
            vertex->set_y_m(point.y);
        }
        scene.updateScene(autoviz::network::ProtocolModelConverter::toModelSnapshot(wire));
        QGraphicsPathItem* line = nullptr;
        QVector<QGraphicsEllipseItem*> nodes;
        for (auto* item : view.scene()->items()) {
            if (auto* node = qgraphicsitem_cast<QGraphicsEllipseItem*>(item)) {
                if (node->flags().testFlag(QGraphicsItem::ItemIgnoresTransformations)) nodes.push_back(node);
            }
            if (auto* path = qgraphicsitem_cast<QGraphicsPathItem*>(item)) {
                if (line != nullptr) {
                    error << "unexpected extra net path\n";
                    return false;
                }
                line = path;
            }
        }
        if (line == nullptr || line->path().elementCount() != points.size()
            || line->brush().style() != Qt::NoBrush || nodes.size() != points.size()) {
            error << "net must render as one unfilled open path with no closing edge\n";
            return false;
        }
        for (int index = 0; index < points.size(); ++index) {
            const auto element = line->path().elementAt(index);
            if (element.x != points[index].x || element.y != -points[index].y
                || (index > 0 && !element.isLineTo())) {
                error << "net rendering changed XY point order or geometry\n";
                return false;
            }
            const auto node = std::find_if(nodes.cbegin(), nodes.cend(), [&](const auto* candidate) {
                return candidate->pos() == QPointF(points[index].x, -points[index].y);
            });
            if (node == nodes.cend() || (*node)->brush().color() != view.backgroundColor()
                || (*node)->zValue() <= line->zValue()) {
                error << "net vertices must have hollow markers above the line at the original coordinates\n";
                return false;
            }
            const auto originalTransform = view.transform();
            for (double zoom : {0.25, 4.0}) {
                view.setTransform(originalTransform);
                view.scale(zoom, zoom);
                const QRectF screenRect = (*node)->deviceTransform(view.viewportTransform()).mapRect((*node)->rect());
                if (std::abs(screenRect.width() - 12.0) > 1e-6 || std::abs(screenRect.height() - 12.0) > 1e-6) {
                    error << "net vertex markers changed screen size with zoom\n";
                    return false;
                }
            }
            view.setTransform(originalTransform);
        }
        const auto previewPrefix = qEnvironmentVariable("AUTOVIZ_NET_RENDER_PREVIEW");
        if (!previewPrefix.isEmpty()) {
            QApplication::processEvents();
            if (!view.grab().save(previewPrefix + QString::number(previewIndex++) + QStringLiteral(".png"))) {
                error << "could not save net rendering preview\n";
                return false;
            }
        }
        // Only the new field carries open-line semantics. Legacy field 6
        // must not silently become a closed or reinterpreted net outline.
        net->clear_boundary_polyline();
        for (const auto& point : autoviz::model::Polyline2D{{1, 2}, {3, 2}, {1, 4}}) {
            auto* legacyPoint = net->mutable_boundary()->add_point();
            legacyPoint->set_x_m(point.x);
            legacyPoint->set_y_m(point.y);
        }
        const auto legacy = autoviz::network::ProtocolModelConverter::toModelSnapshot(wire);
        if (legacy.obstacles.size() != 1
            || legacy.obstacles.front().shape != autoviz::model::ObstacleShapeType::Circle) {
            error << "legacy polygon field did not fall back to the conservative circle\n";
            return false;
        }
    }
    // Full snapshot replacement must remove the previous polyline.
    scene.updateScene(autoviz::network::ProtocolModelConverter::toModelSnapshot({}));
    for (auto* item : view.scene()->items()) {
        if (qgraphicsitem_cast<QGraphicsPathItem*>(item)
            || item->flags().testFlag(QGraphicsItem::ItemIgnoresTransformations)) {
            error << "missing final_targets retained stale net geometry\n";
            return false;
        }
    }
    return true;
}

autoviz::model::TopicStatus topicStatus(autoviz::model::VisualizationChannel channel,
                                        quint64 sequence,
                                        qint64 timestampMs)
{
    autoviz::model::TopicStatus status;
    status.channel = channel;
    status.lastUpdateMs = timestampMs;
    status.messageCount = sequence;
    status.timeoutMs = 5000;
    status.timedOut = false;
    return status;
}

VisualizationSnapshot controlSnapshot(int mode,
                                      int commandGear,
                                      int feedbackGear,
                                      quint64 sequence,
                                      bool commandEnabled = true,
                                      const QString& sessionId = {})
{
    const qint64 timestampMs = 1786936821000LL + static_cast<qint64>(sequence);
    VisualizationSnapshot snapshot;
    snapshot.runtimeStatus.inputSource = VisualizationInputSource::Ros2Bag;
    snapshot.runtimeStatus.snapshotSequence = sequence;
    snapshot.runtimeStatus.sessionId = sessionId;
    snapshot.runtimeStatus.sourceTimeMs = timestampMs;
    snapshot.runtimeStatus.hasCommonPlanningControlCapability = true;

    snapshot.controlCommandStatus.valid = true;
    snapshot.controlCommandStatus.header.receiveTimestamp = timestampMs;
    snapshot.controlCommandStatus.header.sequence = sequence;
    snapshot.controlCommandStatus.mode = mode;
    snapshot.controlCommandStatus.expectedGear = commandGear;
    snapshot.controlCommandStatus.isEnable = commandEnabled;
    snapshot.controlCommandStatus.speed = 1.0;
    snapshot.controlCommandStatus.angularVelocity = 0.1;
    snapshot.controlCommandStatus.heading = 0.3;

    snapshot.chassisRuntimeStatus.valid = true;
    snapshot.chassisRuntimeStatus.header.receiveTimestamp = timestampMs;
    snapshot.chassisRuntimeStatus.header.sequence = sequence;
    snapshot.chassisRuntimeStatus.currentSpeed = 2.0;
    snapshot.chassisRuntimeStatus.currentAngularVelocity = 0.2;
    snapshot.chassisRuntimeStatus.gearStatus = feedbackGear;
    snapshot.chassisRuntimeStatus.leftCrawlMotor.valid = true;
    snapshot.chassisRuntimeStatus.rightCrawlMotor.valid = true;
    snapshot.chassisRuntimeStatus.leftCrawlMotor.outputEnabled = true;
    snapshot.chassisRuntimeStatus.rightCrawlMotor.outputEnabled = true;

    snapshot.localizationStatus.valid = true;
    snapshot.localizationStatus.timestampMs = timestampMs;
    snapshot.localizationStatus.velocity = 0.5;
    snapshot.localizationStatus.omegaZ = 0.4;
    snapshot.localizationStatus.heading = 0.6;

    snapshot.topicStatuses = {
        topicStatus(autoviz::model::VisualizationChannel::ControlCommand, sequence, timestampMs),
        topicStatus(autoviz::model::VisualizationChannel::ChassisState, sequence, timestampMs),
    };
    return snapshot;
}

bool runInputOwnershipChecks(QTextStream& error)
{
    autoviz::datacenter::DataManager manager;
    manager.activateInputSource(VisualizationInputSource::Ros2Bag);
    if (!manager.resetVisualizationData(VisualizationInputSource::Ros2Bag)) {
        error << "failed to activate rosbag input\n";
        return false;
    }

    const auto bagSnapshot = controlSnapshot(6, 1, 1, 10);
    const auto delayedRemoteSnapshot = controlSnapshot(11, 4, 4, 99);
    if (!manager.replaceVisualizationSnapshot(bagSnapshot, VisualizationInputSource::Ros2Bag)
        || manager.replaceVisualizationSnapshot(delayedRemoteSnapshot, VisualizationInputSource::Remote)
        || manager.resetVisualizationData(VisualizationInputSource::Remote)) {
        error << "inactive remote source modified active rosbag data\n";
        return false;
    }
    auto current = manager.getSnapshot();
    if (current.runtimeStatus.inputSource != VisualizationInputSource::Ros2Bag
        || !current.controlCommandStatus.valid
        || current.controlCommandStatus.mode != 6) {
        error << "delayed remote callback overwrote rosbag mode=6\n";
        return false;
    }

    current.obstacleRejectionReason = QStringLiteral("旧会话拒绝原因");
    current.finalTargetSetRuntimeStatus.valid = true;
    current.rangeMotionRuntimeStatus.valid = true;
    current.inspectionGoalRuntimeStatus.valid = true;
    if (!manager.replaceVisualizationSnapshot(current, VisualizationInputSource::Ros2Bag)
        || !manager.resetVisualizationData(VisualizationInputSource::Ros2Bag)) {
        error << "failed to reset perception runtime state\n";
        return false;
    }
    current = manager.getSnapshot();
    if (!current.obstacleRejectionReason.isEmpty()
        || current.finalTargetSetRuntimeStatus.valid
        || current.rangeMotionRuntimeStatus.valid
        || current.inspectionGoalRuntimeStatus.valid) {
        error << "reset retained stale perception runtime state\n";
        return false;
    }

    manager.activateInputSource(VisualizationInputSource::Remote);
    if (!manager.resetVisualizationData(VisualizationInputSource::Remote)
        || !manager.replaceVisualizationSnapshot(delayedRemoteSnapshot, VisualizationInputSource::Remote)
        || manager.replaceVisualizationSnapshot(bagSnapshot, VisualizationInputSource::Ros2Bag)) {
        error << "remote activation did not reject delayed rosbag data\n";
        return false;
    }
    current = manager.getSnapshot();
    return current.runtimeStatus.inputSource == VisualizationInputSource::Remote
           && current.controlCommandStatus.valid
           && current.controlCommandStatus.mode == 11;
}

bool runControlWidgetChecks(QApplication& app, QTextStream& error)
{
    BottomStatusPanel panel;
    panel.resize(1280, 720);
    panel.show();

    auto initialSnapshot = controlSnapshot(11, 4, 4, 101);
    initialSnapshot.chassisRuntimeStatus.bms.valid = true;
    initialSnapshot.chassisRuntimeStatus.bms.alarmLevel = 3;
    initialSnapshot.chassisRuntimeStatus.bms.warningCodes = {0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0};
    initialSnapshot.chassisRuntimeStatus.bms.selfCheckStatus = 0;
    initialSnapshot.chassisRuntimeStatus.bms.soc = 58;
    initialSnapshot.chassisRuntimeStatus.highVoltageBmsSocStatus = 58;
    initialSnapshot.chassisRuntimeStatus.thrusterMotors = {
        {QStringLiteral("left_tail_thruster"), 1.1, 31, 101.0, 91.0},
        {QStringLiteral("right_tail_thruster"), 1.2, 32, 102.0, 92.0},
        {QStringLiteral("left_vertical_thruster"), 1.3, 33, 103.0, 93.0},
        {QStringLiteral("right_vertical_thruster"), 1.4, 34, 104.0, 94.0},
        {QStringLiteral("back_vertical_thruster"), 1.5, 35, 105.0, 95.0},
    };
    panel.updateSnapshot(initialSnapshot);

    auto* tabs = panel.findChild<QTabWidget*>(QStringLiteral("bottomStatusTabs"));
    auto* detailTabs = panel.findChild<QTabWidget*>(QStringLiteral("bottomStatusDetailTabs"));
    auto* modeLabel = panel.findChild<QLabel*>(QStringLiteral("overview.control.mode"));
    auto* stateLabel = panel.findChild<QLabel*>(QStringLiteral("overview.command.state"));
    auto* association = panel.findChild<QTableWidget*>(QStringLiteral("controlAssociationTable"));
    auto* timelineScrollArea = panel.findChild<QScrollArea*>(QStringLiteral("controlTimelineScrollArea"));
    if (tabs == nullptr || detailTabs == nullptr || modeLabel == nullptr
        || stateLabel == nullptr || association == nullptr || timelineScrollArea == nullptr) {
        error << "control status widgets are missing stable object names\n";
        return false;
    }
    const QStringList expectedDetailTabs = {QStringLiteral("ROS Topic"),
                                            QStringLiteral("TaskParams"),
                                            QStringLiteral("定位"),
                                            QStringLiteral("底盘"),
                                            QStringLiteral("控制"),
                                            QStringLiteral("路径"),
                                            QStringLiteral("感知信息"),
                                            QStringLiteral("Action 信息"),
                                            QStringLiteral("任务状态"),
                                            QStringLiteral("控制时序"),
                                            QStringLiteral("垂向")};
    if (detailTabs->count() != expectedDetailTabs.size()) {
        error << "detail tabs are incomplete\n";
        return false;
    }
    for (int index = 0; index < expectedDetailTabs.size(); ++index) {
        if (detailTabs->tabText(index) != expectedDetailTabs.at(index)) {
            error << "detail tab order is incorrect at " << index << '\n';
            return false;
        }
    }
    const auto hasDetailGroup = [&panel](const QString& title) {
        const auto groups = panel.findChildren<QGroupBox*>();
        return std::any_of(groups.cbegin(), groups.cend(), [&title](const auto* group) {
            return group->title() == title;
        });
    };
    for (const QString& group : {QStringLiteral("基础任务"), QStringLiteral("爬行遥控"),
                                 QStringLiteral("航行遥控"), QStringLiteral("推进器调试"),
                                 QStringLiteral("配电通路"), QStringLiteral("测距运动请求"),
                                 QStringLiteral("观察目标请求"), QStringLiteral("观察执行反馈"),
                                 QStringLiteral("最终融合目标"),
                                 QStringLiteral("航向驱动器")}) {
        if (!hasDetailGroup(group)) {
            error << "missing detail group: " << group << '\n';
            return false;
        }
    }
    detailTabs->setCurrentIndex(expectedDetailTabs.indexOf(QStringLiteral("感知信息")));
    app.processEvents();
    const auto detailGroup = [&panel](const QString& title) -> QGroupBox* {
        const auto groups = panel.findChildren<QGroupBox*>();
        const auto group = std::find_if(groups.cbegin(), groups.cend(), [&title](const auto* candidate) {
            return candidate->title() == title;
        });
        return group == groups.cend() ? nullptr : *group;
    };
    auto* responseGroup = detailGroup(QStringLiteral("观察执行反馈"));
    auto* finalTargetGroup = detailGroup(QStringLiteral("最终融合目标"));
    if (responseGroup == nullptr || finalTargetGroup == nullptr
        || responseGroup->geometry().intersects(finalTargetGroup->geometry())) {
        error << "perception response and final-target groups overlap\n";
        return false;
    }
    auto* taskParamsScrollArea = panel.findChild<QScrollArea*>(QStringLiteral("taskParamsScrollArea"));
    if (taskParamsScrollArea == nullptr) {
        error << "TaskParams scroll area is missing\n";
        return false;
    }
    const auto taskParamsGroup = [taskParamsScrollArea](const QString& title) {
        const auto groups = taskParamsScrollArea->findChildren<QGroupBox*>();
        const auto group = std::find_if(groups.cbegin(), groups.cend(), [&title](const auto* candidate) {
            return candidate->title() == title;
        });
        return group == groups.cend() ? nullptr : *group;
    };
    auto* basicTaskGroup = taskParamsGroup(QStringLiteral("基础任务"));
    auto* crawlRemoteGroup = taskParamsGroup(QStringLiteral("爬行遥控"));
    auto* sailingRemoteGroup = taskParamsGroup(QStringLiteral("航行遥控"));
    if (basicTaskGroup == nullptr || crawlRemoteGroup == nullptr || sailingRemoteGroup == nullptr
        || crawlRemoteGroup->height() >= basicTaskGroup->height()
        || sailingRemoteGroup->y() >= basicTaskGroup->geometry().bottom()) {
        error << "TaskParams compact remote-control layout is invalid\n";
        return false;
    }
    if (hasDetailGroup(QStringLiteral("航向控制器诊断"))) {
        error << "removed heading-controller diagnostics group is still visible\n";
        return false;
    }
    const auto detailLabel = [&panel](const QString& key) {
        return panel.findChild<QLabel*>(QStringLiteral("detail.%1").arg(key));
    };
    const QStringList thrusterDetailKeys = {QStringLiteral("chassis.left_tail_motor"),
                                            QStringLiteral("chassis.right_tail_motor"),
                                            QStringLiteral("chassis.left_vertical_motor"),
                                            QStringLiteral("chassis.right_vertical_motor"),
                                            QStringLiteral("chassis.back_vertical_motor")};
    const QStringList expectedThrusterTexts = {QStringLiteral("1.100 A / 31 °C / 101.000 / 91.000"),
                                               QStringLiteral("1.200 A / 32 °C / 102.000 / 92.000"),
                                               QStringLiteral("1.300 A / 33 °C / 103.000 / 93.000"),
                                               QStringLiteral("1.400 A / 34 °C / 104.000 / 94.000"),
                                               QStringLiteral("1.500 A / 35 °C / 105.000 / 95.000")};
    for (int index = 0; index < thrusterDetailKeys.size(); ++index) {
        const auto* label = detailLabel(thrusterDetailKeys.at(index));
        if (label == nullptr || label->text() != expectedThrusterTexts.at(index)) {
            error << "propulsion row text is incorrect: " << thrusterDetailKeys.at(index) << '\n';
            return false;
        }
    }
    auto legacyThrusterSnapshot = initialSnapshot;
    legacyThrusterSnapshot.chassisRuntimeStatus.thrusterMotors.remove(2, 3);
    panel.updateSnapshot(legacyThrusterSnapshot);
    for (int index = 2; index < thrusterDetailKeys.size(); ++index) {
        const auto* label = detailLabel(thrusterDetailKeys.at(index));
        if (label == nullptr || label->text() != QStringLiteral("--")) {
            error << "legacy propulsion row did not display --: " << thrusterDetailKeys.at(index) << '\n';
            return false;
        }
    }
    panel.updateSnapshot(initialSnapshot);
    auto* crawlSpeedLabel = panel.findChild<QLabel*>(QStringLiteral("overview.control.crawl_speed"));
    auto* sailingSpeedLabel = panel.findChild<QLabel*>(QStringLiteral("overview.control.sailing_speed"));
    auto* crawlAngularLabel = panel.findChild<QLabel*>(QStringLiteral("overview.control.crawl_angular"));
    auto* omegaZLabel = panel.findChild<QLabel*>(QStringLiteral("overview.control.omega_z"));
    auto* commandSpeedLabel = panel.findChild<QLabel*>(QStringLiteral("overview.command.speed"));
    auto* commandAngularLabel = panel.findChild<QLabel*>(QStringLiteral("overview.command.angular"));
    auto* bmsLabel = panel.findChild<QLabel*>(QStringLiteral("overview.hardware.bms"));
    auto* obstacleStateLabel = panel.findChild<QLabel*>(QStringLiteral("overview.obstacle.state"));
    auto* obstacleRejectionLabel = panel.findChild<QLabel*>(QStringLiteral("overview.obstacle.rejection"));
    if (modeLabel->text() != QStringLiteral("爬行中心转向")
        || !stateLabel->text().startsWith(QStringLiteral("爬行中心转向"))
        || crawlSpeedLabel == nullptr || sailingSpeedLabel == nullptr
        || crawlAngularLabel == nullptr || omegaZLabel == nullptr
        || commandSpeedLabel == nullptr || commandAngularLabel == nullptr
        || bmsLabel == nullptr || obstacleStateLabel == nullptr || obstacleRejectionLabel == nullptr
        || crawlSpeedLabel->text() != QStringLiteral("2.00")
        || sailingSpeedLabel->text() != QStringLiteral("0.50")
        || commandSpeedLabel->text() != QStringLiteral("1.00 / 0.50")
        || bmsLabel->text() != QStringLiteral("自检 正常 / 告警等级 3 / 告警项 1 / SOC 58%")) {
        error << "initial mode=11 overview text is incorrect\n";
        return false;
    }
    if (!bmsLabel->wordWrap()) {
        error << "BMS overview does not wrap long status text\n";
        return false;
    }

    auto rejectedObstacleSnapshot = initialSnapshot;
    rejectedObstacleSnapshot.obstacleRejectionReason =
        QStringLiteral("目标集已拒绝：目标 ID 42 的平面中心 X/Y 不是有限数值。");
    panel.updateSnapshot(rejectedObstacleSnapshot);
    if (obstacleStateLabel->text() != QStringLiteral("已拒绝")
        || obstacleRejectionLabel->text()
               != QStringLiteral("目标集已拒绝：目标 ID 42 的平面中心 X/Y 不是有限数值。")
        || !obstacleRejectionLabel->wordWrap()) {
        error << "rejected obstacle frame reason is not visible in the UI\n";
        return false;
    }
    panel.updateSnapshot(initialSnapshot);
    if (obstacleRejectionLabel->text() != QStringLiteral("--")) {
        error << "obstacle rejection reason was not cleared by a later valid frame\n";
        return false;
    }

    auto missingBmsSnapshot = initialSnapshot;
    missingBmsSnapshot.chassisRuntimeStatus.bms.valid = false;
    panel.updateSnapshot(missingBmsSnapshot);
    if (bmsLabel->text() != QStringLiteral("自检 正常 / 告警等级 无此版本数据 / 告警项 无此版本数据 / SOC 58%")) {
        error << "missing BMS data was displayed as zero alarm values\n";
        return false;
    }
    panel.updateSnapshot(initialSnapshot);

    auto healthyBmsSnapshot = initialSnapshot;
    healthyBmsSnapshot.chassisRuntimeStatus.bms.alarmLevel = 0;
    healthyBmsSnapshot.chassisRuntimeStatus.bms.warningCodes.fill(0);
    panel.updateSnapshot(healthyBmsSnapshot);
    if (bmsLabel->text() != QStringLiteral("自检 正常 / 告警等级 0 / 告警项 0 / SOC 58%")
        || bmsLabel->property("statusLevel").toString() != QStringLiteral("status-normal")) {
        error << "healthy BMS overview is not styled as normal\n";
        return false;
    }
    panel.updateSnapshot(initialSnapshot);
    if (bmsLabel->property("statusLevel").toString() != QStringLiteral("status-warn")) {
        error << "BMS warning overview is not styled as warning\n";
        return false;
    }

    auto detailSnapshot = initialSnapshot;
    detailSnapshot.runtimeStatus.inputSource = VisualizationInputSource::Remote;
    detailSnapshot.taskRuntimeStatus.valid = true;
    detailSnapshot.taskRuntimeStatus.timestampMs = 1786936821100LL;
    detailSnapshot.taskRuntimeStatus.hasTaskType = true;
    detailSnapshot.taskRuntimeStatus.taskType = 2;
    detailSnapshot.taskRuntimeStatus.hasTaskId = true;
    detailSnapshot.taskRuntimeStatus.taskId = 9;
    // Simulate an old Server that has TaskState but lacks task_enable.
    detailSnapshot.taskRuntimeStatus.hasTaskEnable = false;
    detailSnapshot.rangeMotionRuntimeStatus.valid = true;
    detailSnapshot.rangeMotionRuntimeStatus.timestampMs = 1786936821101LL;
    detailSnapshot.rangeMotionRuntimeStatus.hasTaskId = true;
    detailSnapshot.rangeMotionRuntimeStatus.taskId = 8;
    detailSnapshot.rangeMotionRuntimeStatus.hasCommandSequence = true;
    detailSnapshot.rangeMotionRuntimeStatus.commandSequence = 17;
    detailSnapshot.rangeMotionRuntimeStatus.hasMotion = true;
    detailSnapshot.rangeMotionRuntimeStatus.motion = 2;
    detailSnapshot.rangeMotionRuntimeStatus.hasSpeedLimit = true;
    detailSnapshot.rangeMotionRuntimeStatus.speedLimitMps = 0.35;
    detailSnapshot.rangeMotionRuntimeStatus.hasReason = true;
    detailSnapshot.rangeMotionRuntimeStatus.reason = QStringLiteral("声呐限速");
    detailSnapshot.inspectionGoalRuntimeStatus.valid = true;
    detailSnapshot.inspectionGoalRuntimeStatus.timestampMs = 1786936821102LL;
    detailSnapshot.inspectionGoalRuntimeStatus.hasTaskId = true;
    detailSnapshot.inspectionGoalRuntimeStatus.taskId = 9;
    detailSnapshot.inspectionGoalRuntimeStatus.hasGoalId = true;
    detailSnapshot.inspectionGoalRuntimeStatus.goalId = 18;
    detailSnapshot.inspectionGoalRuntimeStatus.hasTargetId = true;
    detailSnapshot.inspectionGoalRuntimeStatus.targetId = 42;
    detailSnapshot.inspectionGoalRuntimeStatus.hasTargetPosition = true;
    detailSnapshot.inspectionGoalRuntimeStatus.targetPosition = {1.0, 2.0, -3.0};
    detailSnapshot.inspectionGoalRuntimeStatus.hasObservationPosition = true;
    detailSnapshot.inspectionGoalRuntimeStatus.observationPosition = {4.0, 5.0, -1.0};
    detailSnapshot.inspectionGoalRuntimeStatus.hasHeading = true;
    detailSnapshot.inspectionGoalRuntimeStatus.headingRad = 1.0;
    detailSnapshot.inspectionGoalRuntimeStatus.hasHoldOnArrival = true;
    detailSnapshot.inspectionGoalRuntimeStatus.holdOnArrival = true;
    detailSnapshot.inspectionGoalRuntimeStatus.hasMode = true;
    detailSnapshot.inspectionGoalRuntimeStatus.mode = 1;
    detailSnapshot.inspectionGoalRuntimeStatus.hasSpeedLimit = true;
    detailSnapshot.inspectionGoalRuntimeStatus.speedLimitMps = 0.4;
    detailSnapshot.finalTargetSetRuntimeStatus.valid = true;
    detailSnapshot.finalTargetSetRuntimeStatus.timestampMs = 1786936821103LL;
    detailSnapshot.finalTargetSetRuntimeStatus.hasTaskId = true;
    detailSnapshot.finalTargetSetRuntimeStatus.taskId = 9;
    detailSnapshot.finalTargetSetRuntimeStatus.hasMineNumber = true;
    detailSnapshot.finalTargetSetRuntimeStatus.mineNumber = 1;
    detailSnapshot.finalTargetSetRuntimeStatus.targetCount = 1;
    detailSnapshot.finalTargetSetRuntimeStatus.rejectionReason = QStringLiteral("目标集已拒绝：测试原因");
    detailSnapshot.obstacleRejectionReason = detailSnapshot.finalTargetSetRuntimeStatus.rejectionReason;
    autoviz::model::Obstacle target;
    target.id = 42;
    target.classLabel = QStringLiteral("障碍物");
    target.position.position = {1.0, 2.0};
    target.isFinalTarget = true;
    target.conservativeRadius = 3.0;
    target.finalTargetBoundaryState = autoviz::model::FinalTargetBoundaryState::InvalidFallbackCircle;
    target.finalTargetBoundaryNote = QStringLiteral("渔网边界无效，已回退保守圆");
    detailSnapshot.obstacles = {target};
    detailSnapshot.topicStatuses += {
        topicStatus(autoviz::model::VisualizationChannel::TaskState, 2, 1786936821100LL),
        topicStatus(autoviz::model::VisualizationChannel::RangeMotionDirective, 3, 1786936821101LL),
        topicStatus(autoviz::model::VisualizationChannel::InspectionGoal, 4, 1786936821102LL),
        topicStatus(autoviz::model::VisualizationChannel::Obstacles, 5, 1786936821103LL)};
    panel.updateSnapshot(detailSnapshot);
    auto* missingTaskEnable = detailLabel(QStringLiteral("taskparams.enable"));
    auto* rangeTaskId = detailLabel(QStringLiteral("perception.range.task_id"));
    auto* inspectionIds = detailLabel(QStringLiteral("perception.inspection.ids"));
    auto* finalRejection = detailLabel(QStringLiteral("perception.final.rejection"));
    auto* targetTable = panel.findChild<QTableWidget*>(QStringLiteral("finalTargetTable"));
    if (missingTaskEnable == nullptr || rangeTaskId == nullptr || inspectionIds == nullptr
        || finalRejection == nullptr || targetTable == nullptr
        || missingTaskEnable->text() != QStringLiteral("该 Server 无此信息")
        || rangeTaskId->text() != QStringLiteral("8")
        || inspectionIds->text() != QStringLiteral("9 / 18 / 42")
        || finalRejection->text() != QStringLiteral("目标集已拒绝：测试原因")
        || targetTable->rowCount() != 1
        || targetTable->item(0, 4) == nullptr || targetTable->item(0, 4)->text() != QStringLiteral("3.000")
        || targetTable->item(0, 6) == nullptr || targetTable->item(0, 6)->text() != QStringLiteral("边界无效，回退圆")) {
        error << "TaskParams/perception detail fields did not render correctly: task='"
              << (missingTaskEnable == nullptr ? QStringLiteral("<null>") : missingTaskEnable->text())
              << "', range='" << (rangeTaskId == nullptr ? QStringLiteral("<null>") : rangeTaskId->text())
              << "', inspection='" << (inspectionIds == nullptr ? QStringLiteral("<null>") : inspectionIds->text())
              << "', rejection='" << (finalRejection == nullptr ? QStringLiteral("<null>") : finalRejection->text())
              << "', rows=" << (targetTable == nullptr ? -1 : targetTable->rowCount())
              << ", radius='" << (targetTable == nullptr || targetTable->item(0, 4) == nullptr
                                         ? QStringLiteral("<null>") : targetTable->item(0, 4)->text())
              << "'\n";
        return false;
    }

    panel.updateSnapshot(initialSnapshot);

    tabs->setCurrentIndex(1);
    detailTabs->setCurrentIndex(detailTabs->count() - 1);
    const auto coalescedSnapshot = controlSnapshot(6, 1, 1, 103);
    panel.updateSnapshot(coalescedSnapshot);
    app.processEvents();

    if (modeLabel->text() != QStringLiteral("自主爬行")
        || stateLabel->text() != QStringLiteral("自主爬行 / 已使能")) {
        error << "coalesced 11->0->6 snapshot did not use the current command snapshot\n";
        return false;
    }

    if (association->item(1, 1) == nullptr
        || !association->item(1, 1)->text().startsWith(QStringLiteral("自主爬行"))
        || association->item(1, 3) == nullptr
        || association->item(1, 3)->text() != QStringLiteral("103")) {
        error << "control association row did not reach mode=6 sequence=103\n";
        return false;
    }

    panel.resize(1280, 360);
    app.processEvents();
    if (timelineScrollArea->verticalScrollBar()->maximum() <= 0) {
        error << "control timeline page cannot scroll at constrained height\n";
        return false;
    }
    timelineScrollArea->verticalScrollBar()->setValue(
        timelineScrollArea->verticalScrollBar()->maximum());
    app.processEvents();
    if (timelineScrollArea->verticalScrollBar()->value()
        != timelineScrollArea->verticalScrollBar()->maximum()) {
        error << "control timeline page cannot reach its lower content\n";
        return false;
    }

    tabs->setCurrentIndex(0);
    app.processEvents();
    if (modeLabel->text() != QStringLiteral("自主爬行")
        || stateLabel->text() != QStringLiteral("自主爬行 / 已使能")) {
        error << "overview retained mode=11 after hidden 11->0->6 updates\n";
        return false;
    }

    panel.updateSnapshot(controlSnapshot(6, 1, 1, 1, true,
                                         QStringLiteral("local:new-session")));
    if (modeLabel->text() != QStringLiteral("自主爬行")
        || stateLabel->text() != QStringLiteral("自主爬行 / 已使能")) {
        error << "new session replayed historical transitions in overview\n";
        return false;
    }
    return true;
}

bool runRealBagWidgetChecks(QApplication& app, const QString& bagPath, QTextStream& error)
{
    autoviz::datacenter::DataManager manager;
    manager.activateInputSource(VisualizationInputSource::Ros2Bag);
    autoviz::playback::LocalRosbagPlaybackSource source(&manager);
    BottomStatusPanel panel;
    panel.resize(1280, 720);
    panel.show();

    const auto detailLabel = [&panel](const QString& key) {
        return panel.findChild<QLabel*>(QStringLiteral("detail.%1").arg(key));
    };
    auto* taskIdLabel = detailLabel(QStringLiteral("taskparams.id"));
    auto* taskEnableLabel = detailLabel(QStringLiteral("taskparams.enable"));
    auto* actionEnableLabel = detailLabel(QStringLiteral("taskparams.action_enable"));
    auto* powerChannelsLabel = detailLabel(QStringLiteral("taskparams.power_channels"));
    if (taskIdLabel == nullptr || taskEnableLabel == nullptr || actionEnableLabel == nullptr
        || powerChannelsLabel == nullptr) {
        error << "real-bag TaskParams detail labels are missing\n";
        return false;
    }

    QEventLoop loop;
    QTimer timeout;
    QTimer refresh;
    timeout.setSingleShot(true);
    timeout.setInterval(120000);
    refresh.setInterval(20);
    bool failed = false;
    bool playing = false;
    bool sawTaskParams = false;

    QObject::connect(&timeout, &QTimer::timeout, &loop, [&] {
        error << "real-bag UI test timed out\n";
        failed = true;
        loop.quit();
    });
    QObject::connect(&source,
                     &autoviz::playback::LocalRosbagPlaybackSource::errorOccurred,
                     &loop,
                     [&](const QString& message) {
                         error << "real-bag playback failed: " << message << '\n';
                         failed = true;
                         loop.quit();
                     });
    QObject::connect(&source,
                     &autoviz::playback::LocalRosbagPlaybackSource::bagLoaded,
                     &loop,
                     [&](const autoviz::playback::RosbagInfo&) {
                         source.setPlaybackRate(8.0);
                         source.play();
                         playing = true;
                     });
    QObject::connect(&source,
                     &autoviz::playback::LocalRosbagPlaybackSource::positionChanged,
                     &loop,
                     [&](qint64, qint64) {});
    QObject::connect(&refresh, &QTimer::timeout, &loop, [&] {
        panel.updateSnapshot(manager.getSnapshot());
        app.processEvents();
        const auto task = manager.getSnapshot().taskRuntimeStatus;
        if (playing && task.valid && task.hasTaskId && task.hasTaskEnable
            && task.hasActionEnabled && task.hasRemoteControl && !task.powerSupplyCommands.isEmpty()
            && taskIdLabel->text() != QStringLiteral("--")
            && taskEnableLabel->text() != QStringLiteral("--")
            && actionEnableLabel->text() != QStringLiteral("--")
            && powerChannelsLabel->text() != QStringLiteral("--")) {
            sawTaskParams = true;
            source.pause();
            loop.quit();
        }
    });

    timeout.start();
    refresh.start();
    source.loadAndValidate(bagPath);
    loop.exec();
    refresh.stop();
    timeout.stop();

    if (failed || !sawTaskParams) {
        error << "real bag did not visibly render complete TaskParams; task=" << sawTaskParams
              << ", id='" << taskIdLabel->text() << "', enable='"
              << taskEnableLabel->text() << "', action='" << actionEnableLabel->text()
              << "', power='" << powerChannelsLabel->text() << "'\n";
        return false;
    }
    return true;
}

}  // namespace

int main(int argc, char** argv)
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
    }
    QApplication app(argc, argv);
    QTextStream error(stderr);
    if (!runNetRenderingChecks(error) || !runInputOwnershipChecks(error) || !runControlWidgetChecks(app, error)) {
        return 1;
    }
    if (app.arguments().size() > 1
        && !runRealBagWidgetChecks(app, app.arguments().at(1), error)) {
        return 1;
    }
    QTextStream(stdout) << "open-net rendering, snapshot clearing, control source split, current-snapshot status, bag UI, and input ownership tests: OK\n";
    return 0;
}
