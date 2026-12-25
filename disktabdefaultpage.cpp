#include <QTimer>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QMetaObject>
#include <QThread>
#include <QDir>
#include <QPointer>
#include <QTextStream>
#include <QMessageBox>
#include <QDateTime>
#include <QDirIterator>
#include <QFileInfo>
#include <QSet>
#include <QVector>

#include "disktabdefaultpage.h"
#include "ui_disktabdefaultpage.h"
#include "discInfo.h"


DiscTabDefaultPage::DiscTabDefaultPage(QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::DiscTabDefaultPage)
{
    ui->setupUi(this);
    ui->tabWidget->tabBar()->setExpanding(true);
    speedUpdateTimer = new QTimer(this);
    writerUpdateTimer = new QTimer(this);
    connect(writerUpdateTimer, &QTimer::timeout, this, &DiscTabDefaultPage::refreshWriterTable);
    connect(speedUpdateTimer, &QTimer::timeout, this, &DiscTabDefaultPage::readDiskSpeed);
    connect(ui->startSpeedTest, &QPushButton::pressed, this, &DiscTabDefaultPage::onStartButtonClick);
    connect(ui->TestSize, &QLineEdit::editingFinished, this, &DiscTabDefaultPage::onSizeTestChanged);
    connect(ui->exportTXT, &QPushButton::clicked, this, &DiscTabDefaultPage::onExportCliocked);
    connect(ui->exportCSV, &QPushButton::clicked, this, &DiscTabDefaultPage::onExportCsvClicked);
    connect(ui->exportHTML, &QPushButton::clicked, this, &DiscTabDefaultPage::onExportHtmlClicked);
    connect(ui->ClearButton, &QPushButton::clicked, this, &DiscTabDefaultPage::onCollectOldFiles);
    connect(ui->resetWritersBtn, &QPushButton::clicked, this, &DiscTabDefaultPage::onResetWriterTableClicked);
}


DiscTabDefaultPage::~DiscTabDefaultPage()
{
    delete ui;
}

struct CandidateFile {
    QString path;
    qint64 sizeBytes = 0;
    QDateTime lastModified;
};

