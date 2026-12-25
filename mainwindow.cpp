#include "mainwindow.h"
#include "./ui_mainwindow.h"

#include <QStorageInfo>
#include <QHash>
#include <windows.h>
#include <wbemidl.h>
#include <comdef.h>
#include <winioctl.h>
#include <QString>

#include <QDebug>

#include "disktabdefaultpage.h"
#include "discInfo.h"

#pragma comment(lib, "wbemuuid.lib")

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    ui->setupUi(this);
    updateTimer = new QTimer(this);
    connect(updateTimer, &QTimer::timeout, this, &MainWindow::UpdateWidgets);
    updateTimer->start(2000);

}





bool checkSmartFailureWmi(const QString &instanceNamePart) {
    bool failurePredicted = false;

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool comInitialized = SUCCEEDED(hr);

    IWbemLocator *locator = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, reinterpret_cast<void **>(&locator)))) {
        IWbemServices *svc = nullptr;
        BSTR ns = SysAllocString(L"ROOT\\WMI");
        if (SUCCEEDED(locator->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc))) {
            CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                              RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);

            IEnumWbemClassObject *enumerator = nullptr;
            BSTR lang = SysAllocString(L"WQL");
            BSTR query = SysAllocString(L"SELECT InstanceName, PredictFailure FROM MSStorageDriver_FailurePredictStatus");

            if (SUCCEEDED(svc->ExecQuery(lang, query, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                                         nullptr, &enumerator))) {
                IWbemClassObject *obj = nullptr;
                ULONG ret = 0;
                while (enumerator->Next(WBEM_INFINITE, 1, &obj, &ret) == S_OK) {
                    VARIANT vName, vPred;
                    VariantInit(&vName);
                    VariantInit(&vPred);

                    if (SUCCEEDED(obj->Get(L"InstanceName", 0, &vName, nullptr, nullptr)) &&
                        SUCCEEDED(obj->Get(L"PredictFailure", 0, &vPred, nullptr, nullptr))) {
                        QString instName = QString::fromWCharArray(vName.bstrVal ? vName.bstrVal : L"");
                        if (instName.contains(instanceNamePart, Qt::CaseInsensitive) && vPred.boolVal == VARIANT_TRUE) {
                            failurePredicted = true;
                        }
                    }
                    VariantClear(&vName);
                    VariantClear(&vPred);
                    obj->Release();
                }
                enumerator->Release();
            }
            SysFreeString(lang);
            SysFreeString(query);
            svc->Release();
        }
        SysFreeString(ns);
        locator->Release();
    }

    if (comInitialized) {
        CoUninitialize();
    }
    return failurePredicted;
}

void MainWindow::getDiscInfo(DiscInfo *discInfo) {
    std::wstring path = L"\\\\.\\PhysicalDrive" + std::to_wstring(discInfo->PhyshicalId);
    HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;

    STORAGE_PROPERTY_QUERY q = { StorageDeviceProperty, PropertyStandardQuery };
    BYTE buf[2048] = {};
    DWORD bytes = 0;

    if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), buf, sizeof(buf), &bytes, nullptr)) {
        auto *d = reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR *>(buf);
        discInfo->model = QString::fromLatin1(reinterpret_cast<const char *>(buf + d->ProductIdOffset)).trimmed();
        discInfo->serial = QString::fromLatin1(reinterpret_cast<const char *>(buf + d->SerialNumberOffset)).trimmed();
        discInfo->fw = QString::fromLatin1(reinterpret_cast<const char *>(buf + d->ProductRevisionOffset)).trimmed();
        discInfo->discType = d->BusType == BusTypeNvme ? "NVMe SSD" : "";
        if (discInfo->discType == "")
        {
            switch (d->BusType) {
            case BusTypeSata:
                discInfo->discType = "SATA";
                break;
            case BusTypeUsb:
                discInfo->discType = "USB";
                break;
            default:
                discInfo->discType = "Невідомо";
                break;
            }
        }
    }
    if (discInfo->discType == "NVMe SSD")
    {
        CloseHandle(h);
        return;
    }
    STORAGE_PROPERTY_QUERY discType = {StorageDeviceSeekPenaltyProperty, PropertyStandardQuery };
    DEVICE_SEEK_PENALTY_DESCRIPTOR penalty = {};
    bytes = 0;
    if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &discType, sizeof(discType), &penalty, sizeof(penalty), &bytes, nullptr)) {
        if (bytes >= sizeof(penalty))
        {
            if (!penalty.IncursSeekPenalty)
                discInfo->discType += " SSD";
            else
                 discInfo->discType += " HDD";
        }
    }
    CloseHandle(h);

}

