#include "SensingView.h"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <GL/gl.h>

#include <algorithm>
#include <cmath>

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kRoomHalfSize = 5.0f;

float stableAngleForKey(const QString &key)
{
    const uint hash = qHash(key);
    return static_cast<float>(hash % 6283U) / 1000.0f;
}

QPointF accessPointScenePosition(const WifiAccessPoint &accessPoint)
{
    const float signal = std::clamp(static_cast<float>(accessPoint.signalPercent) / 100.0f, 0.0f, 1.0f);
    const float radius = 1.2f + (1.0f - signal) * 4.0f;
    const float angle = stableAngleForKey(accessPoint.bssid);
    return QPointF(std::cos(angle) * radius, std::sin(angle) * radius);
}

float accessPointHeight(const WifiAccessPoint &accessPoint)
{
    if (accessPoint.floorLabel == QStringLiteral("Tingkat atas")) {
        return 1.35f;
    }
    if (accessPoint.floorLabel == QStringLiteral("Tingkat bawah")) {
        return 0.08f;
    }
    return 0.20f;
}

float accessPointDistanceMeters(const WifiAccessPoint &accessPoint)
{
    const QPointF position = accessPointScenePosition(accessPoint);
    const float height = accessPointHeight(accessPoint);
    return std::sqrt(static_cast<float>(position.x() * position.x() + position.y() * position.y()) + height * height);
}

QString accessPointLabel(const WifiAccessPoint &accessPoint)
{
    QString label = accessPoint.ssid.trimmed();
    if (label.isEmpty()) {
        if (accessPoint.bssid.size() >= 5) {
            label = QStringLiteral("Hidden %1").arg(accessPoint.bssid.right(5));
        } else {
            label = QStringLiteral("Hidden AP");
        }
    }

    if (accessPoint.floorLabel != QStringLiteral("Unknown")) {
        label += QStringLiteral(" | %1").arg(accessPoint.floorLabel);
    }
    return label;
}

void perspective(float fovYDegrees, float aspect, float nearPlane, float farPlane)
{
    const float top = nearPlane * std::tan(fovYDegrees * kPi / 360.0f);
    const float bottom = -top;
    const float right = top * aspect;
    const float left = -right;
    glFrustum(left, right, bottom, top, nearPlane, farPlane);
}

void drawBox(float width, float height, float depth)
{
    const float x = width * 0.5f;
    const float y = height * 0.5f;
    const float z = depth * 0.5f;

    glBegin(GL_QUADS);
    glVertex3f(-x, -y, z);
    glVertex3f(x, -y, z);
    glVertex3f(x, y, z);
    glVertex3f(-x, y, z);

    glVertex3f(-x, -y, -z);
    glVertex3f(-x, y, -z);
    glVertex3f(x, y, -z);
    glVertex3f(x, -y, -z);

    glVertex3f(-x, y, -z);
    glVertex3f(-x, y, z);
    glVertex3f(x, y, z);
    glVertex3f(x, y, -z);

    glVertex3f(-x, -y, -z);
    glVertex3f(x, -y, -z);
    glVertex3f(x, -y, z);
    glVertex3f(-x, -y, z);

    glVertex3f(x, -y, -z);
    glVertex3f(x, y, -z);
    glVertex3f(x, y, z);
    glVertex3f(x, -y, z);

    glVertex3f(-x, -y, -z);
    glVertex3f(-x, -y, z);
    glVertex3f(-x, y, z);
    glVertex3f(-x, y, -z);
    glEnd();
}
} // namespace

SensingView::SensingView(QWidget *parent)
    : QOpenGLWidget(parent)
{
    setMinimumSize(760, 520);
    setFocusPolicy(Qt::StrongFocus);
}

void SensingView::setFrame(const SensorFrame &frame)
{
    frame_ = frame;
    update();
}

void SensingView::setFps(float fps)
{
    fps_ = fps;
}

void SensingView::initializeGL()
{
    initializeOpenGLFunctions();
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glShadeModel(GL_SMOOTH);
    glClearColor(0.035f, 0.041f, 0.052f, 1.0f);
}

void SensingView::resizeGL(int width, int height)
{
    glViewport(0, 0, width, height);
}

