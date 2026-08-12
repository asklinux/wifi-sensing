#pragma once

#include "SensingModel.h"
#include "SensingView.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QTimer>

class QLabel;
class QComboBox;
class QProgressBar;
class QProcess;
class QPushButton;
class QSlider;
class QSpinBox;
class QTableWidget;
class QUdpSocket;

class MainWindow : public QMainWindow {
public:
    explicit MainWindow(QWidget *parent = nullptr);

private:
    QWidget *buildControlPanel();
    void startWifiScan();
    void finishWifiScan(int exitCode);
    void startWifiMonitor();
    void stopWifiMonitor();
    void readWifiMonitorOutput();
    void readCsiDatagrams();
    void readRadarDatagrams();
    void sampleLocalWifiBreathing();
    QVector<float> parseCsiDatagram(const QByteArray &datagram) const;
    QVector<float> parseNumericDatagram(const QByteArray &datagram) const;
    bool parseRadarTargetDatagram(const QByteArray &datagram, RadarTarget *target) const;
    bool parseHeartRateDatagram(const QByteArray &datagram, float *bpm, float *confidence) const;
    QVector<WifiAccessPoint> parseWifiScan(const QString &output) const;
    bool parseWifiMonitorLine(const QString &line, WifiDevice *device) const;
    QStringList splitNmcliLine(const QString &line) const;
    bool hasLocalRssiSupport() const;
    bool hasMonitorModeSupport() const;
    QString monitorInterfaceName() const;
    bool hasLocalCsiSupport() const;
    QString sensorSupportMessage(SensorSource source) const;
    QString sourceName(SensorSource source) const;
    void updateFrame();
    void updateStats(const SensorFrame &frame);
    void updateTable(const SensorFrame &frame);
    void updateSourceControls();

    SensingModel model_;
    SensingView *view_ = nullptr;
    QTimer renderTimer_;
    QTimer wifiScanTimer_;
    QTimer localBreathingTimer_;
    QProcess *wifiScanProcess_ = nullptr;
    QProcess *monitorProcess_ = nullptr;
    QUdpSocket *csiSocket_ = nullptr;
    QUdpSocket *radarSocket_ = nullptr;
    QElapsedTimer frameClock_;
    QElapsedTimer fpsClock_;
    QElapsedTimer lastCsiUdpClock_;
    QElapsedTimer lastRadarUdpClock_;

    QComboBox *sourceCombo_ = nullptr;
    QLabel *fpsLabel_ = nullptr;
    QLabel *frameLabel_ = nullptr;
    QLabel *peopleLabel_ = nullptr;
    QLabel *apLabel_ = nullptr;
    QLabel *sourceLabel_ = nullptr;
    QLabel *wifiStatusLabel_ = nullptr;
    QLabel *radarStatusLabel_ = nullptr;
    QLabel *breathingLabel_ = nullptr;
    QLabel *heartRateLabel_ = nullptr;
    QLabel *wallLabel_ = nullptr;
    QLabel *floorLabel_ = nullptr;
    QLabel *sensorSupportLabel_ = nullptr;
    QLabel *noiseLabel_ = nullptr;
    QProgressBar *activityBar_ = nullptr;
    QSpinBox *peopleSpin_ = nullptr;
    QSlider *noiseSlider_ = nullptr;
    QTableWidget *table_ = nullptr;
    QPushButton *pauseButton_ = nullptr;

    int fpsFrames_ = 0;
    float fps_ = 0.0f;
    bool paused_ = false;
};
