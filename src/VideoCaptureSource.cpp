#include "VideoCaptureSource.h"

#include <QDateTime>
#include <QFont>
#include <QImage>
#include <QMediaDevices>
#include <QPainter>
#include <QVideoFrameFormat>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace dfl {

VideoCaptureSource::VideoCaptureSource(QObject *parent)
    : QObject(parent)
{
    m_syntheticTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_syntheticTimer, &QTimer::timeout, this, &VideoCaptureSource::generateSyntheticFrame);

    connect(&m_cameraCaptureSink,
            &QVideoSink::videoFrameChanged,
            this,
            [this](const QVideoFrame &frame) {
                if (m_running && m_currentIndex > 0 && frame.isValid()) {
                    deliverFrame(frame);
                }
            });

    m_sourceNames.append(tr("Synthetic Test Pattern (Live Animated)"));
}

VideoCaptureSource::~VideoCaptureSource()
{
    stop();
}

void VideoCaptureSource::refreshDevices()
{
    m_sourceNames.clear();
    m_cameras.clear();

    m_sourceNames.append(tr("Synthetic Test Pattern (Live Animated)"));
    const auto inputs = QMediaDevices::videoInputs();
    for (const QCameraDevice &dev : inputs) {
        m_cameras.push_back(dev);
        m_sourceNames.append(dev.description());
    }

    if (m_currentIndex >= m_sourceNames.size()) {
        m_currentIndex = 0;
    }
    emit sourcesChanged();
}

void VideoCaptureSource::retranslate()
{
    if (!m_sourceNames.isEmpty()) {
        m_sourceNames[0] = tr("Synthetic Test Pattern (Live Animated)");
        emit sourcesChanged();
    }
}

void VideoCaptureSource::setPreviewSink(QVideoSink *sink)
{
    m_previewSink = sink;
}

void VideoCaptureSource::configure(int sourceIndex, int width, int height, int fps)
{
    const int clampedIdx = std::clamp(sourceIndex, 0, static_cast<int>(m_sourceNames.size()) - 1);
    const int evenW = std::max(320, width - (width % 2));
    const int evenH = std::max(240, height - (height % 2));
    const int clampedFps = std::clamp(fps, 5, 60);

    const bool wasRunning = m_running;
    if (wasRunning) {
        stop();
    }

    m_currentIndex = clampedIdx;
    m_width = evenW;
    m_height = evenH;
    m_fps = clampedFps;

    if (wasRunning) {
        start();
    }
}

void VideoCaptureSource::start()
{
    if (m_running) {
        return;
    }

    m_running = true;
    emit runningChanged();

    if (m_currentIndex == 0 || (m_currentIndex - 1) >= static_cast<int>(m_cameras.size())) {
        startSyntheticGenerator();
    } else {
        startPhysicalCamera(m_cameras[static_cast<size_t>(m_currentIndex - 1)]);
    }
}

void VideoCaptureSource::stop()
{
    if (!m_running) {
        return;
    }

    m_syntheticTimer.stop();
    if (m_camera) {
        m_camera->stop();
        m_captureSession.setCamera(nullptr);
        m_captureSession.setVideoSink(nullptr);
        m_camera.reset();
    }

    m_running = false;
    emit runningChanged();
}

void VideoCaptureSource::startSyntheticGenerator()
{
    m_syntheticFrameNo = 0;
    m_syntheticStartMs = QDateTime::currentMSecsSinceEpoch();
    const int intervalMs = std::max(1, 1000 / std::max(1, m_fps));
    m_syntheticTimer.start(intervalMs);
    generateSyntheticFrame();
}

void VideoCaptureSource::startPhysicalCamera(const QCameraDevice &device)
{
    m_camera = std::make_unique<QCamera>(device);

    // Pick closest matching camera format
    QCameraFormat bestFmt;
    int bestScore = std::numeric_limits<int>::max();
    for (const QCameraFormat &fmt : device.videoFormats()) {
        const int dw = std::abs(fmt.resolution().width() - m_width);
        const int dh = std::abs(fmt.resolution().height() - m_height);
        const int fpsPenalty = (fmt.maxFrameRate() + 0.5f >= m_fps) ? 0 : 1000;
        const int score = dw + dh + fpsPenalty;
        if (score < bestScore) {
            bestScore = score;
            bestFmt = fmt;
        }
    }
    if (!bestFmt.isNull()) {
        m_camera->setCameraFormat(bestFmt);
    }

    m_captureSession.setCamera(m_camera.get());
    m_captureSession.setVideoSink(&m_cameraCaptureSink);
    m_camera->start();
}

