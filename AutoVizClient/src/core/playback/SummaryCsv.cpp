#include "SummaryCsv.h"
#include <QDateTime>
#include <cmath>
#include <limits>

namespace autoviz::playback::csv {
namespace {
// The order and units match record/record_data.py, including its reserved target coordinates.
enum Source { Ins, Command, Chassis, Location, Instruction, Behavior, Missing };
const QStringList topics = {"/raw_ins","/chassis_command","/chassis_states","/location",
                            "/instruction_type","/behavior_tree_state"};
struct Column { const char* label; Source source; const char* key; };
constexpr Column columns[] = {
    {"经度(°)",Ins,"longitude"},
    {"纬度(°)",Ins,"latitude"},
    {"底盘模式",Command,"mode"},
    {"命令使能",Command,"is_enable"},
    {"期望挡位",Command,"expected_gear"},
    {"目标航向(°)",Command,"heading"},
    {"航向(°)",Ins,"heading"},
    {"目标深度(m)",Command,"depth"},
    {"深度(m)",Ins,"depth"},
    {"高度(m)",Ins,"height"},
    {"目标速度(m/s)",Command,"speed"},
    {"目标角速度(rad/s)",Command,"angular_velocity"},
    {"速度(m/s)",Ins,"velocity_x"},
    {"履带反馈速度(m/s)",Chassis,"current_speed"},
    {"履带反馈角速度(rad/s)",Chassis,"current_angular_velocity"},
    {"履带反馈挡位",Chassis,"gear_status"},
    {"左履带输出使能",Chassis,"left_crawl_motor_output_enabled"},
    {"右履带输出使能",Chassis,"right_crawl_motor_output_enabled"},
    {"左履带故障码",Chassis,"left_crawl_actuator_fault_code"},
    {"右履带故障码",Chassis,"right_crawl_actuator_fault_code"},
    {"浮仰角(°)",Ins,"pitch"},
    {"航向角速度(°/s)",Ins,"omega_z"},
    {"左尾推母线电流(A)",Chassis,"left_tail_motor_bus_current"},
    {"左尾推驱动器温度(摄氏度)",Chassis,"left_tail_motor_controller_temperature"},
    {"左尾推目标转速(rpm)",Chassis,"left_tail_motor_target_speed_rpm"},
    {"左尾推实际转速(rpm)",Chassis,"left_tail_motor_actual_speed_rpm"},
    {"右尾推母线电流(A)",Chassis,"right_tail_motor_bus_current"},
    {"右尾推驱动器温度(摄氏度)",Chassis,"right_tail_motor_controller_temperature"},
    {"右尾推目标转速(rpm)",Chassis,"right_tail_motor_target_speed_rpm"},
    {"右尾推实际转速(rpm)",Chassis,"right_tail_motor_actual_speed_rpm"},
    {"左前垂推母线电流(A)",Chassis,"left_vertical_motor_bus_current"},
    {"左前垂推驱动器温度(摄氏度)",Chassis,"left_vertical_motor_controller_temperature"},
    {"左前垂推目标转速(rpm)",Chassis,"left_vertical_motor_target_speed_rpm"},
    {"左前垂推实际转速(rpm)",Chassis,"left_vertical_motor_actual_speed_rpm"},
    {"右前垂推母线电流(A)",Chassis,"right_vertical_motor_bus_current"},
    {"右前垂推驱动器温度(摄氏度)",Chassis,"right_vertical_motor_controller_temperature"},
    {"右前垂推目标转速(rpm)",Chassis,"right_vertical_motor_target_speed_rpm"},
    {"右前垂推实际转速(rpm)",Chassis,"right_vertical_motor_actual_speed_rpm"},
    {"后垂推母线电流(A)",Chassis,"back_vertical_motor_bus_current"},
    {"后垂推驱动器温度(摄氏度)",Chassis,"back_vertical_motor_controller_temperature"},
    {"后垂推目标转速(rpm)",Chassis,"back_vertical_motor_target_speed_rpm"},
    {"后垂推实际转速(rpm)",Chassis,"back_vertical_motor_actual_speed_rpm"},
    {"航向Kp",Chassis,"heading_kp"},
    {"航向目标值",Chassis,"heading_target_value"},
    {"航向实际值",Chassis,"heading_actual_value"},
    {"航向误差",Chassis,"heading_error"},
    {"航向输出",Chassis,"heading_output"},
    {"电池电压(V)",Chassis,"high_voltage_bms_pack_voltage"},
    {"电池电流(A)",Chassis,"high_voltage_bms_pack_current"},
    {"电池SOC(%)",Chassis,"high_voltage_bms_soc_status"},
    {"累计里程(m)",Location,"_total_mileage"},
    {"运动模式",Instruction,"mode"},
    {"浮潜状态",Instruction,"driv_state"},
    {"浮力切换",Instruction,"buoyancy_state"},
    {"目标经度",Missing,""},
    {"目标纬度",Missing,""},
};
static_assert(sizeof(columns)/sizeof(Column) == 56, "58 columns including time");
constexpr qint64 second = 1000000000LL;
}

QStringList summaryTopics() { return topics; }

SummaryCsv::SummaryCsv(const CsvRequest& request,CsvResult& result,const std::function<bool()>& cancelled)
    : m_request(request), m_result(result), m_cancelled(cancelled), m_frames(topics.size()),
      m_step(second/request.summaryHz) {}

bool SummaryCsv::open(const QString& path)
{
    m_file.setFileName(path);
    QByteArray line = QByteArray::fromHex("efbbbf") + "时间,时间戳";
    for (const Column& column : columns) { line += ','; line += column.label; }
    line += '\n';
    if (!m_file.open(QIODevice::WriteOnly|QIODevice::NewOnly) || m_file.write(line)!=line.size()) {
        m_result.error = m_file.errorString();
        return false;
    }
    return true;
}

void SummaryCsv::updateMileage(const Values& values)
{
    const double x = values.value("odom_x").toDouble(), y = values.value("odom_y").toDouble();
    if (!std::isfinite(x) || !std::isfinite(y)) return;
    const QByteArray ox = values.value("origin_x"), oy = values.value("origin_y");
    if (m_hasPosition && m_originX==ox && m_originY==oy)
        m_mileage += std::hypot(x-m_x,y-m_y);
    m_x=x;
    m_y=y;
    m_originX=ox;
    m_originY=oy;
    m_hasPosition=true;
}

bool SummaryCsv::add(const QString& topic,qint64 stamp,Values values)
{
    const int index = topics.indexOf(topic);
    if (index < 0 || stamp < 0 || stamp < m_last ||
        qMax(stamp,m_request.endNs) > (std::numeric_limits<qint64>::max)()-second) {
        m_result.error = "分卷时间重叠或时间戳无效，无法按时间对齐";
        return false;
    }
    if (m_next < 0) m_next = m_request.beginNs ? m_request.beginNs : stamp;
    // A tick at exactly this timestamp waits for all messages sharing that timestamp.
    if (!advance(stamp)) return false;
    m_last = stamp;
    Frame& frame = m_frames[index];
    if (index == Behavior && m_request.runningOnly && values.value("behavior_tree_state")=="2"
        && (frame.values.value("behavior_tree_state")!="2" || stamp-frame.stamp>3*second)) {
        m_mileage=0;
        m_hasPosition=false;
    }
    if (index==Location && stamp>=m_request.beginNs &&
        (!m_request.runningOnly || (m_frames[Behavior].values.value("behavior_tree_state")=="2"
                                    && stamp-m_frames[Behavior].stamp<=3*second))) {
        if (stamp-frame.stamp>second) m_hasPosition=false;
        updateMileage(values);
    }
    if (index==Command) {
        const double heading = values.value("heading").toDouble();
        values["heading"] = QByteArray::number(heading*180.0/3.14159265358979323846,'g',17);
    }
    if (index==Instruction) {
        const int mode = values.value("mode").toInt();
        const int vertical = values.value("vertical_mode").toInt();
        const int direction = values.value("direction").toInt();
        const bool valid = values.value("instruction_index").toUInt()!=0;
        values.clear();
        if (valid && (mode==1 || mode==2)) values["mode"] = mode==1 ? "航行" : "爬行";
        else if (valid && (vertical==1 || vertical==2)) {
            values["mode"]="垂向运动";
            if (direction==1 || direction==2) {
                if (vertical==1) values["driv_state"] = direction==1 ? "上浮" : "下潜";
                else values["buoyancy_state"] = direction==1 ? "注水" : "排水";
            }
        }
    }
    frame.stamp=stamp;
    frame.values=std::move(values);
    return true;
}

bool SummaryCsv::advance(qint64 until)
{
    while (m_next < until) {
        if (m_cancelled()) return false;
        // Do not manufacture hours of repeated empty rows across recorder outages.
        if (until-m_next > 3*second && (m_last<0 || m_next-m_last>3*second)) {
            m_next += ((until-m_next-1)/m_step)*m_step;
        }
        if (!sample()) return false;
        m_next += m_step;
    }
    return true;
}

bool SummaryCsv::sample()
{
    const auto fresh = [this](Source source) {
        const Frame& frame=m_frames[source];
        const qint64 ttl = source==Behavior || source==Instruction ? 3*second : second;
        return frame.stamp>=0 && m_next-frame.stamp<=ttl;
    };
    if (m_request.runningOnly && (!fresh(Behavior) ||
        m_frames[Behavior].values.value("behavior_tree_state")!="2")) return true;
    if (!fresh(Ins) && !fresh(Command) && !fresh(Chassis) && !fresh(Location)) return true;
    QByteArray line = QDateTime::fromMSecsSinceEpoch(m_next/1000000,Qt::UTC)
                          .toString("yyyy-MM-dd_HH-mm-ss.zzz").toLatin1();
    line += ',' + QByteArray::number(m_next/second) + '.' + QByteArray::number(m_next%second).rightJustified(9,'0');
    for (const Column& column : columns) {
        line += ',';
        if (column.source==Missing || !fresh(column.source)) continue;
        if (column.source==Location) {
            if (m_hasPosition) line += QByteArray::number(m_mileage,'g',17);
            continue;
        }
        if (column.source==Ins && !m_request.includeCoordinates &&
            (qstrcmp(column.key,"latitude")==0 || qstrcmp(column.key,"longitude")==0)) continue;
        line += m_frames[column.source].values.value(column.key);
    }
    line += '\n';
    if (m_file.write(line)!=line.size()) { m_result.error=m_file.errorString(); return false; }
    ++m_result.rows["分析总表.csv"];
    return true;
}

bool SummaryCsv::finish()
{
    if (m_last>=0 && !advance((m_request.endNs ? m_request.endNs : m_last)+1)) return false;
    if (m_result.rows.isEmpty()) {
        m_result.error = m_request.runningOnly ? "没有任务运行记录，请选择整个数据包或实验阶段" : "所选时段内没有可汇总的数据";
        return false;
    }
    if (!m_file.flush()) { m_result.error=m_file.errorString(); return false; }
    m_file.close();
    return true;
}
}

namespace autoviz::playback {
bool supportsSummary(const QMap<QString,qint64>& counts)
{
    return counts.value("/raw_ins")>0 || counts.value("/chassis_command")>0 ||
           counts.value("/chassis_states")>0 || counts.value("/location")>0;
}
}