void SensingView::paintGL()
{
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    const float aspect = height() > 0 ? static_cast<float>(width()) / static_cast<float>(height()) : 1.0f;
    perspective(48.0f, aspect, 0.1f, 80.0f);

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    applyCamera();

    drawRoom();
    drawRouter();
    for (const WifiAccessPoint &accessPoint : frame_.accessPoints) {
        drawAccessPoint(accessPoint);
    }
    for (const WifiDevice &device : frame_.wifiDevices) {
        drawWifiDevice(device);
    }
    for (const DetectedPerson &person : frame_.people) {
        drawPerson(person);
    }

    double modelView[16];
    double projectionMatrix[16];
    int viewport[4];
    glGetDoublev(GL_MODELVIEW_MATRIX, modelView);
    glGetDoublev(GL_PROJECTION_MATRIX, projectionMatrix);
    glGetIntegerv(GL_VIEWPORT, viewport);

    glDisable(GL_DEPTH_TEST);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QColor(228, 234, 242));
    painter.setFont(QFont(QStringLiteral("Sans Serif"), 10));
    painter.drawText(QPointF(16, 26), QStringLiteral("FPS %1   Frame %2   Targets %3   APs %4   Devices %5")
                                  .arg(fps_, 0, 'f', 1)
                                  .arg(frame_.frameNumber)
                                  .arg(frame_.people.size())
                                  .arg(frame_.accessPoints.size())
                                  .arg(frame_.wifiDevices.size()));
    painter.drawText(QPointF(16, 48), QStringLiteral("Mouse: drag rotate, wheel zoom"));
    if (frame_.breathingConfidence > 0.05f) {
        painter.drawText(QPointF(16, 70), QStringLiteral("Radar breathing %1 bpm")
                                      .arg(frame_.breathingBpm, 0, 'f', 1));
    }

    painter.setFont(QFont(QStringLiteral("Sans Serif"), 8, QFont::DemiBold));
    for (const WifiAccessPoint &accessPoint : frame_.accessPoints) {
        if (accessPoint.bssid.isEmpty()) {
            continue;
        }

        const QPointF apPosition = accessPointScenePosition(accessPoint);
        const QPointF screen = projectToScreen(static_cast<float>(apPosition.x()),
                                               accessPointHeight(accessPoint) + 0.34f,
                                               static_cast<float>(apPosition.y()),
                                               modelView,
                                               projectionMatrix,
                                               viewport);
        if (screen.x() < -120.0 || screen.x() > width() + 120.0 || screen.y() < -80.0 || screen.y() > height() + 80.0) {
            continue;
        }

        const QFontMetrics metrics(painter.font());
        const QString title = metrics.elidedText(accessPointLabel(accessPoint), Qt::ElideRight, 150);
        const QString detail = QStringLiteral("AP distance %1 m  %2%")
                                   .arg(accessPointDistanceMeters(accessPoint), 0, 'f', 1)
                                   .arg(accessPoint.signalPercent);
        const int textWidth = std::max(metrics.horizontalAdvance(title), metrics.horizontalAdvance(detail));
        const QRectF box(screen.x() - static_cast<double>(textWidth) * 0.5 - 7.0,
                         screen.y() - 42.0,
                         textWidth + 14.0,
                         32.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(accessPoint.active ? QColor(15, 82, 116, 215) : QColor(10, 26, 38, 190));
        painter.drawRoundedRect(box, 4.0, 4.0);
        painter.setPen(accessPoint.active ? QColor(228, 248, 255) : QColor(182, 224, 245));
        painter.drawText(QRectF(box.left() + 6.0, box.top() + 2.0, box.width() - 12.0, 14.0), Qt::AlignCenter, title);
        painter.setPen(QColor(157, 211, 236));
        painter.drawText(QRectF(box.left() + 6.0, box.top() + 16.0, box.width() - 12.0, 13.0), Qt::AlignCenter, detail);
    }

    painter.setFont(QFont(QStringLiteral("Sans Serif"), 9, QFont::DemiBold));
    for (const WifiDevice &device : frame_.wifiDevices) {
        const QPointF screen = projectToScreen(device.x, 0.42f, device.y, modelView, projectionMatrix, viewport);
        if (screen.x() < -120.0 || screen.x() > width() + 120.0 || screen.y() < -80.0 || screen.y() > height() + 80.0) {
            continue;
        }

        const QFontMetrics metrics(painter.font());
        const QString title = metrics.elidedText(device.label.isEmpty() ? device.mac : device.label, Qt::ElideMiddle, 142);
        const QString detail = QStringLiteral("%1  %2 m  %3 dBm")
                                   .arg(device.frameType)
                                   .arg(device.distanceMeters, 0, 'f', 1)
                                   .arg(device.signalDbm);
        const int textWidth = std::max(metrics.horizontalAdvance(title), metrics.horizontalAdvance(detail));
        const QRectF box(screen.x() - static_cast<double>(textWidth) * 0.5 - 7.0,
                         screen.y() - 44.0,
                         textWidth + 14.0,
                         34.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(68, 38, 112, 210));
        painter.drawRoundedRect(box, 4.0, 4.0);
        painter.setPen(QColor(240, 226, 255));
        painter.drawText(QRectF(box.left() + 6.0, box.top() + 3.0, box.width() - 12.0, 15.0), Qt::AlignCenter, title);
        painter.setPen(QColor(202, 170, 235));
        painter.drawText(QRectF(box.left() + 6.0, box.top() + 18.0, box.width() - 12.0, 13.0), Qt::AlignCenter, detail);
    }

    for (const DetectedPerson &person : frame_.people) {
        const float targetHeight = std::max(0.08f, person.verticalMeters + 0.08f);
        const QPointF screen = projectToScreen(person.x, targetHeight, person.y, modelView, projectionMatrix, viewport);
        if (screen.x() < -80.0 || screen.x() > width() + 80.0 || screen.y() < -80.0 || screen.y() > height() + 80.0) {
            continue;
        }

        QString text = QStringLiteral("%1 m").arg(person.distanceMeters, 0, 'f', 2);
        if (person.floorConfidence > 0.05f && person.floorLabel != QStringLiteral("Unknown")) {
            text += QStringLiteral("  %1").arg(person.floorLabel);
        }
        if (person.heartRateConfidence > 0.05f) {
            text += QStringLiteral("  HR %1").arg(person.heartRateBpm, 0, 'f', 0);
        }
        const QFontMetrics metrics(painter.font());
        const QRectF box(screen.x() - metrics.horizontalAdvance(text) * 0.5 - 6.0,
                         screen.y() - 10.0,
                         metrics.horizontalAdvance(text) + 12.0,
                         18.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(10, 14, 18, 185));
        painter.drawRoundedRect(box, 4.0, 4.0);
        painter.setPen(QColor(238, 244, 250));
        painter.drawText(box, Qt::AlignCenter, text);
    }
    painter.end();
    glEnable(GL_DEPTH_TEST);
}

