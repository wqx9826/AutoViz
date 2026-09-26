#include "core/network/ProtocolModelConverter.h"

#include <algorithm>
#include <cmath>

#include <QDateTime>
#include <QRegularExpression>

namespace autoviz::network {

namespace wire = ::autoviz;
namespace model = autoviz::model;
namespace datacenter = autoviz::datacenter;

namespace {
qint64 timestampMs(const wire::Header& header)
{
    const auto ns = header.has_source_time_ns() ? header.source_time_ns()
                                                : header.server_receive_time_ns();
    return ns > 0 ? static_cast<qint64>(ns / 1000000ULL) : 0;
}

QString obstacleRejectionDisplayText(const std::string& reason)
{
    const QString source = QString::fromStdString(reason);
    static const QRegularExpression invalidCenter(
        QStringLiteral("^obstacle set rejected: non-finite planar center \\(target_id=(\\d+)\\)$"));
    const auto match = invalidCenter.match(source);
    if (match.hasMatch()) {
        return QStringLiteral("目标集已拒绝：目标 ID %1 的平面中心 X/Y 不是有限数值。")
            .arg(match.captured(1));
    }
    return QStringLiteral("目标集已拒绝：%1").arg(source);
}

QString finalTargetRejectionDisplayText(const std::string& reason)
{
    const QString source = QString::fromStdString(reason);
    static const QRegularExpression invalidReference(
        QStringLiteral("^final target set rejected: non-finite reference point \\(target_id=(\\d+)\\)$"));
    static const QRegularExpression invalidRadius(
        QStringLiteral("^final target set rejected: invalid radius \\(target_id=(\\d+)\\)$"));
    const auto referenceMatch = invalidReference.match(source);
    if (referenceMatch.hasMatch()) {
        return QStringLiteral("目标集已拒绝：目标 ID %1 的参考点 X/Y 不是有限数值。")
            .arg(referenceMatch.captured(1));
    }
    const auto radiusMatch = invalidRadius.match(source);
    if (radiusMatch.hasMatch()) {
        return QStringLiteral("目标集已拒绝：目标 ID %1 的保守半径必须为有限正数。")
            .arg(radiusMatch.captured(1));
    }
    return QStringLiteral("目标集已拒绝：%1").arg(source);
}

model::Header convertHeader(const wire::Header& source)
{
    model::Header target;
    target.timestamp = timestampMs(source);
    target.sourceTimestamp = source.has_source_time_ns() ? static_cast<qint64>(source.source_time_ns() / 1000000ULL) : 0;
    target.receiveTimestamp = source.has_server_receive_time_ns() ? static_cast<qint64>(source.server_receive_time_ns() / 1000000ULL) : 0;
    target.sequence = source.sequence();
    target.frameId = QString::fromStdString(source.frame_id());
    return target;
}

model::VisualizationChannel convertDataKind(wire::DataKind kind)
{
    switch (kind) {
    case wire::DATA_KIND_VEHICLE_STATE:
        return model::VisualizationChannel::VehicleState;
    case wire::DATA_KIND_CHASSIS_STATE:
        return model::VisualizationChannel::ChassisState;
    case wire::DATA_KIND_CONTROL_COMMAND:
        return model::VisualizationChannel::ControlCommand;
    case wire::DATA_KIND_GLOBAL_TRAJECTORY:
        return model::VisualizationChannel::GlobalTrajectory;
    case wire::DATA_KIND_LOCAL_TRAJECTORY:
        return model::VisualizationChannel::LocalTrajectory;
    case wire::DATA_KIND_REFERENCE_LINE:
        return model::VisualizationChannel::ReferenceLine;
    case wire::DATA_KIND_OBSTACLES:
        return model::VisualizationChannel::Obstacles;
    case wire::DATA_KIND_ACTION_STATE:
        return model::VisualizationChannel::ActionState;
    case wire::DATA_KIND_TASK_STATE:
        return model::VisualizationChannel::TaskState;
    case wire::DATA_KIND_RUNTIME_STATE:
        return model::VisualizationChannel::RuntimeState;
    case wire::DATA_KIND_VEHICLE_PARAMETERS:
        return model::VisualizationChannel::VehicleParameters;
    case wire::DATA_KIND_RANGE_MOTION_DIRECTIVE:
        return model::VisualizationChannel::RangeMotionDirective;
    case wire::DATA_KIND_INSPECTION_GOAL:
        return model::VisualizationChannel::InspectionGoal;
    case wire::DATA_KIND_INSPECTION_RESPONSE:
        return model::VisualizationChannel::InspectionResponse;
    case wire::DATA_KIND_UNKNOWN:
    default:
        return model::VisualizationChannel::Unknown;
    }
}

model::WaterTankState convertWaterTankState(wire::WaterTankState state)
{
    switch (state) {
    case wire::WATER_TANK_STATE_IDLE:
        return model::WaterTankState::Idle;
    case wire::WATER_TANK_STATE_FILLING:
        return model::WaterTankState::Filling;
    case wire::WATER_TANK_STATE_DRAINING:
        return model::WaterTankState::Draining;
    case wire::WATER_TANK_STATE_MANUAL_OVERRIDE:
        return model::WaterTankState::ManualOverride;
    case wire::WATER_TANK_STATE_FAULT:
        return model::WaterTankState::Fault;
    case wire::WATER_TANK_STATE_FILL_DONE:
        return model::WaterTankState::FillDone;
    case wire::WATER_TANK_STATE_DRAIN_DONE:
        return model::WaterTankState::DrainDone;
    case wire::WATER_TANK_STATE_UNKNOWN:
    default:
        return model::WaterTankState::Unknown;
    }
}

model::VerticalControlMode convertVerticalControlMode(wire::VerticalControlMode mode)
{
    switch (mode) {
    case wire::VERTICAL_CONTROL_MODE_DEPTH_HOLD:
        return model::VerticalControlMode::DepthHold;
    case wire::VERTICAL_CONTROL_MODE_HEIGHT_HOLD:
        return model::VerticalControlMode::HeightHold;
    case wire::VERTICAL_CONTROL_MODE_LANDING:
        return model::VerticalControlMode::Landing;
    case wire::VERTICAL_CONTROL_MODE_NONE:
    default:
        return model::VerticalControlMode::None;
    }
}

int convertBuoyancyCommand(wire::BuoyancyCommand command)
{
    switch (command) {
    case wire::BUOYANCY_COMMAND_STOP:
        return 0;
    case wire::BUOYANCY_COMMAND_FILL:
        return 1;
    case wire::BUOYANCY_COMMAND_DRAIN:
        return 2;
    default:
        return -1;
    }
}

model::VehicleLocation convertVehicle(const wire::VehicleState& source)
{
    model::VehicleLocation target;
    if (source.has_header()) {
        target.header = convertHeader(source.header());
    }
    if (source.has_position()) {
        target.position.x = source.position().x_m();
        target.position.y = source.position().y_m();
    }
    target.heading = source.heading_rad();
    target.pitch = source.pitch_rad();
    target.roll = source.roll_rad();
    target.speed = source.speed_mps();
    target.yawRate = source.yaw_rate_radps();
    target.acceleration = source.longitudinal_acceleration_mps2();
    if (source.has_linear_velocity_mps()) {
        target.Velocity.x = source.linear_velocity_mps().x();
        target.Velocity.y = source.linear_velocity_mps().y();
        target.Velocity.z = source.linear_velocity_mps().z();
    }
    if (source.has_linear_acceleration_mps2()) {
        target.Acceleration.x = source.linear_acceleration_mps2().x();
        target.Acceleration.y = source.linear_acceleration_mps2().y();
        target.Acceleration.z = source.linear_acceleration_mps2().z();
    }
    target.startTimeS = source.start_time_s();
    target.gaussX = source.gauss_x_m(); target.gaussY = source.gauss_y_m(); target.gaussZ = source.gauss_z_m();
    target.originLongitude = source.origin_longitude_deg(); target.originLatitude = source.origin_latitude_deg();
    target.originX = source.origin_x_m(); target.originY = source.origin_y_m(); target.originZ = source.origin_z_m();
    target.odomHeading = source.odom_heading_rad(); target.omegaX = source.angular_velocity_x_radps(); target.omegaY = source.angular_velocity_y_radps();
    target.usblMessageWords[0] = source.usbl_message_word_1(); target.usblMessageWords[1] = source.usbl_message_word_2();
    target.usblMessageWords[2] = source.usbl_message_word_3(); target.usblMessageWords[3] = source.usbl_message_word_4();
    return target;
}

model::LocalizationStatus convertLocalization(const wire::VehicleState& source)
{
    model::LocalizationStatus target;
    target.valid = true;
    target.timestampMs = source.has_header() ? timestampMs(source.header())
                                             : QDateTime::currentMSecsSinceEpoch();
    target.gpsTime = static_cast<qint64>(source.gps_time());
    target.status = source.localization_status();
    target.error = source.localization_error();
    if (source.has_position()) {
        target.odomX = source.position().x_m();
        target.odomY = source.position().y_m();
        target.odomZ = source.position().z_m();
    }
    target.heading = source.heading_rad();
    target.pitch = source.pitch_rad();
    target.roll = source.roll_rad();
    if (source.has_linear_velocity_mps()) {
        target.velocityX = source.linear_velocity_mps().x();
        target.velocityY = source.linear_velocity_mps().y();
        target.velocityZ = source.linear_velocity_mps().z();
    }
    target.velocity = source.speed_mps();
    target.omegaZ = source.yaw_rate_radps();
    target.acc = source.longitudinal_acceleration_mps2();
    if (source.has_underwater()) {
        target.odomZ = source.underwater().odom_z_m();
        target.depth = source.underwater().depth_m();
        target.height = source.underwater().height_above_bottom_m();
        if (source.underwater().has_usbl_x_m()) {
            target.hasUsblX = true;
            target.usblX = source.underwater().usbl_x_m();
        }
        if (source.underwater().has_usbl_y_m()) {
            target.hasUsblY = true;
            target.usblY = source.underwater().usbl_y_m();
        }
        if (source.underwater().has_usbl_z_m()) {
            target.hasUsblZ = true;
            target.usblZ = source.underwater().usbl_z_m();
        }
    }
    if (source.has_longitude_deg()) {
        target.hasLongitude = true;
        target.longitude = source.longitude_deg();
    }
    if (source.has_latitude_deg()) {
        target.hasLatitude = true;
        target.latitude = source.latitude_deg();
    }
    target.startTimeS = source.start_time_s();
    target.gaussX = source.gauss_x_m(); target.gaussY = source.gauss_y_m(); target.gaussZ = source.gauss_z_m();
    target.originLongitude = source.origin_longitude_deg(); target.originLatitude = source.origin_latitude_deg();
    target.originX = source.origin_x_m(); target.originY = source.origin_y_m(); target.originZ = source.origin_z_m();
    target.odomHeading = source.odom_heading_rad(); target.omegaX = source.angular_velocity_x_radps(); target.omegaY = source.angular_velocity_y_radps();
    target.usblMessageWords[0] = source.usbl_message_word_1(); target.usblMessageWords[1] = source.usbl_message_word_2();
    target.usblMessageWords[2] = source.usbl_message_word_3(); target.usblMessageWords[3] = source.usbl_message_word_4();
    return target;
}

model::CrawlMotorRuntimeStatus convertMotor(const wire::CrawlMotorState& source)
{
    model::CrawlMotorRuntimeStatus target;
    target.valid = source.valid();
    target.speedRpm = source.speed_rpm();
    target.torqueOrQAxisCurrent = source.torque_or_q_axis_current();
    target.temperature = source.temperature_c();
    target.busVoltage = source.bus_voltage_v();
    target.controllerReady = source.controller_ready();
    target.outputEnabled = source.output_enabled();
    target.controllerUTemperature = source.controller_u_temperature_c();
    target.controllerVTemperature = source.controller_v_temperature_c();
    target.fault = source.fault();
    target.faultCode = source.motor_fault_code();
    target.commandEnable = source.command_enable();
    target.commandSpeedMode = source.command_speed_mode();
    target.commandReverse = source.command_reverse();
    target.commandSpeedRpm = source.command_speed_rpm();
    target.commandTorqueOrQAxisCurrent = source.command_torque_or_q_axis_current();
    return target;
}

model::VehicleChassisInfo convertChassisInfo(const wire::ChassisState& source)
{
    model::VehicleChassisInfo target;
    if (source.has_header()) {
        target.header = convertHeader(source.header());
    }
    target.currentSpeed = source.speed_mps();
    target.currentAngularVelocity = source.yaw_rate_radps();
    target.currentGearPosition = static_cast<uint8_t>(source.gear());
    target.throttleRatio = source.throttle_percent();
    target.brakeRatio = source.brake_percent();
    target.handBrake = source.hand_brake();
    target.energyRatio = source.energy_percent();
    return target;
}

model::ChassisRuntimeStatus convertChassisStatus(const wire::ChassisState& source)
{
    model::ChassisRuntimeStatus target;
    target.valid = true;
    if (source.has_header()) target.header = convertHeader(source.header());
    target.timestampMs = source.has_header() ? timestampMs(source.header())
                                             : QDateTime::currentMSecsSinceEpoch();
    target.currentSpeed = source.speed_mps();
    target.currentAngularVelocity = source.yaw_rate_radps();
    target.gearStatus = source.gear();
    if (source.has_underwater()) {
        const auto& underwater = source.underwater();
        target.waterTankLevelStatus = underwater.water_tank_level();
        target.waterTankLevelIsRaw = underwater.water_tank_level_is_raw();
        target.waterTankState = convertWaterTankState(underwater.water_tank_state());
        target.waterHeartbeat = underwater.water_heartbeat();
        target.emergencyAscentActive = underwater.emergency_ascent_active();
        for (const auto& thruster : underwater.thruster()) {
            if (thruster.id() == "left_tail_thruster") {
                target.leftTailActuatorStatus = thruster.fault_code();
            } else if (thruster.id() == "right_tail_thruster") {
                target.rightTailActuatorStatus = thruster.fault_code();
            } else if (thruster.id() == "left_vertical_thruster") {
                target.leftVerticalActuatorStatus = thruster.fault_code();
            } else if (thruster.id() == "right_vertical_thruster") {
                target.rightVerticalActuatorStatus = thruster.fault_code();
            } else if (thruster.id() == "back_vertical_thruster") {
                target.backVerticalActuatorStatus = thruster.fault_code();
            }
        }
    }
    if (source.has_platform()) {
        const auto& platform = source.platform();
        target.crawlHeartbeat = platform.crawl_heartbeat();
        target.dccdcStatus = platform.dcdc_enabled();
        target.smartPowerInputVoltageStatus = platform.smart_power_input_voltage_v();
        if (platform.has_left_crawl_motor()) {
            target.leftCrawlMotor = convertMotor(platform.left_crawl_motor());
            target.leftCrawlActuatorFaultCode =
                platform.left_crawl_motor().actuator_fault_code();
        }
        if (platform.has_right_crawl_motor()) {
            target.rightCrawlMotor = convertMotor(platform.right_crawl_motor());
            target.rightCrawlActuatorFaultCode =
                platform.right_crawl_motor().actuator_fault_code();
        }
        if (platform.has_battery()) {
            const auto& battery = platform.battery();
            target.highVoltageBmsStatus = battery.self_check_status() != 0;
            target.highVoltageBmsSocStatus = battery.state_of_charge_percent();
            auto& bms = target.bms;
            bms.valid = battery.valid();
            bms.selfCheckStatus = battery.self_check_status();
            bms.heartbeat = battery.heartbeat();
            bms.alarmLevel = battery.alarm_level();
            bms.currentStatus = battery.current_status();
            bms.packVoltage = battery.pack_voltage_v();
            bms.packCurrent = battery.pack_current_a();
            bms.maxCellVoltageIndex = battery.max_cell_voltage_index();
            bms.maxCellVoltage = battery.max_cell_voltage_v();
            bms.minCellVoltageIndex = battery.min_cell_voltage_index();
            bms.minCellVoltage = battery.min_cell_voltage_v();
            bms.maxTemperatureIndex = battery.max_temperature_index();
            bms.maxTemperature = battery.max_temperature_c();
            bms.minTemperatureIndex = battery.min_temperature_index();
            bms.minTemperature = battery.min_temperature_c();
            bms.soc = battery.state_of_charge_percent();
            for (const int warning : battery.warning_code()) {
                bms.warningCodes.push_back(warning);
            }
        }
        for (const auto& channel : platform.power_channel()) {
            target.powerSupplyStatuses.push_back(channel.status());
        }
    }
    const auto appendThrusterMotor = [&target](const auto& motor) {
        model::ChassisRuntimeStatus::ThrusterMotor converted;
        converted.id = QString::fromStdString(motor.id());
        converted.busCurrent = motor.bus_current_a();
        converted.controllerTemperature = motor.controller_temperature_c();
        converted.targetSpeedRpm = motor.target_speed_rpm();
        converted.actualSpeedRpm = motor.actual_speed_rpm();
        target.thrusterMotors.push_back(converted);
    };
    // Protocol 2.8 provides every propulsion motor. Older Servers and bags
    // only carry the two legacy tail-motor records, which remain the fallback.
    if (source.thruster_motor_size() > 0) {
        for (const auto& motor : source.thruster_motor()) appendThrusterMotor(motor);
    } else {
        for (const auto& motor : source.tail_thruster_motor()) appendThrusterMotor(motor);
    }
    return target;
}

model::TrajectoryPoint convertTrajectoryPoint(const wire::TrajectoryPoint& source)
{
    model::TrajectoryPoint target;
    if (source.has_path_point()) {
        const auto& path = source.path_point();
        if (path.has_position()) {
            target.position.x = path.position().x_m();
            target.position.y = path.position().y_m();
        }
        target.theta = path.heading_rad();
        target.kappa = path.curvature_per_m();
        target.dkappa = path.curvature_derivative_per_m2();
        target.s = path.accumulated_s_m();
        if (path.has_depth_m()) {
            target.depth = path.depth_m();
            target.hasDepth = true;
        }
        if (path.has_height_above_bottom_m()) {
            target.height = path.height_above_bottom_m();
            target.hasHeight = true;
        }
    }
    target.velocity = source.speed_mps();
    target.acceleration = source.acceleration_mps2();
    target.jerk = source.jerk_mps3();
    target.relativeTime = source.relative_time_s();
    target.absoluteTime = source.absolute_time_s();
    target.l = source.lateral_offset_m();
    target.dlDt = source.lateral_speed_mps();
    target.ddlDt = source.lateral_acceleration_mps2();
    if (source.has_pose()) {
        const auto& pose = source.pose(); target.hasPose = true;
        if (pose.has_position()) { target.position.x = pose.position().x_m(); target.position.y = pose.position().y_m(); target.z = pose.position().z_m(); }
        target.quaternionX = pose.quaternion_x(); target.quaternionY = pose.quaternion_y(); target.quaternionZ = pose.quaternion_z(); target.quaternionW = pose.quaternion_w();
    }
    if (source.has_velocity_3d() && source.velocity_3d().has_linear()) {
        const auto& linear = source.velocity_3d().linear(); target.hasVelocity3d = true;
        target.velocity3d.x = linear.x(); target.velocity3d.y = linear.y(); target.velocity3d.z = linear.z();
    }
    if (source.has_velocity_3d() && source.velocity_3d().has_angular()) {
        const auto& angular = source.velocity_3d().angular(); target.hasVelocity3d = true;
        target.angularVelocity3d.x = angular.x(); target.angularVelocity3d.y = angular.y(); target.angularVelocity3d.z = angular.z();
    }
    if (source.has_acceleration_3d() && source.acceleration_3d().has_linear()) {
        const auto& linear = source.acceleration_3d().linear(); target.hasAcceleration3d = true;
        target.acceleration3d.x = linear.x(); target.acceleration3d.y = linear.y(); target.acceleration3d.z = linear.z();
    }
    if (source.has_acceleration_3d() && source.acceleration_3d().has_angular()) {
        const auto& angular = source.acceleration_3d().angular(); target.hasAcceleration3d = true;
        target.angularAcceleration3d.x = angular.x(); target.angularAcceleration3d.y = angular.y(); target.angularAcceleration3d.z = angular.z();
    }
    return target;
}

model::Trajectory convertTrajectory(const wire::Trajectory& source)
{
    model::Trajectory target;
    if (source.has_header()) {
        target.header = convertHeader(source.header());
    }
    target.goalId = QString::fromStdString(source.goal_id());
    target.isReverse = source.has_is_reverse() && source.is_reverse();
    target.points.reserve(source.point_size());
    for (const auto& point : source.point()) {
        target.points.push_back(convertTrajectoryPoint(point));
    }
    return target;
}

model::ReferenceLine convertReferenceLine(const wire::ReferenceLine& source)
{
    model::ReferenceLine target;
    if (source.has_header()) {
        target.header = convertHeader(source.header());
    }
    target.points.reserve(source.point_size());
    for (const auto& point : source.point()) {
        model::ReferencePoint converted;
        if (point.has_position()) {
            converted.position.x = point.position().x_m();
            converted.position.y = point.position().y_m();
        }
        converted.theta = point.heading_rad();
        converted.kappa = point.curvature_per_m();
        converted.dkappa = point.curvature_derivative_per_m2();
        converted.s = point.accumulated_s_m();
        target.points.push_back(converted);
    }
    return target;
}

model::ObstacleList convertObstacles(const wire::ObstacleSet& source)
{
    model::ObstacleList target;
    target.reserve(source.obstacle_size());
    for (const auto& item : source.obstacle()) {
        model::Obstacle obstacle;
        bool idOk = false;
        obstacle.id = QString::fromStdString(item.id()).toInt(&idOk);
        if (!idOk) {
            obstacle.id = static_cast<int>(std::hash<std::string>{}(item.id()) & 0x7fffffffU);
        }
        obstacle.sourceClass = item.source_class();
        obstacle.classLabel = QString::fromStdString(item.class_label());
        obstacle.sourceTopic = QString::fromStdString(item.source());
        obstacle.shape = model::ObstacleShapeType::Box;
        if (item.has_header()) {
            obstacle.header = convertHeader(item.header());
        } else if (source.has_header()) {
            obstacle.header = convertHeader(source.header());
        }
        obstacle.isStatic = item.is_static();
        obstacle.isVirtual = item.is_virtual();
        if (item.has_center()) {
            obstacle.position.position.x = item.center().x_m();
            obstacle.position.position.y = item.center().y_m();
            obstacle.position.z = item.center().z_m();
        }
        obstacle.position.theta = item.has_heading_rad() ? item.heading_rad() : 0.0;
        obstacle.length = item.length_m();
        obstacle.width = item.width_m();
        obstacle.height = item.height_m();
        obstacle.dimensionsValid = item.dimensions_valid();
        obstacle.headingValid = item.heading_valid();
        obstacle.geodeticValid = item.geodetic_valid();
        if (item.has_geodetic_position()) {
            obstacle.longitude = item.geodetic_position().longitude_deg();
            obstacle.latitude = item.geodetic_position().latitude_deg();
            obstacle.depth = item.geodetic_position().depth_m();
            obstacle.heightAboveBottom = item.geodetic_position().height_above_bottom_m();
        }
        if (!obstacle.dimensionsValid) {
            obstacle.shape = model::ObstacleShapeType::Point;
        } else if (!obstacle.headingValid) {
            obstacle.shape = model::ObstacleShapeType::Circle;
        }
        obstacle.boundingBox.center = obstacle.position.position;
        obstacle.boundingBox.heading = item.heading_rad();
        obstacle.boundingBox.length = item.length_m();
        obstacle.boundingBox.width = item.width_m();
        obstacle.anchorPoint = obstacle.position.position;
        for (const auto& point : item.predicted_point()) {
            obstacle.predictedTrajectory.push_back(convertTrajectoryPoint(point));
        }
        target.push_back(obstacle);
    }
    return target;
}

model::ObstacleList convertFinalTargets(const wire::FinalTargetSet& source)
{
    model::ObstacleList target;
    target.reserve(source.target_size());
    for (const auto& item : source.target()) {
        model::Obstacle obstacle;
        obstacle.id = static_cast<int>(item.target_id());
        obstacle.sourceClass = static_cast<int>(item.final_class());
        switch (item.final_class()) {
        case 1: obstacle.classLabel = QStringLiteral("水雷"); break;
        case 2: obstacle.classLabel = QStringLiteral("渔网"); break;
        case 3: obstacle.classLabel = QStringLiteral("障碍物"); break;
        case 4: obstacle.classLabel = QStringLiteral("小型障碍物"); break;
        default: obstacle.classLabel = QStringLiteral("未知(%1)").arg(item.final_class()); break;
        }
        obstacle.sourceTopic = QStringLiteral("fusion");
        obstacle.shape = model::ObstacleShapeType::Circle;
        obstacle.isFinalTarget = true;
        if (item.has_header()) {
            obstacle.header = convertHeader(item.header());
        } else if (source.has_header()) {
            obstacle.header = convertHeader(source.header());
        }
        obstacle.isStatic = true;
        if (item.has_reference_point()) {
            obstacle.position.position.x = item.reference_point().x_m();
            obstacle.position.position.y = item.reference_point().y_m();
        }
        obstacle.anchorPoint = obstacle.position.position;
        obstacle.conservativeRadius = item.radius_m();
        obstacle.length = item.radius_m() * 2.0;
        obstacle.width = item.radius_m() * 2.0;
        obstacle.finalTargetBoundaryState = model::FinalTargetBoundaryState::NotApplicable;
        if (item.final_class() == 2) {
            if (item.boundary_valid() && item.has_boundary_polyline()) {
                bool valid = item.boundary_polyline().point_size() <= 128;
                for (const auto& point : item.boundary_polyline().point()) {
                    if (!point.has_x_m() || !point.has_y_m()
                        || !std::isfinite(point.x_m()) || !std::isfinite(point.y_m())) {
                        valid = false;
                        break;
                    }
                    if (obstacle.polyline.isEmpty() || obstacle.polyline.back().x != point.x_m()
                        || obstacle.polyline.back().y != point.y_m()) {
                        obstacle.polyline.push_back({point.x_m(), point.y_m()});
                    }
                }
                if (valid && obstacle.polyline.size() >= 2) {
                    obstacle.shape = model::ObstacleShapeType::Polyline;
                    obstacle.finalTargetBoundaryState = model::FinalTargetBoundaryState::Valid;
                } else {
                    obstacle.polyline.clear();
                    obstacle.finalTargetBoundaryState = model::FinalTargetBoundaryState::InvalidFallbackCircle;
                    obstacle.finalTargetBoundaryNote = QStringLiteral("渔网边界无效，已回退保守圆");
                }
            } else if (!item.boundary_valid()) {
                obstacle.finalTargetBoundaryState = model::FinalTargetBoundaryState::InvalidFallbackCircle;
                obstacle.finalTargetBoundaryNote = QString::fromStdString(item.boundary_note());
            } else {
                obstacle.finalTargetBoundaryState = model::FinalTargetBoundaryState::NotProvided;
            }
        }
        target.push_back(obstacle);
    }
    return target;
}

model::ControlMode convertControlMode(wire::ControlCommand::Mode mode)
{
    if (mode == wire::ControlCommand::MODE_CRAWL) {
        return model::ControlMode::Crawl;
    }
    if (mode == wire::ControlCommand::MODE_SAILING) {
        return model::ControlMode::Sailing;
    }
    return model::ControlMode::Unknown;
}

model::ControlCmd convertControl(const wire::ControlCommand& source)
{
    model::ControlCmd target;
    // `enabled` 表示控制器是否正在执行，不表示这条命令不存在。保留未使能
    // 命令，才能在 rosbag 回放和使能切换阶段连续观察命令与反馈曲线。
    if (source.has_header()) {
        target.header = convertHeader(source.header());
    }
    target.mode = convertControlMode(source.mode());
    target.desiredVelocity = source.target_speed_mps();
    target.desiredAngularVelocity = source.target_yaw_rate_radps();
    target.desiredHeading = source.target_heading_rad();
    target.desiredGear = source.target_gear();
    target.desiredThrottle = source.target_throttle_percent();
    target.desiredBrake = source.target_brake_percent();
    target.handBrake = source.hand_brake();
    if (source.has_underwater()) {
        const auto& uw = source.underwater();
        if (uw.has_target_depth_m()) {
            target.hasTargetDepth = true;
            target.targetDepth = uw.target_depth_m();
        }
        if (uw.has_target_height_above_bottom_m()) {
            target.hasTargetHeight = true;
            target.targetHeight = uw.target_height_above_bottom_m();
        }
    }
    return target;
}

model::ControlCommandStatus convertControlStatus(const wire::ControlCommand& source)
{
    model::ControlCommandStatus target;
    target.valid = true;
    if (source.has_header()) target.header = convertHeader(source.header());
    target.timestampMs = source.has_header() ? timestampMs(source.header())
                                             : QDateTime::currentMSecsSinceEpoch();
    const bool yawInPlace = source.maneuver()
                            == wire::ControlCommand::MANEUVER_YAW_IN_PLACE;
    const auto verticalMode = source.has_underwater()
                                  ? convertVerticalControlMode(source.underwater().vertical_control_mode())
                                  : model::VerticalControlMode::None;
    // robot_ws supplies the original ChassisCommand.mode. Preserve it for
    // display when present; older protocol snapshots fall back to the
    // platform-neutral mode/maneuver/vertical semantics below.
    target.hasSourceMode = source.has_source_mode();
    if (target.hasSourceMode) {
        target.sourceMode = source.source_mode();
        target.mode = target.sourceMode;
    } else {
        target.mode = source.mode() == wire::ControlCommand::MODE_CRAWL
                          ? (yawInPlace ? 11 : 6)
                          : (source.mode() == wire::ControlCommand::MODE_SAILING
                                 ? (yawInPlace ? 10
                                               : (verticalMode == model::VerticalControlMode::Landing ? 2
                                                  : (verticalMode == model::VerticalControlMode::HeightHold ? 5
                                                     : (verticalMode == model::VerticalControlMode::DepthHold ? 4 : 0))))
                                 : 0);
    }
    target.isEnable = source.enabled();
    if (!target.hasSourceMode) target.sourceMode = 0;
    target.speed = source.target_speed_mps();
    target.angularVelocity = source.target_yaw_rate_radps();
    target.expectedGear = source.target_gear();
    target.heading = source.target_heading_rad();
    if (source.has_underwater()) {
        const auto& underwater = source.underwater();
        target.isUseWaterActuator = underwater.water_actuator_enabled();
        target.naviMode = underwater.navigation_mode();
        target.verticalControlMode = convertVerticalControlMode(underwater.vertical_control_mode());
        target.depth = underwater.target_depth_m();
        target.height = underwater.target_height_above_bottom_m();
        target.leftWaterActuatorSpeed = underwater.left_thruster_command();
        target.rightWaterActuatorSpeed = underwater.right_thruster_command();
        target.buoyancyAdjust = convertBuoyancyCommand(underwater.buoyancy_command());
        target.isOpenSonarPower = underwater.sonar_power_enabled();
        target.emergencyAscent = underwater.emergency_ascent();
    }
    return target;
}

model::ActionRuntimeStatus convertAction(const wire::ActionState& source)
{
    model::ActionRuntimeStatus target;
    target.valid = true;
    if (source.has_header()) target.header = convertHeader(source.header());
    target.timestampMs = source.has_header() ? timestampMs(source.header())
                                             : QDateTime::currentMSecsSinceEpoch();
    target.owner = source.owner();
    target.state = source.state();
    target.goalUuid = QString::fromStdString(source.goal_id());
    target.message = QString::fromStdString(source.message());
    target.actionName = QString::fromStdString(source.action_name());
    target.chassisMode = source.chassis_mode();
    target.isEnable = source.enabled();
    target.naviMode = source.navigation_mode();
    target.targetSpeed = source.target_speed_mps();
    target.targetHeading = source.target_heading_rad();
    target.targetAngularVelocity = source.target_yaw_rate_radps();
    target.hasNativeStatus = source.has_native_status();
    target.nativeStatus = source.native_status();
    target.nativeStatusTimestampMs = static_cast<qint64>(source.native_status_time_ns() / 1000000ULL);
    target.hasFeedbackProgress = source.has_feedback_progress();
    target.feedbackProgress = source.feedback_progress();
    target.feedbackTimestampMs = static_cast<qint64>(source.feedback_time_ns() / 1000000ULL);
    if (source.has_underwater()) {
        const auto& underwater = source.underwater();
        target.naviMode = underwater.navigation_mode();
        target.verticalControlMode = convertVerticalControlMode(underwater.vertical_control_mode());
        target.targetDepth = underwater.target_depth_m();
        target.targetHeight = underwater.target_height_above_bottom_m();
        target.buoyancyAdjust = convertBuoyancyCommand(underwater.buoyancy_command());
        target.emergencyAscent = underwater.emergency_ascent();
    }
    return target;
}

model::TaskRuntimeStatus convertTask(const wire::TaskState& source)
{
    model::TaskRuntimeStatus target;
    target.valid = true;
    target.timestampMs = source.has_header() ? timestampMs(source.header())
                                             : QDateTime::currentMSecsSinceEpoch();
    target.hasTaskType = source.has_task_type();
    target.taskType = source.task_type();
    target.hasTaskId = source.has_task_id();
    target.taskId = source.task_id();
    target.hasTaskEnable = source.has_enabled();
    target.taskEnable = source.enabled();
    target.hasActionEnabled = source.has_action_enabled();
    target.actionEnabled = source.action_enabled();
    target.hasEmergencyStop = source.has_emergency_stop();
    target.emergencyStop = source.emergency_stop();
    target.hasRemoteMode = source.has_remote_mode();
    target.remoteMode = source.remote_mode();
    target.hasPowerEnable = source.has_power_enable();
    target.powerEnable = source.power_enable();
    if (source.has_underwater()) {
        target.hasReleaseEmergencyAscent = source.underwater().has_release_emergency_ascent();
        target.releaseEmergencyAscent = source.underwater().release_emergency_ascent();
        target.hasBuoyancyAdjust = source.underwater().has_buoyancy_command();
        target.buoyancyAdjust = convertBuoyancyCommand(source.underwater().buoyancy_command());
    }
    if (source.has_remote_control()) {
        target.hasRemoteControl = true;
        const auto& remote = source.remote_control();
        target.hasCrawlGear = remote.has_crawl_gear();
        target.crawlGear = remote.crawl_gear();
        target.hasCrawlSpeed = remote.has_crawl_speed_mps();
        target.crawlSpeed = remote.crawl_speed_mps();
        target.hasCrawlAngularVelocity = remote.has_crawl_angular_velocity_radps();
        target.crawlAngularVelocity = remote.crawl_angular_velocity_radps();
        target.hasForwardPercent = remote.has_forward_percent();
        target.forwardPercent = remote.forward_percent();
        target.hasTurnPercent = remote.has_turn_percent();
        target.turnPercent = remote.turn_percent();
        target.hasDivePercent = remote.has_dive_percent();
        target.divePercent = remote.dive_percent();
        target.hasLeftTailActuatorSpeed = remote.has_left_tail_actuator_speed();
        target.leftTailActuatorSpeed = remote.left_tail_actuator_speed();
        target.hasRightTailActuatorSpeed = remote.has_right_tail_actuator_speed();
        target.rightTailActuatorSpeed = remote.right_tail_actuator_speed();
        target.hasLeftVerticalActuatorSpeed = remote.has_left_vertical_actuator_speed();
        target.leftVerticalActuatorSpeed = remote.left_vertical_actuator_speed();
        target.hasRightVerticalActuatorSpeed = remote.has_right_vertical_actuator_speed();
        target.rightVerticalActuatorSpeed = remote.right_vertical_actuator_speed();
        target.hasBackVerticalActuatorSpeed = remote.has_back_vertical_actuator_speed();
        target.backVerticalActuatorSpeed = remote.back_vertical_actuator_speed();
        for (const bool enabled : remote.power_supply_enabled()) {
            target.powerSupplyCommands.push_back(enabled ? 1 : 0);
        }
    }
    return target;
}

model::RangeMotionRuntimeStatus convertRangeMotion(const wire::RangeMotionDirective& source)
{
    model::RangeMotionRuntimeStatus target;
    target.valid = true;
    if (source.has_header()) target.header = convertHeader(source.header());
    target.timestampMs = source.has_header() ? timestampMs(source.header())
                                             : QDateTime::currentMSecsSinceEpoch();
    target.hasTaskId = source.has_task_id();
    target.taskId = static_cast<int>(source.task_id());
    target.hasCommandSequence = source.has_command_sequence();
    target.commandSequence = source.command_sequence();
    target.hasMotion = source.has_motion();
    target.motion = static_cast<int>(source.motion());
    target.hasSpeedLimit = source.has_speed_limit_mps();
    target.speedLimitMps = source.speed_limit_mps();
    target.hasReason = source.has_reason();
    target.reason = QString::fromStdString(source.reason());
    return target;
}

model::InspectionGoalRuntimeStatus convertInspectionGoal(const wire::InspectionGoal& source)
{
    model::InspectionGoalRuntimeStatus target;
    target.valid = true;
    if (source.has_header()) target.header = convertHeader(source.header());
    target.timestampMs = source.has_header() ? timestampMs(source.header())
                                             : QDateTime::currentMSecsSinceEpoch();
    target.hasTaskId = source.has_task_id();
    target.taskId = static_cast<int>(source.task_id());
    target.hasGoalId = source.has_goal_id();
    target.goalId = source.goal_id();
    target.hasTargetId = source.has_target_id();
    target.targetId = source.target_id();
    target.hasTargetPosition = source.has_target_position();
    if (target.hasTargetPosition) {
        target.targetPosition = {source.target_position().x_m(), source.target_position().y_m(), source.target_position().z_m()};
    }
    target.hasObservationPosition = source.has_observation_position();
    if (target.hasObservationPosition) {
        target.observationPosition = {source.observation_position().x_m(), source.observation_position().y_m(), source.observation_position().z_m()};
    }
    target.hasHeading = source.has_target_heading_rad();
    target.headingRad = source.target_heading_rad();
    target.hasMode = source.has_mode();
    target.mode = static_cast<int>(source.mode());
    return target;
}

model::InspectionResponseRuntimeStatus convertInspectionResponse(const wire::InspectionResponse& source)
{
    model::InspectionResponseRuntimeStatus target;
    target.valid = true;
    if (source.has_header()) target.header = convertHeader(source.header());
    target.timestampMs = source.has_header() ? timestampMs(source.header()) : QDateTime::currentMSecsSinceEpoch();
    target.hasTaskId = source.has_task_id(); target.taskId = static_cast<int>(source.task_id());
    target.hasGoalId = source.has_goal_id(); target.goalId = source.goal_id();
    target.hasTargetId = source.has_target_id(); target.targetId = source.target_id();
    target.hasState = source.has_state(); target.state = static_cast<int>(source.state());
    target.hasMode = source.has_mode(); target.mode = static_cast<int>(source.mode());
    target.hasDistance = source.has_distance_to_goal_m(); target.distanceToGoalM = source.distance_to_goal_m();
    target.hasMessage = source.has_message(); target.message = QString::fromStdString(source.message());
    return target;
}

model::FinalTargetSetRuntimeStatus convertLegacyObstacleSet(const wire::ObstacleSet& source,
                                                                const QString& rejectionReason)
{
    model::FinalTargetSetRuntimeStatus target;
    target.valid = true;
    if (source.has_header()) target.header = convertHeader(source.header());
    target.timestampMs = source.has_header() ? timestampMs(source.header())
                                             : QDateTime::currentMSecsSinceEpoch();
    target.hasTaskId = source.has_source_task_id();
    target.taskId = static_cast<int>(source.source_task_id());
    target.targetCount = source.obstacle_size();
    target.rejectionReason = rejectionReason;
    return target;
}

model::FinalTargetSetRuntimeStatus convertFinalTargetSet(const wire::FinalTargetSet& source,
                                                          const QString& rejectionReason)
{
    model::FinalTargetSetRuntimeStatus target;
    target.valid = true;
    if (source.has_header()) target.header = convertHeader(source.header());
    target.timestampMs = source.has_header() ? timestampMs(source.header())
                                             : QDateTime::currentMSecsSinceEpoch();
    target.hasTaskId = source.has_source_task_id();
    target.taskId = static_cast<int>(source.source_task_id());
    target.hasMineNumber = source.has_mine_number();
    target.mineNumber = static_cast<int>(source.mine_number());
    target.targetCount = source.target_size();
    target.rejectionReason = rejectionReason;
    return target;
}

model::TopicStatusList convertTopics(const wire::RuntimeState& source)
{
    model::TopicStatusList target;
    target.reserve(source.topic_size());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (const auto& item : source.topic()) {
        model::TopicStatus status;
        status.channel = convertDataKind(item.data_kind());
        status.name = QString::fromStdString(item.name());
        status.type = QString::fromStdString(item.type());
        status.lastUpdateMs = static_cast<qint64>(item.last_update_time_ns() / 1000000ULL);
        status.ageMs = status.lastUpdateMs > 0 ? std::max<qint64>(0, now - status.lastUpdateMs) : 0;
        status.timeoutMs = static_cast<qint64>(item.timeout_ns() / 1000000ULL);
        status.frequencyHz = item.frequency_hz();
        status.messageCount = item.message_count();
        status.timedOut = item.timed_out();
        target.push_back(status);
    }
    return target;
}

model::PathRuntimeStatus makePathStatus(const wire::Trajectory& source)
{
    model::PathRuntimeStatus status;
    status.valid = source.point_size() > 0;
    status.timestampMs = source.has_header() ? timestampMs(source.header())
                                             : QDateTime::currentMSecsSinceEpoch();
    status.frameId = source.has_header() ? QString::fromStdString(source.header().frame_id())
                                         : QString{};
    status.goalUuid = QString::fromStdString(source.goal_id());
    status.pointCount = source.point_size();
    status.length = source.total_length_m();
    return status;
}
}  // namespace

datacenter::VisualizationSnapshot ProtocolModelConverter::toModelSnapshot(
    const wire::VisualizationSnapshot& source)
{
    datacenter::VisualizationSnapshot target;
    target.runtimeStatus.inputSource = datacenter::VisualizationInputSource::Remote;
    target.runtimeStatus.snapshotSequence = source.sequence();
    target.runtimeStatus.sessionId = QString::fromStdString(source.session_id());
    target.runtimeStatus.hasCommonPlanningControlCapability = false;
    target.runtimeStatus.sourceTimeMs = source.has_server_time_ns()
                                            ? static_cast<qint64>(source.server_time_ns() / 1000000ULL)
                                            : 0;
    if (source.has_source()) {
        for (const auto capabilityValue : source.source().capability()) {
            const auto capability = static_cast<wire::Capability>(capabilityValue);
            target.runtimeStatus.hasCommonPlanningControlCapability |=
                capability == wire::CAPABILITY_COMMON_PLANNING_CONTROL;
            target.runtimeStatus.hasVerticalMotionCapability |=
                capability == wire::CAPABILITY_VERTICAL_MOTION;
            target.runtimeStatus.hasUnderwaterSystemCapability |=
                capability == wire::CAPABILITY_UNDERWATER_SYSTEM;
            target.runtimeStatus.hasPlatformDiagnosticsCapability |=
                capability == wire::CAPABILITY_PLATFORM_DIAGNOSTICS;
        }
    }
    if (source.has_vehicle_state()) {
        target.vehicleLocation = convertVehicle(source.vehicle_state());
        target.localizationStatus = convertLocalization(source.vehicle_state());
        target.runtimeStatus.hasVehicleLocationData = true;
    }
    if (source.has_chassis_state()) {
        target.vehicleChassisInfo = convertChassisInfo(source.chassis_state());
        target.chassisRuntimeStatus = convertChassisStatus(source.chassis_state());
        target.runtimeStatus.hasVehicleChassisData = true;
    }
    if (source.has_control_command()) {
        target.controlCmd = convertControl(source.control_command());
        target.controlCommandStatus = convertControlStatus(source.control_command());
        // 数据存在与执行使能是两个独立概念：前者驱动可视化，后者由
        // ControlCommandStatus::isEnable 供状态面板明确展示。
        target.runtimeStatus.hasControlCmdData = true;
    }
    if (source.has_global_trajectory()) {
        target.globalPath = convertTrajectory(source.global_trajectory());
        target.globalPathStatus = makePathStatus(source.global_trajectory());
        target.runtimeStatus.hasGlobalPathData = !target.globalPath.points.isEmpty();
    }
    if (source.has_local_trajectory()) {
        target.localPath = convertTrajectory(source.local_trajectory());
        target.localPathStatus = makePathStatus(source.local_trajectory());
        target.runtimeStatus.hasLocalPathData = !target.localPath.points.isEmpty();
    }
    if (source.has_reference_line()) {
        target.referenceLine = convertReferenceLine(source.reference_line());
        target.runtimeStatus.hasReferenceLineData = !target.referenceLine.points.isEmpty();
    }
    // ObstacleSet=16 remains a valid v2 payload for non-robot_ws adapters
    // and pre-2.7 Servers.  The current FinalTargetSet=23 takes precedence
    // when both are present, so reference-point/radius data is never rendered
    // as legacy box geometry.
    if (source.has_obstacles()) {
        target.obstacles = convertObstacles(source.obstacles());
        if (source.obstacles().has_rejection_reason()) {
            target.obstacleRejectionReason = obstacleRejectionDisplayText(
                source.obstacles().rejection_reason());
        }
        target.finalTargetSetRuntimeStatus = convertLegacyObstacleSet(
            source.obstacles(), target.obstacleRejectionReason);
        target.runtimeStatus.hasObstacleData = !target.obstacles.isEmpty();
    }
    if (source.has_final_targets()) {
        target.obstacles = convertFinalTargets(source.final_targets());
        target.obstacleRejectionReason.clear();
        if (source.final_targets().has_rejection_reason()) {
            target.obstacleRejectionReason = finalTargetRejectionDisplayText(
                source.final_targets().rejection_reason());
        }
        target.finalTargetSetRuntimeStatus = convertFinalTargetSet(
            source.final_targets(), target.obstacleRejectionReason);
        target.runtimeStatus.hasObstacleData = !target.obstacles.isEmpty();
    }
    if (source.has_action_state()) {
        target.actionRuntimeStatus = convertAction(source.action_state());
        if (source.action_state().has_recent_terminal()) {
            target.recentTerminalActionStatus = convertAction(source.action_state().recent_terminal());
        }
    }
    if (source.has_task_state()) {
        target.taskRuntimeStatus = convertTask(source.task_state());
    }
    if (source.has_perception_state()) {
        const auto& perception = source.perception_state();
        if (perception.has_range_motion_directive()) {
            target.rangeMotionRuntimeStatus = convertRangeMotion(perception.range_motion_directive());
        }
        if (perception.has_inspection_goal()) {
            target.inspectionGoalRuntimeStatus = convertInspectionGoal(perception.inspection_goal());
        }
        if (perception.has_inspection_response()) {
            target.inspectionResponseRuntimeStatus = convertInspectionResponse(perception.inspection_response());
        }
    }
    if (source.has_runtime_state()) {
        target.topicStatuses = convertTopics(source.runtime_state());
    }
    if (source.has_vehicle_parameters()) {
        target.vehicleConfig.vehicleLength = source.vehicle_parameters().length_m();
        target.vehicleConfig.vehicleWidth = source.vehicle_parameters().width_m();
        target.vehicleConfig.wheelBase = source.vehicle_parameters().wheel_base_m();
    }
    target.runVisualizationMode = model::inferRunVisualizationMode(target.actionRuntimeStatus,
                                                                    target.taskRuntimeStatus);
    return target;
}

}  // namespace autoviz::network
