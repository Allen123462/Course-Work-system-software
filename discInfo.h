#ifndef DISCINFO_H
#define DISCINFO_H

#include <QString>
#include <QStringList>
#include <pdh.h>

enum class HealthStatus {
    Ok,
    Warning,
    Unknown
};

struct DiscInfo
{
    int PhyshicalId = -1;
    QString model;
    QString serial;
    QString fw;
    QString fileSystemType;
    QString discName;
    QStringList rootPath;
    QString discType;
    double availableGB;
    double totalGB;
    double readMBps, writeMBps;
    HealthStatus health = HealthStatus::Unknown;
    PDH_HQUERY pdhQuery = nullptr;
    PDH_HCOUNTER pdhReadCounter = nullptr;
    PDH_HCOUNTER pdhWriteCounter = nullptr;
    bool pdhReady = false;

    DiscInfo() = default;
    DiscInfo (const int PhyshicalId, const QString& model, const QString& serial, const QString& fw, const double totalGB, const double availableGB,
             const QString& fileSystemType)
        :PhyshicalId(PhyshicalId), model(model), serial(serial), fw(fw), totalGB(totalGB), availableGB(availableGB), fileSystemType(fileSystemType) {}
};

#endif // DISCINFO_H