void SensingView::mousePressEvent(QMouseEvent *event)
{
    lastMousePosition_ = event->pos();
}

void SensingView::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint delta = event->pos() - lastMousePosition_;
    lastMousePosition_ = event->pos();

    if (event->buttons() & Qt::LeftButton) {
        yawDegrees_ += static_cast<float>(delta.x()) * 0.35f;
        pitchDegrees_ = std::clamp(pitchDegrees_ + static_cast<float>(delta.y()) * 0.28f, 18.0f, 78.0f);
        update();
    }
}

void SensingView::wheelEvent(QWheelEvent *event)
{
    const float steps = static_cast<float>(event->angleDelta().y()) / 120.0f;
    cameraDistance_ = std::clamp(cameraDistance_ - steps * 0.75f, 7.0f, 24.0f);
    update();
}

void SensingView::applyCamera()
{
    glTranslatef(0.0f, -1.1f, -cameraDistance_);
    glRotatef(pitchDegrees_, 1.0f, 0.0f, 0.0f);
    glRotatef(yawDegrees_, 0.0f, 1.0f, 0.0f);
}

void SensingView::drawRoom()
{
    glLineWidth(1.0f);
    glColor4f(0.23f, 0.28f, 0.34f, 0.95f);
    glBegin(GL_LINES);
    for (int i = -5; i <= 5; ++i) {
        glVertex3f(static_cast<float>(i), 0.0f, -kRoomHalfSize);
        glVertex3f(static_cast<float>(i), 0.0f, kRoomHalfSize);
        glVertex3f(-kRoomHalfSize, 0.0f, static_cast<float>(i));
        glVertex3f(kRoomHalfSize, 0.0f, static_cast<float>(i));
    }
    glEnd();

    glLineWidth(2.0f);
    glBegin(GL_LINES);
    glColor4f(0.88f, 0.22f, 0.25f, 0.95f);
    glVertex3f(-kRoomHalfSize, 0.02f, 0.0f);
    glVertex3f(kRoomHalfSize, 0.02f, 0.0f);
    glColor4f(0.20f, 0.58f, 0.94f, 0.95f);
    glVertex3f(0.0f, 0.02f, -kRoomHalfSize);
    glVertex3f(0.0f, 0.02f, kRoomHalfSize);
    glEnd();

    glLineWidth(3.0f);
    glColor4f(0.54f, 0.62f, 0.70f, 0.8f);
    glBegin(GL_LINE_LOOP);
    glVertex3f(-kRoomHalfSize, 0.01f, -kRoomHalfSize);
    glVertex3f(kRoomHalfSize, 0.01f, -kRoomHalfSize);
    glVertex3f(kRoomHalfSize, 0.01f, kRoomHalfSize);
    glVertex3f(-kRoomHalfSize, 0.01f, kRoomHalfSize);
    glEnd();
}

