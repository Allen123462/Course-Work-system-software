#include "diskstatclient.h"
#include "DiskStatShared.h"

#include <QHash>
#include <cstring>
#include <memory>

DiskStatClient &DiskStatClient::instance()
{
    static DiskStatClient client;
    return client;
}

DiskStatClient::~DiskStatClient()
{
    disconnectFromDriver();
    if (m_lib) FreeLibrary(m_lib);
}

bool DiskStatClient::connectToDriver()
{
    if (m_port) return true;

    // fltlib.dll підвантажуємо динамічно, щоб не залежати від бібліотек компілятора (MSVC/MinGW)
    if (!m_lib) {
        m_lib = LoadLibraryW(L"fltlib.dll");
        if (!m_lib) {
            m_error = QStringLiteral("Не вдалося завантажити fltlib.dll");
            return false;
        }
        m_connect = reinterpret_cast<PfnConnect>(GetProcAddress(m_lib, "FilterConnectCommunicationPort"));
        m_send    = reinterpret_cast<PfnSend>(GetProcAddress(m_lib, "FilterSendMessage"));
        if (!m_connect || !m_send) {
            m_error = QStringLiteral("fltlib.dll не містить потрібних функцій");
            return false;
        }
    }

    HANDLE port = nullptr;
    HRESULT hr = m_connect(DISKSTAT_PORT_NAME, 0, nullptr, 0, nullptr, &port);
    if (FAILED(hr)) {
        m_error = QStringLiteral("Не вдалося підключитись до драйвера (код 0x%1). "
                                 "Запустіть програму від імені адміністратора та перевірте, "
                                 "що драйвер завантажено.")
                      .arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0'));
        return false;
    }
    m_port = port;
    m_error.clear();
    return true;
}

void DiskStatClient::disconnectFromDriver()
{
    if (m_port) {
        CloseHandle(m_port);
        m_port = nullptr;
    }
}

// "C:/" -> "\Device\HarddiskVolume3"
QString DiskStatClient::deviceNameForRoot(const QString &root)
{
    if (root.size() < 2 || root.at(1) != QLatin1Char(':'))
        return QString();

    const QString dos = root.left(2);
    wchar_t buf[512] = {};
    if (QueryDosDeviceW(reinterpret_cast<LPCWSTR>(dos.utf16()), buf, 512) == 0)
        return QString();
    return QString::fromWCharArray(buf);   // перший рядок із багаторядкового результату
}

bool DiskStatClient::getStats(const QStringList &roots, QVector<ProcIoStat> &out)
{
    out.clear();
    if (!m_port) {
        m_error = QStringLiteral("Драйвер не підключено");
        return false;
    }

    QHash<QString, int> index;   // ключ "pid|name" -> позиція в out
    auto reply = std::make_unique<DS_REPLY>();

    for (const QString &root : roots) {
        const QString dev = deviceNameForRoot(root);
        if (dev.isEmpty()) continue;

        DS_REQUEST req = {};
        req.Command = DS_CMD_GET_STATS;
        dev.left(DS_VOLUME_NAME_CHARS - 1).toWCharArray(req.VolumeName);

        std::memset(reply.get(), 0, sizeof(DS_REPLY));
        DWORD returned = 0;
        HRESULT hr = m_send(m_port, &req, sizeof(req), reply.get(), sizeof(DS_REPLY), &returned);
        if (FAILED(hr)) {
            m_error = QStringLiteral("Помилка запиту до драйвера (0x%1)")
                          .arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0'));
            disconnectFromDriver();   // наступний виклик спробує підключитись знову
            return false;
        }

        const ULONG count = qMin<ULONG>(reply->Count, DS_MAX_REPLY_ENTRIES);
        for (ULONG i = 0; i < count; i++) {
            const DS_PROC_STAT &s = reply->Entries[i];
            const QString name = QString::fromLatin1(s.Name, qstrnlen(s.Name, DS_PROC_NAME_CHARS));
            const QString key = QString::number(s.Pid) + QLatin1Char('|') + name;

            // Час драйвера: 100-нс інтервали від 1601 року -> Unix-час
            const qint64 secs = static_cast<qint64>(s.LastTime / 10000000LL) - 11644473600LL;
            const QDateTime last = QDateTime::fromSecsSinceEpoch(secs);

            auto it = index.find(key);
            if (it == index.end()) {
                ProcIoStat p;
                p.pid = s.Pid;
                p.name = name;
                p.readOps = s.ReadOps;
                p.writeOps = s.WriteOps;
                p.readBytes = s.ReadBytes;
                p.writeBytes = s.WriteBytes;
                p.lastActivity = last;
                index.insert(key, out.size());
                out.push_back(p);
            } else {
                ProcIoStat &p = out[it.value()];
                p.readOps += s.ReadOps;
                p.writeOps += s.WriteOps;
                p.readBytes += s.ReadBytes;
                p.writeBytes += s.WriteBytes;
                if (last > p.lastActivity) p.lastActivity = last;
            }
        }
    }
    return true;
}

bool DiskStatClient::resetCounters()
{
    if (!m_port) return false;
    DS_REQUEST req = {};
    req.Command = DS_CMD_RESET;
    DWORD returned = 0;
    return SUCCEEDED(m_send(m_port, &req, sizeof(req), nullptr, 0, &returned));
}