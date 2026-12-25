#ifndef DISKSTATCLIENT_H
#define DISKSTATCLIENT_H

#include <QString>
#include <QStringList>
#include <QVector>
#include <QDateTime>
#include <windows.h>

// Статистика одного процесу, отримана від драйвера
struct ProcIoStat {
    quint32   pid = 0;
    QString   name;
    quint64   readOps = 0, writeOps = 0;
    quint64   readBytes = 0, writeBytes = 0;
    QDateTime lastActivity;
};

// Клієнт драйвера DiskStat. Одна спільна копія на всю програму.
class DiskStatClient
{
public:
    static DiskStatClient &instance();

    bool connectToDriver();
    void disconnectFromDriver();
    bool isConnected() const { return m_port != nullptr; }

    // roots - кореневі шляхи томів диска, напр. {"C:/", "D:/"}
    bool getStats(const QStringList &roots, QVector<ProcIoStat> &out);
    bool resetCounters();

    QString lastError() const { return m_error; }

private:
    DiskStatClient() = default;
    ~DiskStatClient();
    Q_DISABLE_COPY(DiskStatClient)

    static QString deviceNameForRoot(const QString &root);

    using PfnConnect = HRESULT (WINAPI *)(LPCWSTR, DWORD, LPCVOID, WORD, LPSECURITY_ATTRIBUTES, HANDLE *);
    using PfnSend    = HRESULT (WINAPI *)(HANDLE, LPVOID, DWORD, LPVOID, DWORD, LPDWORD);

    HMODULE    m_lib = nullptr;
    HANDLE     m_port = nullptr;
    PfnConnect m_connect = nullptr;
    PfnSend    m_send = nullptr;
    QString    m_error;
};

#endif // DISKSTATCLIENT_H