struct CollectOldFilesResult {
    QVector<CandidateFile> files;
    qint64 totalBytes = 0;
};

 void DiscTabDefaultPage::onCollectOldFiles()
{
     ui->ClearButton->setEnabled(false);
    ui->ClearButton->setText("Пошук...");
    const QSet<QString> extensions = {QStringLiteral("tmp"), QStringLiteral("log")};

    const QDateTime cutoff = QDateTime::currentDateTime().addYears(-1);
    const QString dirPath = QFileDialog::getExistingDirectory(
        this,
        tr("Оберіть папку для сканування"),
        discInfo.rootPath.first(),
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks
        );
    if (dirPath.isEmpty()){
        ui->ClearButton->setEnabled(true);
        ui->ClearButton->setText("Очистити");
        return;
    }
    QSet<QString> normalizedExt;
    normalizedExt.reserve(extensions.size());
    for (const QString &ext : extensions) {
        QString clean = ext.trimmed().toLower();
        if (clean.startsWith(QLatin1Char('.'))) {
            clean.remove(0, 1);
        }
        if (!clean.isEmpty()) {
            normalizedExt.insert(clean);
        }
    }

    QPointer<DiscTabDefaultPage> safeThis(this);
    QThread *thread = QThread::create([safeThis ,dirPath,cutoff, normalizedExt](){
            CollectOldFilesResult result;
        QDirIterator it(
            dirPath,
            QDir::Files | QDir::NoSymLinks | QDir::NoDotAndDotDot,
            QDirIterator::Subdirectories
            );
        while (it.hasNext()) {
            it.next();
            const QFileInfo info = it.fileInfo();

            if (!normalizedExt.isEmpty()) {
                const QString suffix = info.suffix().toLower();
                if (!normalizedExt.contains(suffix)) {
                    continue;
                }
            }

            const QDateTime modified = info.lastModified();
            if (modified.isValid() && modified < cutoff) {
                const qint64 size = info.size();
                result.files.push_back({
                    info.absoluteFilePath(),
                    size,
                    modified
                });
                result.totalBytes += size;
            }
        }
        QMetaObject::invokeMethod(safeThis, [safeThis,result]() {
            if (!safeThis) {
                return;
            }
            if (QMessageBox::question(safeThis, "Результат", "Знайдено " + QString::number(result.files.size()) + " файлів  на " + QString::number(result.totalBytes/1024.0/1024.0) + " МБ. Зберегти відомості?\n") == QMessageBox::Yes)
            {
                QString fileName = QFileDialog::getSaveFileName(safeThis, "Зберегти звіт", "RecommendedToClear.txt", "Text files (*.txt)");
                if (fileName.isEmpty()){
                    safeThis->ui->ClearButton->setEnabled(true);
                    safeThis->ui->ClearButton->setText("Очистити");
                    return;
                }
                QFile file(fileName);
                if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
                    QTextStream out(&file);
                    out << "Шлях     розмір    Модифіковано востаннє \n";
                    for (int i = 0; i < result.files.size(); i++)
                        out << result.files[i].path << "  " << result.files[i].sizeBytes/1024.0/1024.0 << "  " << result.files[i].lastModified.toString()  << "\n";

                    file.close();
                    QMessageBox::information(safeThis, "Збережено", "Файл створено тут:\n" + fileName);
                }
                else
                {
                    QMessageBox::warning(safeThis, tr("Помилка"), tr("Не вдалося зберегти звіт."));
                }
            }
            safeThis->ui->ClearButton->setEnabled(true);
            safeThis->ui->ClearButton->setText("Очистити");
        }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void DiscTabDefaultPage::onStartButtonClick()
{
    ui->startSpeedTest->setEnabled(false);
    ui->startSpeedTest->setText("Тестування");
    runSpeedTest();
}

void DiscTabDefaultPage::onExportCliocked()
{
    QString fileName = QFileDialog::getSaveFileName(this, "Зберегти звіт", "report.txt", "Text files (*.txt)");
    if (fileName.isEmpty()) return;

    QFile file(fileName);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream out(&file);

        out << ui->DiscName->text() << "\n";
        out << ui->DiscStatus->text() << "\n";
        out << ui->BusType->text() << "\n";
        out << ui->SerialNumber->text() << "\n";
        out << ui->SoftwareVersion->text() << "\n";
        out << ui->SysType->text() << "\n";
        out << "Використано: " << ui->Used->value() << "% (" << ui->UsedValue->text() << " / " << ui->BaseValue->text() << ")\n";
        out << "Читання: " << ui->speedTextResult->text() << "\n";
        out << "Запис: " << ui->speedTextResult_2->text() << "\n";
        file.close();
        QMessageBox::information(this, "Збережено", "Файл створено тут:\n" + fileName);
    }
}

void DiscTabDefaultPage::onExportCsvClicked()
{
    QString fileName = QFileDialog::getSaveFileName(this, "Зберегти звіт CSV", "report.csv", "CSV files (*.csv)");
    if (fileName.isEmpty()) return;

    QFile file(fileName);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream out(&file);
        out.setGenerateByteOrderMark(true);

        auto escapeCsv = [](QString text) {
            text.replace("\"", "\"\"");
            return "\"" + text + "\"";
        };

        out << "Назва диска;Статус;Тип шини;Серійний номер;Версія ПЗ;Файлова система;Використано (%);Зайнято;Всього;Швидкість читання;Швидкість запису\n";

        out << escapeCsv(ui->DiscName->text()) << ";"
            << escapeCsv(ui->DiscStatus->text()) << ";"
            << escapeCsv(ui->BusType->text()) << ";"
            << escapeCsv(ui->SerialNumber->text()) << ";"
            << escapeCsv(ui->SoftwareVersion->text()) << ";"
            << escapeCsv(ui->SysType->text()) << ";"
            << ui->Used->value() << "%;"
            << escapeCsv(ui->UsedValue->text()) << ";"
            << escapeCsv(ui->BaseValue->text()) << ";"
            << escapeCsv(ui->speedTextResult->text()) << ";"
            << escapeCsv(ui->speedTextResult_2->text()) << "\n";

        file.close();
        QMessageBox::information(this, "Збережено", "CSV-файл створено тут:\n" + fileName);
    }
}

void DiscTabDefaultPage::onExportHtmlClicked()
{
    QString fileName = QFileDialog::getSaveFileName(this, "Зберегти звіт HTML", "report.html", "HTML files (*.html *.htm)");
    if (fileName.isEmpty()) return;

    QFile file(fileName);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream out(&file);

        QString usedInfo = QString("%1% (%2 / %3)").arg(QString::number(ui->Used->value()), ui->UsedValue->text().toHtmlEscaped(), ui->BaseValue->text().toHtmlEscaped());

        out << "<!DOCTYPE html>\n"
            << "<html lang=\"uk\">\n"
            << "<head>\n"
            << "  <meta charset=\"UTF-8\">\n"
            << "  <title>Звіт про диск — " << ui->DiscName->text().toHtmlEscaped() << "</title>\n"
            << "  <style>\n"
            << "    body { font-family: 'Segoe UI', Tahoma, sans-serif; margin: 30px; background-color: #f9f9f9; color: #333; }\n"
            << "    h2 { color: #2c3e50; }\n"
            << "    table { border-collapse: collapse; width: 100%; max-width: 600px; background: #fff; box-shadow: 0 1px 3px rgba(0,0,0,0.1); }\n"
            << "    th, td { border: 1px solid #ddd; padding: 10px 14px; text-align: left; }\n"
            << "    th { background-color: #f2f4f8; width: 40%; color: #444; }\n"
            << "  </style>\n"
            << "</head>\n"
            << "<body>\n"
            << "  <h2>Звіт про стан та швидкість диска</h2>\n"
            << "  <table>\n"
            << "    <tr><th>Назва диска</th><td>" << ui->DiscName->text().toHtmlEscaped() << "</td></tr>\n"
            << "    <tr><th>Статус</th><td>" << ui->DiscStatus->text().toHtmlEscaped() << "</td></tr>\n"
            << "    <tr><th>Тип шини</th><td>" << ui->BusType->text().toHtmlEscaped() << "</td></tr>\n"
            << "    <tr><th>Серійний номер</th><td>" << ui->SerialNumber->text().toHtmlEscaped() << "</td></tr>\n"
            << "    <tr><th>Версія ПЗ</th><td>" << ui->SoftwareVersion->text().toHtmlEscaped() << "</td></tr>\n"
            << "    <tr><th>Файлова система</th><td>" << ui->SysType->text().toHtmlEscaped() << "</td></tr>\n"
            << "    <tr><th>Використано</th><td>" << usedInfo << "</td></tr>\n"
            << "    <tr><th>Швидкість читання</th><td>" << ui->speedTextResult->text().toHtmlEscaped() << "</td></tr>\n"
            << "    <tr><th>Швидкість запису</th><td>" << ui->speedTextResult_2->text().toHtmlEscaped() << "</td></tr>\n"
            << "  </table>\n"
            << "</body>\n"
            << "</html>\n";

        file.close();
        QMessageBox::information(this, "Збережено", "HTML-файл створено тут:\n" + fileName);
    }
}

