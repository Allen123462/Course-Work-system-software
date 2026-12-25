#include "driverofrewrtable.h"
#include "diskstatclient.h"

#include <algorithm>
#include <climits>

bool DriverOfRewrTable::queryRows(const QStringList &roots,
                                  QVector<WriterRowUi> &outRows,
                                  quint64 *totalSystemWrites,
                                  QString *errorMsg)
{
    outRows.clear();
    if (totalSystemWrites) *totalSystemWrites = 0;

    DiskStatClient &drv = DiskStatClient::instance();
    if (!drv.isConnected() && !drv.connectToDriver()) {
        if (errorMsg) *errorMsg = drv.lastError();
        return false;
    }

    QVector<ProcIoStat> stats;
    if (!drv.getStats(roots, stats)) {
        if (errorMsg) *errorMsg = drv.lastError();
        return false;
    }

    quint64 total = 0;
    for (const ProcIoStat &s : std::as_const(stats)) {
        if (s.writeOps == 0) continue;          // у таблиці лише ті, хто писав

        WriterRowUi row;
        row.pid = s.pid;
        row.processName = s.name;
        row.writeCount = static_cast<quint32>(qMin<quint64>(s.writeOps, UINT_MAX));
        row.totalBytes = s.writeBytes;
        row.lastWriteBytes = 0;
        row.lastWriteTime = s.lastActivity;
        outRows.push_back(row);
        total += s.writeOps;
    }

    std::sort(outRows.begin(), outRows.end(),
              [](const WriterRowUi &a, const WriterRowUi &b) { return a.totalBytes > b.totalBytes; });

    if (totalSystemWrites) *totalSystemWrites = total;
    return true;
}

bool DriverOfRewrTable::resetTable(QString *errorMsg)
{
    DiskStatClient &drv = DiskStatClient::instance();
    if (!drv.isConnected() && !drv.connectToDriver()) {
        if (errorMsg) *errorMsg = drv.lastError();
        return false;
    }
    if (!drv.resetCounters()) {
        if (errorMsg) *errorMsg = QStringLiteral("Драйвер не прийняв команду скидання");
        return false;
    }
    return true;
}