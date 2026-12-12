#include "MdnsDiscovery.h"
#include "Protocol.h"

#include <QMetaObject>
#include <QNetworkInterface>
#include <QVariantMap>
#include <chrono>
#include <cstring>
#include <map>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Winsock2.h>
#include <Ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

// Disable harmless C warnings inside public-domain single-header mdns.h
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4244 4267 4996)
#endif
#include <mdns.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace dfl {

namespace {

struct PartialService
{
    QString instanceName;
    QString srvTargetHost;
    QString serverDisplayName;
    QString senderIp;
    int tcpPort = 0;
    int udpPort = 9001;
};

struct QueryContext
{
    std::map<QString, PartialService> byInstance;
    std::map<QString, QString> hostToIpv4;
};

QString sockaddrToIpv4(const struct sockaddr *addr)
{
    if (!addr || addr->sa_family != AF_INET) {
        return {};
    }
    const auto *in = reinterpret_cast<const struct sockaddr_in *>(addr);
    char buf[INET_ADDRSTRLEN] = {};
    if (inet_ntop(AF_INET, const_cast<in_addr *>(&in->sin_addr), buf, sizeof(buf))) {
        return QString::fromLatin1(buf);
    }
    return {};
}

QString normalizeDnsName(const char *str, size_t len)
{
    QString s = QString::fromUtf8(str, static_cast<qsizetype>(len)).trimmed();
    while (s.endsWith(QLatin1Char('.'))) {
        s.chop(1);
    }
    return s;
}

int mdnsCallback(int /*sock*/,
                 const struct sockaddr *from,
                 size_t /*addrlen*/,
                 mdns_entry_type_t entry,
                 uint16_t /*query_id*/,
                 uint16_t rtype,
                 uint16_t /*rclass*/,
                 uint32_t ttl,
                 const void *data,
                 size_t size,
                 size_t name_offset,
                 size_t /*name_length*/,
                 size_t record_offset,
                 size_t record_length,
                 void *user_data)
{
    if (entry == MDNS_ENTRYTYPE_QUESTION || ttl == 0 || !user_data) {
        return 0;
    }

    auto *ctx = static_cast<QueryContext *>(user_data);

    char nameBuf[256] = {};
    size_t nameOfsCopy = name_offset;
    mdns_string_t entryNameStr = mdns_string_extract(data, size, &nameOfsCopy, nameBuf, sizeof(nameBuf));
    const QString recordOwner = normalizeDnsName(entryNameStr.str, entryNameStr.length);
    const QString fromIp = sockaddrToIpv4(from);

    char parseBuf[256] = {};
    if (rtype == MDNS_RECORDTYPE_PTR) {
        mdns_string_t ptrStr = mdns_record_parse_ptr(
            data, size, record_offset, record_length, parseBuf, sizeof(parseBuf));
        const QString instance = normalizeDnsName(ptrStr.str, ptrStr.length);
        if (instance.contains(QStringLiteral("_dflremote._tcp"), Qt::CaseInsensitive)) {
            auto &svc = ctx->byInstance[instance];
            svc.instanceName = instance;
            if (svc.senderIp.isEmpty() && !fromIp.isEmpty()) {
                svc.senderIp = fromIp;
            }
        }
    } else if (rtype == MDNS_RECORDTYPE_SRV) {
        mdns_record_srv_t srv = mdns_record_parse_srv(
            data, size, record_offset, record_length, parseBuf, sizeof(parseBuf));
        if (recordOwner.contains(QStringLiteral("_dflremote._tcp"), Qt::CaseInsensitive)) {
            auto &svc = ctx->byInstance[recordOwner];
            svc.instanceName = recordOwner;
            svc.tcpPort = srv.port;
            svc.srvTargetHost = normalizeDnsName(srv.name.str, srv.name.length);
            if (svc.senderIp.isEmpty() && !fromIp.isEmpty()) {
                svc.senderIp = fromIp;
            }
        }
    } else if (rtype == MDNS_RECORDTYPE_TXT) {
        if (recordOwner.contains(QStringLiteral("_dflremote._tcp"), Qt::CaseInsensitive)) {
            mdns_record_txt_t txtRecords[16] = {};
            const size_t parsed = mdns_record_parse_txt(
                data, size, record_offset, record_length, txtRecords, 16);
            auto &svc = ctx->byInstance[recordOwner];
            svc.instanceName = recordOwner;
            for (size_t i = 0; i < parsed; ++i) {
                const QString key = QString::fromUtf8(
                    txtRecords[i].key.str, static_cast<qsizetype>(txtRecords[i].key.length));
                const QString val = QString::fromUtf8(
                    txtRecords[i].value.str, static_cast<qsizetype>(txtRecords[i].value.length));
                if (key == QLatin1String("udp_port")) {
                    const int p = val.toInt();
                    if (p > 0) {
                        svc.udpPort = p;
                    }
                } else if (key == QLatin1String("name")) {
                    svc.serverDisplayName = val;
                }
            }
            if (svc.senderIp.isEmpty() && !fromIp.isEmpty()) {
                svc.senderIp = fromIp;
            }
        }
    } else if (rtype == MDNS_RECORDTYPE_A) {
        struct sockaddr_in addr{};
        mdns_record_parse_a(data, size, record_offset, record_length, &addr);
        const QString ip = sockaddrToIpv4(reinterpret_cast<const struct sockaddr *>(&addr));
        if (!ip.isEmpty() && !recordOwner.isEmpty()) {
            ctx->hostToIpv4[recordOwner.toLower()] = ip;
        }
    }

    return 0;
}

} // namespace

