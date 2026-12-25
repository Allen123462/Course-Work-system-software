#ifndef DRIVEROFREWRTABLE_H
#define DRIVEROFREWRTABLE_H

#include <QString>
#include <QStringList>
#include <QDateTime>
#include <QVector>

struct WriterRowUi {
    quint32 pid = 0;
    QString processName;
    quint32 writeCount = 0;
    quint64 totalBytes = 0;
    quint64 lastWriteBytes = 0;
    QDateTime lastWriteTime;
};

// Обгортка над драйвером DiskStat (minifilter). Інтерфейс для вкладки диска.
class DriverOfRewrTable
{
public:
    DriverOfRewrTable() = default;

    // roots - кореневі шляхи томів поточного диска, напр. {"C:/", "D:/"}.
    // Повертає лише процеси, які щось записували, відсортовані за обсягом запису.
    bool queryRows(const QStringList &roots,
                   QVector<WriterRowUi> &outRows,
                   quint64 *totalSystemWrites = nullptr,
                   QString *errorMsg = nullptr);

    bool resetTable(QString *errorMsg = nullptr);
};

#endif // DRIVEROFREWRTABLE_H