void VideoCaptureSource::generateSyntheticFrame()
{
    if (!m_running) {
        return;
    }

    ++m_syntheticFrameNo;
    const double t = (QDateTime::currentMSecsSinceEpoch() - m_syntheticStartMs) / 1000.0;

    QImage img(m_width, m_height, QImage::Format_RGBA8888);
    img.fill(QColor(22, 26, 36));

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Background animated grid & color bars
    const QColor barColors[6] = {
        QColor(52, 92, 168),
        QColor(46, 134, 158),
        QColor(48, 148, 106),
        QColor(156, 132, 52),
        QColor(168, 84, 64),
        QColor(118, 68, 152),
    };
    const int barW = m_width / 6;
    for (int i = 0; i < 6; ++i) {
        QRect r(i * barW, m_height / 6, (i == 5 ? m_width - i * barW : barW), m_height * 2 / 3);
        QColor c = barColors[i];
        c.setAlpha(75);
        p.fillRect(r, c);
    }

    // Animated orbiting target circle in center (great for verifying smoothness & latency!)
    const int cx = m_width / 2;
    const int cy = m_height / 2;
    const int radius = std::min(m_width, m_height) / 5;
    const int orbX = cx + static_cast<int>(std::cos(t * 2.6) * radius * 0.85);
    const int orbY = cy + static_cast<int>(std::sin(t * 2.6) * radius * 0.60);

    p.setPen(QPen(QColor(110, 140, 190, 120), 2, Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPoint(cx, cy), radius, static_cast<int>(radius * 0.72));

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(79, 140, 255));
    p.drawEllipse(QPoint(orbX, orbY), 28, 28);
    p.setBrush(QColor(240, 248, 255));
    p.drawEllipse(QPoint(orbX - 7, orbY - 7), 7, 7);

    // Center synthetic "face" silhouette so server's ROI box visibly highlights it!
    p.setPen(QPen(QColor(235, 240, 250, 210), 3));
    p.setBrush(QColor(215, 175, 145, 190));
    const int headW = std::min(m_width, m_height) / 5;
    const int headH = static_cast<int>(headW * 1.25);
    const int swayX = static_cast<int>(std::sin(t * 1.8) * 24.0);
    p.drawEllipse(QPoint(cx + swayX, cy), headW / 2, headH / 2);
    // Eyes & smile
    p.setBrush(QColor(30, 35, 45));
    p.drawEllipse(QPoint(cx + swayX - headW / 6, cy - headH / 10), 6, 6);
    p.drawEllipse(QPoint(cx + swayX + headW / 6, cy - headH / 10), 6, 6);
    p.drawArc(cx + swayX - headW / 5, cy, headW * 2 / 5, headH / 5, 200 * 16, 140 * 16);

    // Bottom info strip
    p.fillRect(QRect(0, m_height - 44, m_width, 44), QColor(14, 17, 24, 210));
    QFont font(QStringLiteral("Consolas"), 12, QFont::DemiBold);
    p.setFont(font);
    p.setPen(QColor(230, 238, 248));
    const QString info = QStringLiteral("QT LOCAL SOURCE  |  %1x%2 @ %3fps  |  Frame #%4  |  t=%5s")
                             .arg(m_width)
                             .arg(m_height)
                             .arg(m_fps)
                             .arg(m_syntheticFrameNo)
                             .arg(t, 0, 'f', 2);
    p.drawText(QRect(16, m_height - 44, m_width - 32, 44), Qt::AlignVCenter | Qt::AlignLeft, info);
    p.end();

    QVideoFrameFormat fmt(QSize(m_width, m_height), QVideoFrameFormat::Format_RGBA8888);
    QVideoFrame vf(fmt);
    if (vf.map(QVideoFrame::WriteOnly)) {
        const int dstStride = vf.bytesPerLine(0);
        const int srcStride = static_cast<int>(img.bytesPerLine());
        const int copyBytes = std::min(dstStride, srcStride);
        for (int y = 0; y < m_height; ++y) {
            std::memcpy(vf.bits(0) + y * dstStride, img.constScanLine(y), static_cast<size_t>(copyBytes));
        }
        vf.unmap();
        deliverFrame(vf);
    }
}

void VideoCaptureSource::deliverFrame(const QVideoFrame &frame)
{
    if (m_previewSink) {
        m_previewSink->setVideoFrame(frame);
    }
    emit frameCaptured(frame);
}

} // namespace dfl
