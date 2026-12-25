#ifndef DISKTABDEFAULTPAGE_H
#define DISKTABDEFAULTPAGE_H

#include <QWidget>
#include "discInfo.h"
#include "driverofrewrtable.h"

namespace Ui {
class DiscTabDefaultPage;
}

class DiscTabDefaultPage : public QWidget
{
    Q_OBJECT

public:
    explicit DiscTabDefaultPage(QWidget *parent = nullptr);
    ~DiscTabDefaultPage();
    void setBaseValue(DiscInfo &info);
    void healthToText(HealthStatus status);
    void initDiskSpeed(DiscInfo &info);
    void readDiskSpeed();
    void closeDiskSpeed(DiscInfo &info);
    void runSpeedTest();
    void showEvent(QShowEvent *event);
    void hideEvent(QHideEvent *event);
    DiscInfo discInfo;
public slots:
    void onStartButtonClick();
    void onSizeTestChanged();
    void onExportCliocked();
    void onExportCsvClicked();
    void onExportHtmlClicked();
    void onCollectOldFiles();
    void refreshWriterTable();
    void onResetWriterTableClicked();
private:
    Ui::DiscTabDefaultPage *ui;
    QTimer *speedUpdateTimer;
    QTimer *writerUpdateTimer;
    qint64 testSizeB;
    DriverOfRewrTable writerDriver;
};

#endif // DISKTABDEFAULTPAGE_H