void DiscTabDefaultPage::onSizeTestChanged(){
    bool ok = false;
    qint64 sizeMB = ui->TestSize->text().trimmed().toLongLong(&ok);
    if (ok && sizeMB > 0) {
        testSizeB = sizeMB * 1024LL * 1024LL;
    } else {
        testSizeB = 256LL * 1024LL * 1024LL;
    }
}


void DiscTabDefaultPage::runSpeedTest()
{

    const QString dirPath = QDir::toNativeSeparators(
        QDir(discInfo.rootPath[0]).filePath(QStringLiteral("DiskBenchTemp")));
    const std::wstring wDirPath = dirPath.toStdWString();
    const QString filePath = dirPath + QStringLiteral("/test_speed.tmp");
    const std::wstring wFilePath = filePath.toStdWString();
    const qint64 blockSize = 1024LL * 1024LL; // 1 МБ
    const qint64 availableBytes = static_cast<qint64>(discInfo.availableGB * 1024.0 * 1024.0 * 1024.0);
    const qint64 safeAvailableBytes = availableBytes - (1024LL * 1024LL * 1024LL);
    const qint64 desiredBytes = (safeAvailableBytes >= testSizeB)
                                    ? testSizeB
                                    : 512LL * 1024.0 * 1024.0;

    const qint64 totalBytes = (desiredBytes / blockSize) * blockSize;
    QPointer<DiscTabDefaultPage> safeThis(this);
    QThread *thread = QThread::create([ this, safeThis, wFilePath, wDirPath, totalBytes, blockSize]() {
        if (!safeThis) return;
        const bool created = CreateDirectoryW(wDirPath.c_str(), nullptr) != FALSE;
        const DWORD err = GetLastError();
        if (!created && err != ERROR_ALREADY_EXISTS)
        {
            QMetaObject::invokeMethod(this, [this]() {
                ui->speedTextResult->setText("Неможливо провести тестування");
                ui->speedTextResult_2->setText(" ");
                ui->startSpeedTest->setEnabled(true);
                ui->startSpeedTest->setText(QStringLiteral("Запустити"));

            }, Qt::QueuedConnection);
        return;
        }

        double writeMBps = 0.0;
        double readMBps = 0.0;
        QString statusText;

        void *rawBuf = VirtualAlloc(nullptr, static_cast<SIZE_T>(blockSize),
                                    MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!rawBuf) {
            statusText = QStringLiteral("Помилка виділення буфера пам'яті.");
        } else {
            std::memset(rawBuf, 0x5A, static_cast<size_t>(blockSize));

            HANDLE hWrite = CreateFileW(
                wFilePath.c_str(),
                GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr,
                CREATE_ALWAYS,
                FILE_FLAG_NO_BUFFERING | FILE_FLAG_SEQUENTIAL_SCAN,
                nullptr);

            qint64 writtenBytes = 0;
            if (hWrite == INVALID_HANDLE_VALUE) {
                statusText = QStringLiteral("Не вдалося відкрити файл на запис (код %1).").arg(GetLastError());
            } else {
                QElapsedTimer writeTimer;
                writeTimer.start();

                while (writtenBytes < totalBytes) {
                    const DWORD toWrite = static_cast<DWORD>(std::min(blockSize, totalBytes - writtenBytes));
                    DWORD bytesWritten = 0;
                    if (!WriteFile(hWrite, rawBuf, toWrite, &bytesWritten, nullptr) || bytesWritten == 0) {
                        statusText = QStringLiteral("Помилка запису (код %1).").arg(GetLastError());
                        break;
                    }
                    writtenBytes += static_cast<qint64>(bytesWritten);
                }

                const qint64 elapsedMs = std::max<qint64>(1, writeTimer.elapsed());
                if (writtenBytes > 0 && statusText.isEmpty()) {
                    const double sec = static_cast<double>(elapsedMs) / 1000.0;
                    writeMBps = (static_cast<double>(writtenBytes) / (1024.0 * 1024.0)) / sec;
                }

                CloseHandle(hWrite);
            }

            if (statusText.isEmpty() && writtenBytes > 0) {
                HANDLE hRead = CreateFileW(
                    wFilePath.c_str(),
                    GENERIC_READ,
                    FILE_SHARE_READ | FILE_SHARE_WRITE,
                    nullptr,
                    OPEN_EXISTING,
                    FILE_FLAG_NO_BUFFERING | FILE_FLAG_SEQUENTIAL_SCAN,
                    nullptr);

                if (hRead == INVALID_HANDLE_VALUE) {
                    statusText = QStringLiteral("Не вдалося відкрити файл на читання (код %1).").arg(GetLastError());
                } else {
                    QElapsedTimer readTimer;
                    readTimer.start();

                    qint64 readBytes = 0;
                    while (readBytes < writtenBytes) {
                        const DWORD toRead = static_cast<DWORD>(std::min(blockSize, writtenBytes - readBytes));
                        DWORD bytesRead = 0;
                        if (!ReadFile(hRead, rawBuf, toRead, &bytesRead, nullptr)) {
                            statusText = QStringLiteral("Помилка читання (код %1).").arg(GetLastError());
                            break;
                        }
                        if (bytesRead == 0) {
                            break;
                        }
                        readBytes += static_cast<qint64>(bytesRead);
                    }

                    const qint64 elapsedMs = std::max<qint64>(1, readTimer.elapsed());
                    if (readBytes > 0 && statusText.isEmpty()) {
                        const double sec = static_cast<double>(elapsedMs) / 1000.0;
                        readMBps = (static_cast<double>(readBytes) / (1024.0 * 1024.0)) / sec;
                    }

                    CloseHandle(hRead);
                }
            }

            DeleteFileW(wFilePath.c_str());
            RemoveDirectoryW(wDirPath.c_str());
            VirtualFree(rawBuf, 0, MEM_RELEASE);
        }

        QMetaObject::invokeMethod(this, [this, writeMBps, readMBps, statusText]() {
            if (statusText.isEmpty()) {
                ui->speedTextResult->setText(
                    QStringLiteral("Запис (без кешу): %1 МБ/с").arg(writeMBps, 0, 'f', 2));
                ui->speedTextResult_2->setText(
                    QStringLiteral("Читання (без кешу): %1 МБ/с").arg(readMBps, 0, 'f', 2));
            } else {
                ui->speedTextResult->setText(statusText);
                ui->speedTextResult_2->setText(QString());
            }
            ui->startSpeedTest->setEnabled(true);
            ui->startSpeedTest->setText(QStringLiteral("Запустити"));
        }, Qt::QueuedConnection);
    });

    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}