int MainWindow::getPhysicalDiscNumber(wchar_t discLetter) {
    std::wstring path = L"\\\\.\\";
    path += discLetter;
    path += L":";

    HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return -1;

    STORAGE_DEVICE_NUMBER sdn = {};
    DWORD bytes = 0;
    int result = -1;

    if (DeviceIoControl(h, IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0, &sdn, sizeof(sdn), &bytes, nullptr)) {
        result = static_cast<int>(sdn.DeviceNumber);
    }

    CloseHandle(h);
    return result;
}


void MainWindow::removePages(QHash<int, DiscTabDefaultPage*>&pages)
{
    int connectedDiscs = 0;
    for (const QStorageInfo &storage : QStorageInfo::mountedVolumes()) {
        if (storage.isValid() && storage.isReady()) {
            QString root = storage.rootPath();
            int diskID = getPhysicalDiscNumber(static_cast<wchar_t>(root.at(0).unicode()));
            if (diskID == -1) continue;
            if (pages.contains(diskID))
                continue;
            connectedDiscs++;
        }
    }

    if (connectedDiscs < pages.size())
    {
        QList <int> disconnectedDiscs {};
        for (DiscTabDefaultPage* page : pages)
        {
            bool discConnected = false;
            for (const QStorageInfo &storage : QStorageInfo::mountedVolumes()) {
                QString root = storage.rootPath();
                int diskID = getPhysicalDiscNumber(static_cast<wchar_t>(root.at(0).unicode()));
                if (storage.isValid() && storage.isReady()) {
                    if (page->discInfo.PhyshicalId == diskID)
                    {
                        discConnected = true;
                        break;
                    }
                }
            }
            if (discConnected == false)
                disconnectedDiscs.append(page->discInfo.PhyshicalId);
        }
        for (int i = 0; i < disconnectedDiscs.size();i++)
        {
            pages[disconnectedDiscs[i]]->closeDiskSpeed(pages[disconnectedDiscs[i]]->discInfo);
            pages[disconnectedDiscs[i]]->deleteLater();
            pages.erase(pages.find(disconnectedDiscs[i]));
        }

    }
}

void MainWindow::UpdateFreeSpace(){

    for (auto *page : std::as_const(this->pages)) {
        page->discInfo.availableGB = 0;
        for (int j = 0; j < page->discInfo.rootPath.size(); j++)
        {
            QStorageInfo storage(page->discInfo.rootPath[j]);
            page->discInfo.availableGB += storage.bytesAvailable() / (1024.0 * 1024.0 * 1024.0);
        }
        page->setBaseValue(page->discInfo);
    }

}

void MainWindow::UpdatePages()
{
    for (const QStorageInfo &storage : QStorageInfo::mountedVolumes()) {
        if (storage.isValid() && storage.isReady()) {
            QString root = storage.rootPath();
            int diskID = getPhysicalDiscNumber(static_cast<wchar_t>(root.at(0).unicode()));
            if (diskID == -1) continue;
            if (this->pages.contains(diskID))
            {
                if (!pages[diskID]->discInfo.rootPath.contains(root))
                {
                    pages[diskID]->discInfo.availableGB += storage.bytesAvailable() / (1024.0 * 1024.0 * 1024.0);
                    pages[diskID]->discInfo.totalGB += storage.bytesTotal() / (1024.0 * 1024.0 * 1024.0);
                    pages[diskID]->discInfo.rootPath.append(root);
                }
                pages[diskID]->setBaseValue(pages[diskID]->discInfo);
                continue;
            }

            DiscTabDefaultPage *newPage = new DiscTabDefaultPage(this);
            newPage->discInfo.PhyshicalId = diskID;
            getDiscInfo(&newPage->discInfo);
            newPage->discInfo.availableGB = storage.bytesAvailable() / (1024.0 * 1024.0 * 1024.0);
            newPage->discInfo.totalGB = storage.bytesTotal() / (1024.0 * 1024.0 * 1024.0);
            newPage->discInfo.fileSystemType = storage.fileSystemType();
            bool hasWarning = checkSmartFailureWmi(newPage->discInfo.model);
            newPage->discInfo.health = hasWarning ? HealthStatus::Warning : HealthStatus::Ok;
            newPage->discInfo.rootPath.append(root);
            newPage->discInfo.discName = newPage->discInfo.model + ": \"" + (storage.name().isEmpty() == false ?  storage.name() + "\"" : "Фізичний диск\"");
            newPage->setBaseValue(newPage->discInfo);
            newPage->initDiskSpeed(newPage->discInfo);
            pages.insert(diskID,newPage);
        }
    }
}


void MainWindow::UpdateWidgets()
{
    UpdatePages();
    UpdateFreeSpace();
    int prevIndex = ui->tabWidget->currentIndex();
    removePages(pages);
    ui->tabWidget->clear();

    for (DiscTabDefaultPage *page : pages)
    {
        ui->tabWidget->addTab(page, page->discInfo.discName);
    }
    ui->tabWidget->setCurrentIndex(prevIndex);
}

MainWindow::~MainWindow()
{
    delete ui;
}