void SensingView::drawRouter()
{
    glPushMatrix();
    glTranslatef(0.0f, 0.2f, 0.0f);
    glColor4f(0.92f, 0.92f, 0.86f, 1.0f);
    drawBox(0.72f, 0.18f, 0.48f);

    glColor4f(0.16f, 0.85f, 0.70f, 0.35f);
    for (int i = 1; i <= 4; ++i) {
        glPushMatrix();
        glTranslatef(0.0f, -0.18f + static_cast<float>(i) * 0.018f, 0.0f);
        drawCircle(static_cast<float>(i) * 1.05f, 96);
        glPopMatrix();
    }
    glPopMatrix();
}

void SensingView::drawAccessPoint(const WifiAccessPoint &accessPoint)
{
    if (accessPoint.bssid.isEmpty()) {
        return;
    }

    const float signal = std::clamp(static_cast<float>(accessPoint.signalPercent) / 100.0f, 0.0f, 1.0f);
    const QPointF position = accessPointScenePosition(accessPoint);
    const float x = static_cast<float>(position.x());
    const float z = static_cast<float>(position.y());
    const float height = accessPointHeight(accessPoint);

    glPushMatrix();
    if (height > 0.25f) {
        glLineWidth(1.5f);
        glColor4f(0.20f, 0.72f, 0.96f, 0.34f);
        glBegin(GL_LINES);
        glVertex3f(x, 0.03f, z);
        glVertex3f(x, height, z);
        glEnd();
    }

    glTranslatef(x, height, z);
    glColor4f(accessPoint.active ? 0.20f : 0.45f, accessPoint.active ? 0.72f : 0.56f, 0.96f, 0.92f);
    drawBox(0.28f, 0.10f + signal * 0.24f, 0.28f);

    glColor4f(0.20f, 0.72f, 0.96f, 0.22f);
    drawCircle(0.35f + signal * 0.45f, 48);
    glPopMatrix();
}

void SensingView::drawWifiDevice(const WifiDevice &device)
{
    if (device.mac.isEmpty()) {
        return;
    }

    glPushMatrix();
    glTranslatef(device.x, 0.08f, device.y);
    glColor4f(0.72f, 0.38f, 0.96f, 0.95f);
    drawBox(0.24f, 0.18f + device.confidence * 0.18f, 0.24f);

    glColor4f(0.72f, 0.38f, 0.96f, 0.24f);
    drawCircle(0.28f + device.confidence * 0.42f, 48);
    glPopMatrix();
}

