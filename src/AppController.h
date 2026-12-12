#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

class AppController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    Q_PROPERTY(QString qtVersion READ qtVersion CONSTANT)
    Q_PROPERTY(QString platformName READ platformName CONSTANT)
    Q_PROPERTY(int clickCount READ clickCount NOTIFY clickCountChanged)

public:
    explicit AppController(QObject *parent = nullptr);

    QString appVersion() const;
    QString qtVersion() const;
    QString platformName() const;
    int clickCount() const;

    Q_INVOKABLE void incrementCounter();

signals:
    void clickCountChanged();

private:
    int m_clickCount = 0;
};