void  DiscTabDefaultPage::healthToText(HealthStatus status) {
    switch (status) {
    case HealthStatus::Ok:
    {
        ui->DiscStatus->setText(QStringLiteral("Стан: Добре (S.M.A.R.T. OK)"));
        ui->DiscStatus->setStyleSheet(QStringLiteral("background-color: rgba(0,255,0,100)"));
        break;
    }
    case HealthStatus::Warning:
    {
        ui->DiscStatus->setText("Стан: УВАГА / Ризик відмови");
        ui->DiscStatus->setStyleSheet(QStringLiteral("background-color: rgba(200,200,0,100)"));
        break;
    }
    default:
        ui->DiscStatus->setText("Стан: Невідомо");
        ui->DiscStatus->setStyleSheet(QStringLiteral("background-color: rgba(150,150,150,100)"));
    }
}

void DiscTabDefaultPage::setBaseValue(DiscInfo &discInfo)
{
    ui->DiscName->setText(discInfo.model);
    this->healthToText(discInfo.health);
    ui->SerialNumber->setText("Cерійний номер: " + discInfo.serial);
    ui->SoftwareVersion->setText("Версія прошивки: " + discInfo.fw);
    ui->BaseValue->setText(QStringLiteral(" з %1 Гб базового об'єму").arg(discInfo.totalGB, 0, 'f', 2));
    ui->UsedValue->setText(QStringLiteral("Доступно %1 ГБ").arg(discInfo.availableGB, 0, 'f', 2));
    ui->BusType->setText("Тип інтерфейсу та диску: " + discInfo.discType);
    double percent = (discInfo.totalGB-discInfo.availableGB) / discInfo.totalGB *100;
    ui->Used->setValue(percent);
    QString chunkColor;
    if (percent >= 90) {
        chunkColor = QStringLiteral("#e74c3c");
    } else if (percent >= 75) {
        chunkColor = QStringLiteral("#f39c12");
    } else {
        chunkColor = QStringLiteral("#2ecc71");
    }

    ui->Used->setStyleSheet(QStringLiteral(
        "QProgressBar {"
        "   border: 1px solid #555;"
        "   border-radius: 6px;"
        "   text-align: center;"
        "   background-color: #2b2b2b;"
        "   color: white;"
        "}"
        "QProgressBar::chunk {"
        "   background-color: %1;"
        "   border-radius: 5px;"
        "}"
        ).arg(chunkColor));
    QString total = "Тип файлової системи: " + discInfo.fileSystemType + "   Логічні томи: ";
     foreach(const QString &logic, discInfo.rootPath)
    {
        total += logic + " ";
     }
    ui->SysType->setText(total);
}