void SensingView::drawPerson(const DetectedPerson &person)
{
    const QColor color = confidenceColor(person.confidence);
    const float r = static_cast<float>(color.redF());
    const float g = static_cast<float>(color.greenF());
    const float b = static_cast<float>(color.blueF());

    glPushMatrix();
    glTranslatef(person.x, person.verticalMeters, person.y);

    glColor4f(r, g, b, 0.18f);
    drawCircle(0.38f + person.confidence * 0.55f, 64);

    float bodyRadius = 0.18f;
    if (person.bodyShape.contains(QStringLiteral("wide"), Qt::CaseInsensitive)
        || person.bodyShape == QStringLiteral("Large")
        || person.bodyShape == QStringLiteral("Standing-large")) {
        bodyRadius = 0.26f;
    } else if (person.bodyShape == QStringLiteral("Small")
               || person.bodyShape == QStringLiteral("Lying-narrow")) {
        bodyRadius = 0.14f;
    }

    glColor4f(r, g, b, 0.95f);
    if (person.posture == QStringLiteral("Lying") || person.posture == QStringLiteral("Sleeping")) {
        glTranslatef(-0.65f, 0.20f, 0.0f);
        glRotatef(90.0f, 0.0f, 0.0f, 1.0f);
        drawCylinder(bodyRadius, 1.35f, 28);
        glTranslatef(0.0f, 1.48f, 0.0f);
        glColor4f(0.95f, 0.95f, 0.90f, 1.0f);
        drawCylinder(bodyRadius + 0.06f, 0.24f, 28);
    } else {
        float bodyHeight = person.posture == QStringLiteral("Sitting") ? 0.92f : 1.55f;
        if (person.bodyShape == QStringLiteral("Small")) {
            bodyHeight *= 0.82f;
        } else if (person.bodyShape == QStringLiteral("Standing-tall") || person.bodyShape == QStringLiteral("Standing-large")) {
            bodyHeight *= 1.12f;
        }
        glTranslatef(0.0f, 0.08f, 0.0f);
        drawCylinder(bodyRadius, bodyHeight, 28);

        glTranslatef(0.0f, bodyHeight + 0.13f, 0.0f);
        glColor4f(0.95f, 0.95f, 0.90f, 1.0f);
        drawCylinder(bodyRadius + 0.06f, 0.24f, 28);
    }

    glPopMatrix();
}

void SensingView::drawCylinder(float radius, float height, int segments)
{
    glBegin(GL_QUAD_STRIP);
    for (int i = 0; i <= segments; ++i) {
        const float angle = static_cast<float>(i) / static_cast<float>(segments) * 2.0f * kPi;
        const float x = std::cos(angle) * radius;
        const float z = std::sin(angle) * radius;
        glVertex3f(x, 0.0f, z);
        glVertex3f(x, height, z);
    }
    glEnd();

    glBegin(GL_TRIANGLE_FAN);
    glVertex3f(0.0f, height, 0.0f);
    for (int i = 0; i <= segments; ++i) {
        const float angle = static_cast<float>(i) / static_cast<float>(segments) * 2.0f * kPi;
        glVertex3f(std::cos(angle) * radius, height, std::sin(angle) * radius);
    }
    glEnd();
}

void SensingView::drawCircle(float radius, int segments)
{
    glBegin(GL_LINE_LOOP);
    for (int i = 0; i < segments; ++i) {
        const float angle = static_cast<float>(i) / static_cast<float>(segments) * 2.0f * kPi;
        glVertex3f(std::cos(angle) * radius, 0.0f, std::sin(angle) * radius);
    }
    glEnd();
}

QPointF SensingView::projectToScreen(float x, float y, float z, const double modelView[16], const double projection[16], const int viewport[4]) const
{
    const double in[4] = {x, y, z, 1.0};
    double eye[4] = {0.0, 0.0, 0.0, 0.0};
    double clip[4] = {0.0, 0.0, 0.0, 0.0};

    for (int row = 0; row < 4; ++row) {
        eye[row] = modelView[row] * in[0]
            + modelView[4 + row] * in[1]
            + modelView[8 + row] * in[2]
            + modelView[12 + row] * in[3];
    }
    for (int row = 0; row < 4; ++row) {
        clip[row] = projection[row] * eye[0]
            + projection[4 + row] * eye[1]
            + projection[8 + row] * eye[2]
            + projection[12 + row] * eye[3];
    }

    if (std::abs(clip[3]) < 0.000001) {
        return QPointF(-10000.0, -10000.0);
    }

    const double ndcX = clip[0] / clip[3];
    const double ndcY = clip[1] / clip[3];
    const double screenX = viewport[0] + (ndcX + 1.0) * static_cast<double>(viewport[2]) * 0.5;
    const double screenY = viewport[1] + (1.0 - ndcY) * static_cast<double>(viewport[3]) * 0.5;
    return QPointF(screenX, screenY);
}

QColor SensingView::confidenceColor(float confidence) const
{
    confidence = std::clamp(confidence, 0.0f, 1.0f);
    if (confidence < 0.45f) {
        return QColor::fromRgbF(0.95f, 0.60f, 0.18f);
    }
    if (confidence < 0.72f) {
        return QColor::fromRgbF(0.98f, 0.86f, 0.28f);
    }
    return QColor::fromRgbF(0.18f, 0.86f, 0.68f);
}
