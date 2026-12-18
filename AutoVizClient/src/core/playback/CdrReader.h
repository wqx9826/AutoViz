#pragma once
#include <QByteArray>
#include <QString>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace autoviz::playback {
constexpr quint32 kMaxSequenceElements = 1000000U;
constexpr quint32 kMaxStringBytes = 16U * 1024U * 1024U;

class CdrReader {
public:
    explicit CdrReader(const QByteArray& data) : m_data(data) {}

    bool begin(QString* error)
    {
        if (m_data.size() < 4) return fail(QStringLiteral("CDR 封装头不足 4 字节"), error);
        const auto* b = reinterpret_cast<const unsigned char*>(m_data.constData());
        const quint16 kind = static_cast<quint16>((b[0] << 8U) | b[1]);
        if (kind == 0x0001U || kind == 0x0003U) m_littleEndian = true;
        else if (kind == 0x0000U || kind == 0x0002U) m_littleEndian = false;
        else return fail(QStringLiteral("不支持的 CDR encapsulation: 0x%1").arg(kind, 4, 16, QLatin1Char('0')), error);
        m_pos = 4;
        return true;
    }

    bool u8(quint8& v, QString* e) { return scalar(v, 1, e); }
    bool i8(qint8& v, QString* e) { return scalar(v, 1, e); }
    bool boolean(bool& v, QString* e) { quint8 x=0; if (!u8(x,e)) return false; if (x>1) return fail(QStringLiteral("非法 bool 值 %1").arg(x),e); v=x!=0; return true; }
    bool u16(quint16& v, QString* e) { return scalar(v, 2, e); }
    bool i16(qint16& v, QString* e) { return scalar(v, 2, e); }
    bool u32(quint32& v, QString* e) { return scalar(v, 4, e); }
    bool i32(qint32& v, QString* e) { return scalar(v, 4, e); }
    bool u64(quint64& v, QString* e) { return scalar(v, 8, e); }
    bool i64(qint64& v, QString* e) { return scalar(v, 8, e); }
    bool f32(float& v, QString* e) { if (!scalar(v,4,e)) return false; return std::isfinite(v) || fail(QStringLiteral("浮点字段不是有限值"),e); }
    bool f64(double& v, QString* e) { if (!scalar(v,8,e)) return false; return std::isfinite(v) || fail(QStringLiteral("浮点字段不是有限值"),e); }
    bool f32Raw(float& v, QString* e) { return scalar(v, 4, e); }
    bool f64Raw(double& v, QString* e) { return scalar(v, 8, e); }

    bool string(QString& value, QString* error)
    {
        quint32 size = 0;
        if (!u32(size, error)) return false;
        if (size == 0 || size > kMaxStringBytes || size > static_cast<quint32>(m_data.size() - m_pos))
            return fail(QStringLiteral("非法 CDR 字符串长度 %1").arg(size), error);
        const char* bytes = m_data.constData() + m_pos;
        if (bytes[size - 1] != '\0') return fail(QStringLiteral("CDR 字符串缺少结尾 NUL"), error);
        value = QString::fromUtf8(bytes, static_cast<int>(size - 1));
        m_pos += static_cast<int>(size);
        return true;
    }

    bool sequenceSize(quint32& size, QString* error)
    {
        if (!u32(size, error)) return false;
        return size <= kMaxSequenceElements || fail(QStringLiteral("序列元素过多: %1").arg(size), error);
    }
    bool finished(QString* error) const
    {
        if (m_pos == m_data.size()) return true;
        for (int i=m_pos; i<m_data.size(); ++i) if (m_data.at(i) != 0)
            return failConst(QStringLiteral("CDR 尾部仍有 %1 字节未解析").arg(m_data.size()-m_pos),error);
        return (m_data.size()-m_pos) <= 7 || failConst(QStringLiteral("CDR 尾部填充异常"),error);
    }

private:
    template <typename T> bool scalar(T& value, int alignment, QString* error)
    {
        // ROS 2 CDR 的对齐原点位于 4 字节 encapsulation 之后，而不是整个
        // SQLite BLOB 的起点。
        const int relative = m_pos - 4;
        const int aligned = 4 + ((relative + alignment - 1) & ~(alignment - 1));
        if (aligned < m_pos || aligned + static_cast<int>(sizeof(T)) > m_data.size())
            return fail(QStringLiteral("CDR 数据在偏移 %1 处被截断").arg(m_pos), error);
        unsigned char bytes[sizeof(T)];
        std::memcpy(bytes, m_data.constData()+aligned, sizeof(T));
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
        const bool nativeLittle = true;
#else
        const bool nativeLittle = false;
#endif
        if (nativeLittle != m_littleEndian) std::reverse(bytes, bytes+sizeof(T));
        std::memcpy(&value, bytes, sizeof(T));
        m_pos = aligned + static_cast<int>(sizeof(T));
        return true;
    }
    bool fail(const QString& text, QString* error) { if (error) *error=text; return false; }
    static bool failConst(const QString& text, QString* error) { if (error) *error=text; return false; }
    const QByteArray& m_data;
    int m_pos = 0;
    bool m_littleEndian = true;
};

enum class ChassisCommandCdrLayout { Invalid, LegacyWithDiveSpeed, Current };
enum class ChassisCdrLayout { Invalid, Legacy, LegacyWithTail, Current, CurrentWithTail, CurrentWithAllThrusterMotors };

inline ChassisCdrLayout chassisCdrLayout(const QByteArray& payload)
{
    // All ChassisStates fields are fixed-size scalars. Layout selection is
    // strictly length based; no speculative parse/fallback is allowed.
    const int size = payload.size();
    if (size >= 277 && size <= 284) return ChassisCdrLayout::Legacy;
    if (size >= 341 && size <= 348) return ChassisCdrLayout::LegacyWithTail;
    if (size >= 325 && size <= 332) return ChassisCdrLayout::Current;
    if (size >= 389 && size <= 396) return ChassisCdrLayout::CurrentWithTail;
    if (size >= 485 && size <= 492) return ChassisCdrLayout::CurrentWithAllThrusterMotors;
    return ChassisCdrLayout::Invalid;
}

inline ChassisCommandCdrLayout chassisCommandCdrLayout(const QByteArray& payload)
{
    // ChassisCommand is scalar-only. The legacy layout has the removed
    // dive_speed float64 after heading; do not infer layouts by trial parse.
    if (payload.size() == 64) return ChassisCommandCdrLayout::Current;
    if (payload.size() == 72) return ChassisCommandCdrLayout::LegacyWithDiveSpeed;
    return ChassisCommandCdrLayout::Invalid;
}
}
