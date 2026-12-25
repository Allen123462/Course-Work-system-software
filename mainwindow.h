#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include "disktabdefaultpage.h"
#include <QHash>
#include <QTimer>

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;
    void UpdatePages();
    void UpdateWidgets();
    void UpdateFreeSpace();
    int getPhysicalDiscNumber(wchar_t discLetter);
    void getDiscInfo(DiscInfo *discInfo);
    void removePages(QHash<int, DiscTabDefaultPage*>&pages);


private:
    Ui::MainWindow *ui;
    QHash<int, DiscTabDefaultPage*>pages;
    QTimer *updateTimer;
};




#endif // MAINWINDOW_H