MdnsDiscovery::MdnsDiscovery(QObject *parent)
    : QObject(parent)
{
#ifdef _WIN32
    WSADATA wsaData{};
    WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif
}

MdnsDiscovery::~MdnsDiscovery()
{
    m_abort.store(true);
    if (m_worker.joinable()) {
        m_worker.join();
    }
#ifdef _WIN32
    WSACleanup();
#endif
}

void MdnsDiscovery::startScan(int durationMs)
{
    if (m_scanning) {
        return;
    }
    if (m_worker.joinable()) {
        m_worker.join();
    }

    m_abort.store(false);
    m_scanning = true;
    emit scanningChanged();

    m_worker = std::thread(&MdnsDiscovery::runQueryWorker, this, durationMs);
}

void MdnsDiscovery::runQueryWorker(int durationMs)
{
    std::vector<int> sockets;

    // Open one ephemeral mDNS query socket per active non-loopback IPv4 interface
    // so multi-NIC machines (WSL / Hyper-V / VPN / Wi-Fi + Ethernet) always query the real LAN!
    const auto interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &iface : interfaces) {
        const auto flags = iface.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning)
            || (flags & QNetworkInterface::IsLoopBack)
            || !(flags & QNetworkInterface::CanMulticast)) {
            continue;
        }
        for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
            const QHostAddress ip = entry.ip();
            if (ip.protocol() != QAbstractSocket::IPv4Protocol || ip.isLoopback()
                || ip.isLinkLocal()) {
                continue;
            }
            struct sockaddr_in saddr{};
#ifdef __APPLE__
            saddr.sin_len = sizeof(struct sockaddr_in);