void DiscTabDefaultPage::initDiskSpeed(DiscInfo &info) {
    if (info.pdhReady || info.rootPath.isEmpty()) return;

    QChar letter = info.rootPath[0].at(0).toUpper();
    QString readPath = QStringLiteral("\\LogicalDisk(%1:)\\Disk Read Bytes/sec").arg(letter);
    QString writePath = QStringLiteral("\\LogicalDisk(%1:)\\Disk Write Bytes/sec").arg(letter);

    if (PdhOpenQueryW(nullptr, 0, &info.pdhQuery) == ERROR_SUCCESS) {
        bool rOk = (PdhAddEnglishCounterW(info.pdhQuery, readPath.toStdWString().c_str(), 0, &info.pdhReadCounter) == ERROR_SUCCESS);
        bool wOk = (PdhAddEnglishCounterW(info.pdhQuery, writePath.toStdWString().c_str(), 0, &info.pdhWriteCounter) == ERROR_SUCCESS);

        if (rOk && wOk) {
            PdhCollectQueryData(info.pdhQuery);
            info.pdhReady = true;
        }
    }
}

void DiscTabDefaultPage::readDiskSpeed() {
    if (!discInfo.pdhReady || !discInfo.pdhQuery) return;

    if (PdhCollectQueryData(discInfo.pdhQuery) != ERROR_SUCCESS) return;

    PDH_FMT_COUNTERVALUE rVal = {};
    PDH_FMT_COUNTERVALUE wVal = {};

    if (PdhGetFormattedCounterValue(discInfo.pdhReadCounter, PDH_FMT_DOUBLE, nullptr, &rVal) == ERROR_SUCCESS) {
        discInfo.readMBps = rVal.doubleValue / (1024.0 * 1024.0);
        ui->readMBs->setText(QStringLiteral("Читання: %1 МБ/с").arg(discInfo.readMBps, 0, 'f', 2));
    }
    if (PdhGetFormattedCounterValue(discInfo.pdhWriteCounter, PDH_FMT_DOUBLE, nullptr, &wVal) == ERROR_SUCCESS) {
        discInfo.writeMBps = wVal.doubleValue / (1024.0 * 1024.0);
        ui->writeMBs->setText(QStringLiteral("Запис: %1 МБ/с").arg(discInfo.writeMBps, 0, 'f', 2));
    }
}

