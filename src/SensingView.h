#pragma once

#include "SensingModel.h"

#include <QElapsedTimer>
#include <QOpenGLFunctions>
#include <QOpenGLWidget>
#include <QPoint>
#include <QPointF>

class SensingView : public QOpenGLWidget, protected QOpenGLFunctions {
public:
    explicit SensingView(QWidget *parent = nullptr);

    void setFrame(const SensorFrame &frame);
    void setFps(float fps);

protected:
    void initializeGL() override;
    void resizeGL(int width, int height) override;
    void paintGL() override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    void applyCamera();
    void drawRoom();
    void drawRouter();
    void drawAccessPoint(const WifiAccessPoint &accessPoint);
    void drawWifiDevice(const WifiDevice &device);
    void drawPerson(const DetectedPerson &person);
    void drawCylinder(float radius, float height, int segments);
    void drawCircle(float radius, int segments);
    QPointF projectToScreen(float x, float y, float z, const double modelView[16], const double projection[16], const int viewport[4]) const;
    QColor confidenceColor(float confidence) const;

    SensorFrame frame_;
    QPoint lastMousePosition_;
    float yawDegrees_ = -38.0f;
    float pitchDegrees_ = 56.0f;
    float cameraDistance_ = 13.5f;
    float fps_ = 0.0f;
};