#endif
            saddr.sin_family = AF_INET;
            saddr.sin_addr.s_addr = htonl(ip.toIPv4Address());
            saddr.sin_port = 0; // Ephemeral port -> requests fast unicast reply
            const int sock = mdns_socket_open_ipv4(&saddr);
            if (sock >= 0) {
                sockets.push_back(sock);
            }
        }
    }

    // Fallback default socket
    if (sockets.empty()) {
        const int sock = mdns_socket_open_ipv4(nullptr);
        if (sock >= 0) {
            sockets.push_back(sock);
        }
    }

    alignas(4) uint8_t buffer[4096];
    QueryContext ctx;

    auto sendQueries = [&]() {
        for (int sock : sockets) {
            mdns_query_send(sock,
                            MDNS_RECORDTYPE_PTR,
                            kMdnsServiceName,
                            std::strlen(kMdnsServiceName),
                            buffer,
                            sizeof(buffer),
                            0);
        }
    };

    sendQueries();

    const auto start = std::chrono::steady_clock::now();
    bool resentOnce = false;
    std::map<QString, bool> queriedSrvForInstance;

    while (!m_abort.load() && !sockets.empty()) {
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() - start)
                                   .count();
        if (elapsedMs >= durationMs) {
            break;
        }
        if (!resentOnce && elapsedMs >= (durationMs / 2)) {
            sendQueries();
            resentOnce = true;
        }

        fd_set readfs;
        FD_ZERO(&readfs);
        int maxSock = 0;
        for (int sock : sockets) {
            FD_SET(sock, &readfs);
            if (sock >= maxSock) {
                maxSock = sock + 1;
            }
        }

        struct timeval timeout{};
        timeout.tv_sec = 0;
        timeout.tv_usec = 100000; // 100ms
        const int res = select(maxSock, &readfs, nullptr, nullptr, &timeout);
        if (res > 0) {
            for (int sock : sockets) {
                if (FD_ISSET(sock, &readfs)) {
                    mdns_query_recv(sock, buffer, sizeof(buffer), mdnsCallback, &ctx, 0);
                }
            }

            // If a PTR arrived without SRV/TXT additional records, query ANY on the instance name
            for (const auto &[inst, partial] : ctx.byInstance) {
                if (partial.tcpPort == 0 && !queriedSrvForInstance[inst]) {
                    queriedSrvForInstance[inst] = true;
                    const QByteArray instUtf8 = (inst + QLatin1Char('.')).toUtf8();
                    for (int sock : sockets) {
                        mdns_query_send(sock,
                                        MDNS_RECORDTYPE_ANY,
                                        instUtf8.constData(),
                                        static_cast<size_t>(instUtf8.size()),
                                        buffer,
                                        sizeof(buffer),
                                        0);
                    }
                }
            }
        }
    }

    for (int sock : sockets) {
        mdns_socket_close(sock);
    }

    std::vector<DiscoveredService> discovered;
    QVariantList variantList;

    for (const auto &[inst, partial] : ctx.byInstance) {
        if (partial.tcpPort <= 0) {
            continue;
        }
        // Prefer the actual UDP packet source IP that reached our LAN socket; fall back to A record
        QString ip = partial.senderIp;
        if (ip.isEmpty() && !partial.srvTargetHost.isEmpty()) {
            auto hostIt = ctx.hostToIpv4.find(partial.srvTargetHost.toLower());
            if (hostIt != ctx.hostToIpv4.end()) {
                ip = hostIt->second;
            }
        }
        if (ip.isEmpty()) {
            continue;
        }

        DiscoveredService svc;
        svc.instanceName = inst;
        svc.serverName = partial.serverDisplayName.isEmpty()
                             ? inst.section(QLatin1String("._dflremote"), 0, 0)
                             : partial.serverDisplayName;
        svc.hostAddress = ip;
        svc.tcpPort = partial.tcpPort;
        svc.udpPort = partial.udpPort;
        discovered.push_back(svc);

        QVariantMap map;
        map[QStringLiteral("name")] = svc.serverName;
        map[QStringLiteral("host")] = svc.hostAddress;
        map[QStringLiteral("tcpPort")] = svc.tcpPort;
        map[QStringLiteral("udpPort")] = svc.udpPort;
        map[QStringLiteral("display")]
            = QStringLiteral("%1 (%2:%3)").arg(svc.serverName, svc.hostAddress).arg(svc.tcpPort);
        variantList.push_back(map);
    }

    QMetaObject::invokeMethod(
        this,
        [this, d = std::move(discovered), v = std::move(variantList)]() mutable {
            m_services = std::move(d);
            m_servicesVariant = std::move(v);
            m_scanning = false;
            emit servicesChanged();
            emit scanningChanged();
        },
        Qt::QueuedConnection);
}

} // namespace dfl
