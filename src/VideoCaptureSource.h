#pragma once

#include <QCamera>
#include <QCameraDevice>
#include <QMediaCaptureSession>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QVideoFrame>
#include <QVideoSink>
#include <memory>
#include <vector>

namespace dfl {

class VideoCaptureSource : public QObject
{
    Q_OBJECT

public:
    explicit VideoCaptureSource(QObject *parent = nullptr);
    ~VideoCaptureSource() override;

    QStringList availableSources() const { return m_sourceNames; }
    int currentSourceIndex() const { return m_currentIndex; }
    int targetWidth() const { return m_width; }
    int targetHeight() const { return m_height; }
    int targetFps() const { return m_fps; }
    bool isRunning() const { return m_running; }

    void refreshDevices();
    void retranslate();
    void setPreviewSink(QVideoSink *sink);
    void configure(int sourceIndex, int width, int height, int fps);
    void start();
    void stop();

signals:
    void sourcesChanged();
    void runningChanged();
    void frameCaptured(const QVideoFrame &frame);

private:
    void startSyntheticGenerator();
    void startPhysicalCamera(const QCameraDevice &device);
    void generateSyntheticFrame();
    void deliverFrame(const QVideoFrame &frame);

    QStringList m_sourceNames;
    std::vector<QCameraDevice> m_cameras;
    int m_currentIndex = 0; // 0 = Synthetic Test Pattern, 1..N = m_cameras[idx - 1]
    int m_width = 1280;
    int m_height = 720;
    int m_fps = 30;
    bool m_running = false;

    QPointer<QVideoSink> m_previewSink;
    QVideoSink m_cameraCaptureSink;
    QMediaCaptureSession m_captureSession;
    std::unique_ptr<QCamera> m_camera;

    QTimer m_syntheticTimer;
    uint64_t m_syntheticFrameNo = 0;
    qint64 m_syntheticStartMs = 0;
};

} // namespace dfl