void DiscTabDefaultPage::closeDiskSpeed(DiscInfo &info) {
    if (info.pdhQuery) {
        PdhCloseQuery(info.pdhQuery);
        info.pdhQuery = nullptr;
    }
    info.pdhReadCounter = nullptr;
    info.pdhWriteCounter = nullptr;
    info.pdhReady = false;
}

void DiscTabDefaultPage::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    refreshWriterTable();
    speedUpdateTimer->start(500);
    writerUpdateTimer->start(1000);
}

void DiscTabDefaultPage::hideEvent(QHideEvent *event) {
    QWidget::hideEvent(event);
    speedUpdateTimer->stop();
    writerUpdateTimer->stop();
}

void DiscTabDefaultPage::refreshWriterTable()
{
    QVector<WriterRowUi> rows;
    quint64 totalSystemWrites = 0;
    QString err;

    if (!writerDriver.queryRows(discInfo.rootPath, rows, &totalSystemWrites, &err)) {
        ui->writerStatusLabel->setText(QStringLiteral("Драйвер недоступний"));
        ui->Warn->setText(QStringLiteral("%1").arg(err));
        ui->writerTable->setRowCount(0);
        return;
    }
    ui->Warn->clear();
    ui->writerStatusLabel->setText(
        QStringLiteral("Активних процесів: %1 | Всього операцій: %2")
            .arg(rows.size())
            .arg(totalSystemWrites));

    ui->writerTable->setRowCount(rows.size());
    for (int i = 0; i < rows.size(); i++) {
        const WriterRowUi &r = rows[i];
        ui->writerTable->setItem(i, 0, new QTableWidgetItem(QString::number(r.pid)));
        ui->writerTable->setItem(i, 1, new QTableWidgetItem(r.processName));
        ui->writerTable->setItem(i, 2, new QTableWidgetItem(QString::number(r.writeCount)));
        ui->writerTable->setItem(i, 3, new QTableWidgetItem(
                                       QString::number(static_cast<double>(r.totalBytes) / 1024.0, 'f', 2)));

        const QString timeStr = r.lastWriteTime.isValid()
                                    ? r.lastWriteTime.toString(QStringLiteral("HH:mm:ss"))
                                    : QStringLiteral("-");
        ui->writerTable->setItem(i, 4, new QTableWidgetItem(timeStr));
    }
}

void DiscTabDefaultPage::onResetWriterTableClicked()
{
    QString err;
    if (!writerDriver.resetTable(&err)) {
        QMessageBox::warning(this, QStringLiteral("Помилка"),
                             QStringLiteral("Не вдалося скинути таблицю драйвера:\n%1").arg(err));
        return;
    }
    refreshWriterTable();
}