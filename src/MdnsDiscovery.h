#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <atomic>
#include <thread>
#include <vector>

namespace dfl {

struct DiscoveredService
{
    QString instanceName;
    QString serverName;
    QString hostAddress;
    int tcpPort = 9000;
    int udpPort = 9001;
};

class MdnsDiscovery : public QObject
{
    Q_OBJECT

public:
    explicit MdnsDiscovery(QObject *parent = nullptr);
    ~MdnsDiscovery() override;

    QVariantList servicesVariant() const { return m_servicesVariant; }
    const std::vector<DiscoveredService> &services() const { return m_services; }
    bool isScanning() const { return m_scanning; }

    void startScan(int durationMs = 1500);

signals:
    void servicesChanged();
    void scanningChanged();

private:
    void runQueryWorker(int durationMs);

    std::vector<DiscoveredService> m_services;
    QVariantList m_servicesVariant;
    bool m_scanning = false;
    std::atomic<bool> m_abort{false};
    std::thread m_worker;
};

} // namespace dfl
