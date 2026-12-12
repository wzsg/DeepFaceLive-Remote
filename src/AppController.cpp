#include "AppController.h"

#include <QSysInfo>

AppController::AppController(QObject *parent)
    : QObject(parent)
{
}

QString AppController::appVersion() const
{
#ifdef APP_VERSION
    return QStringLiteral(APP_VERSION);
#else
    return QStringLiteral("0.1.0");
#endif
}

QString AppController::qtVersion() const
{
    return QString::fromLatin1(qVersion());
}

QString AppController::platformName() const
{
    return QSysInfo::prettyProductName();
}

int AppController::clickCount() const
{
    return m_clickCount;
}

void AppController::incrementCounter()
{
    ++m_clickCount;
    emit clickCountChanged();
}
