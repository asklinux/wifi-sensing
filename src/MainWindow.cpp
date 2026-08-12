#include "MainWindow.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFormLayout>
#include <QFile>
#include <QFileInfo>
#include <QGroupBox>
#include <QHeaderView>
#include <QHostAddress>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextStream>
#include <QUdpSocket>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("Human Sensing Rada"));
    resize(1180, 720);

    view_ = new SensingView(this);
    QWidget *controls = buildControlPanel();

    auto *splitter = new QSplitter(Qt::Horizontal, this);
    splitter->addWidget(view_);
    splitter->addWidget(controls);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 0);
    splitter->setSizes({860, 320});
    setCentralWidget(splitter);

    qApp->setStyleSheet(QStringLiteral(
        "QMainWindow, QWidget { background: #11151b; color: #e6edf3; }"
        "QGroupBox { border: 1px solid #2f3946; border-radius: 6px; margin-top: 10px; padding: 10px 8px 8px 8px; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; color: #b9c4d0; }"
        "QPushButton { background: #244f74; border: 1px solid #3b78a6; border-radius: 5px; padding: 7px 10px; }"
        "QPushButton:hover { background: #2e638f; }"
        "QPushButton:pressed { background: #1d405e; }"
        "QSpinBox, QSlider, QTableWidget { background: #161d25; color: #e6edf3; border: 1px solid #303b48; }"
        "QHeaderView::section { background: #202936; color: #dbe4ee; border: 0; padding: 5px; }"
        "QProgressBar { border: 1px solid #303b48; border-radius: 4px; text-align: center; background: #161d25; }"
        "QProgressBar::chunk { background: #2ab28d; border-radius: 3px; }"));

    frameClock_.start();
    fpsClock_.start();

    wifiScanProcess_ = new QProcess(this);
    connect(wifiScanProcess_, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, [this](int exitCode, QProcess::ExitStatus) { finishWifiScan(exitCode); });
    connect(&wifiScanTimer_, &QTimer::timeout, this, [this]() { startWifiScan(); });
    wifiScanTimer_.start(2500);

    monitorProcess_ = new QProcess(this);
    monitorProcess_->setProcessChannelMode(QProcess::MergedChannels);
    connect(monitorProcess_, &QProcess::readyReadStandardOutput, this, [this]() { readWifiMonitorOutput(); });
    connect(monitorProcess_, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, [this](int, QProcess::ExitStatus) {
        if (model_.source() == SensorSource::WifiMonitor) {
            model_.updateWifiAccessPoints({}, QStringLiteral("Wi-Fi monitor stopped. Check permission/interface."));
        }
    });

    csiSocket_ = new QUdpSocket(this);
    connect(csiSocket_, &QUdpSocket::readyRead, this, [this]() { readCsiDatagrams(); });
    if (!csiSocket_->bind(QHostAddress::AnyIPv4, 5500, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        model_.updateCsiAmplitudes({}, QStringLiteral("CSI UDP bind failed on port 5500"));
    }

    radarSocket_ = new QUdpSocket(this);
    connect(radarSocket_, &QUdpSocket::readyRead, this, [this]() { readRadarDatagrams(); });
    if (!radarSocket_->bind(QHostAddress::AnyIPv4, 5600, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        model_.updateRadarSamples({}, QStringLiteral("Radar UDP bind failed on port 5600"));
    }

    connect(&localBreathingTimer_, &QTimer::timeout, this, [this]() { sampleLocalWifiBreathing(); });
    localBreathingTimer_.start(50);

    connect(&renderTimer_, &QTimer::timeout, this, [this]() { updateFrame(); });
    renderTimer_.start(16);
    startWifiScan();
}

QWidget *MainWindow::buildControlPanel()
{
    auto *panel = new QWidget(this);
    panel->setMinimumWidth(310);
    panel->setMaximumWidth(390);

    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(10);

    auto *statusGroup = new QGroupBox(QStringLiteral("Status"), panel);
    auto *statusLayout = new QFormLayout(statusGroup);
    fpsLabel_ = new QLabel(QStringLiteral("0.0"), statusGroup);
    frameLabel_ = new QLabel(QStringLiteral("0"), statusGroup);
    peopleLabel_ = new QLabel(QStringLiteral("0"), statusGroup);
    apLabel_ = new QLabel(QStringLiteral("0"), statusGroup);
    sourceLabel_ = new QLabel(QStringLiteral("Real Wi-Fi RSSI"), statusGroup);
    wifiStatusLabel_ = new QLabel(QStringLiteral("Waiting for scan"), statusGroup);
    wifiStatusLabel_->setWordWrap(true);
    radarStatusLabel_ = new QLabel(QStringLiteral("Radar UDP: waiting on port 5600"), statusGroup);
    radarStatusLabel_->setWordWrap(true);
    breathingLabel_ = new QLabel(QStringLiteral("-"), statusGroup);
    heartRateLabel_ = new QLabel(QStringLiteral("-"), statusGroup);
    wallLabel_ = new QLabel(QStringLiteral("-"), statusGroup);
    wallLabel_->setWordWrap(true);
    floorLabel_ = new QLabel(QStringLiteral("-"), statusGroup);
    floorLabel_->setWordWrap(true);
    noiseLabel_ = new QLabel(QStringLiteral("18%"), statusGroup);
    activityBar_ = new QProgressBar(statusGroup);
    activityBar_->setRange(0, 100);
    activityBar_->setValue(0);
    statusLayout->addRow(QStringLiteral("Source"), sourceLabel_);
    statusLayout->addRow(QStringLiteral("FPS"), fpsLabel_);
    statusLayout->addRow(QStringLiteral("Frame"), frameLabel_);
    statusLayout->addRow(QStringLiteral("Movement"), peopleLabel_);
    statusLayout->addRow(QStringLiteral("APs"), apLabel_);
    statusLayout->addRow(QStringLiteral("Breathing"), breathingLabel_);
    statusLayout->addRow(QStringLiteral("Heart"), heartRateLabel_);
    statusLayout->addRow(QStringLiteral("Wall"), wallLabel_);
    statusLayout->addRow(QStringLiteral("Floor"), floorLabel_);
    statusLayout->addRow(QStringLiteral("Sensitivity"), noiseLabel_);
    statusLayout->addRow(QStringLiteral("Activity"), activityBar_);
    statusLayout->addRow(QStringLiteral("Wi-Fi"), wifiStatusLabel_);
    statusLayout->addRow(QStringLiteral("Radar"), radarStatusLabel_);
    layout->addWidget(statusGroup);

    auto *controlGroup = new QGroupBox(QStringLiteral("Sensor Input"), panel);
    auto *controlLayout = new QFormLayout(controlGroup);
    sourceCombo_ = new QComboBox(controlGroup);
    sourceCombo_->addItem(QStringLiteral("RSSI"), static_cast<int>(SensorSource::RealWifiRssi));
    sourceCombo_->addItem(QStringLiteral("Wi-Fi Devices"), static_cast<int>(SensorSource::WifiMonitor));
    sourceCombo_->addItem(QStringLiteral("CSI"), static_cast<int>(SensorSource::CsiUdp));
    sourceCombo_->addItem(QStringLiteral("mmWave Radar"), static_cast<int>(SensorSource::MmWaveRadar));
    sourceCombo_->addItem(QStringLiteral("Simulation"), static_cast<int>(SensorSource::Simulation));
    peopleSpin_ = new QSpinBox(controlGroup);
    peopleSpin_->setRange(0, std::numeric_limits<int>::max());
    peopleSpin_->setValue(model_.personCount());
    noiseSlider_ = new QSlider(Qt::Horizontal, controlGroup);
    noiseSlider_->setRange(0, 100);
    noiseSlider_->setValue(static_cast<int>(model_.noiseLevel() * 100.0f));
    pauseButton_ = new QPushButton(QStringLiteral("Pause"), controlGroup);
    auto *resetButton = new QPushButton(QStringLiteral("Reset"), controlGroup);
    sensorSupportLabel_ = new QLabel(controlGroup);
    sensorSupportLabel_->setWordWrap(true);
    sensorSupportLabel_->setStyleSheet(QStringLiteral("color: #aab6c3;"));
    controlLayout->addRow(QStringLiteral("Type"), sourceCombo_);
    controlLayout->addRow(QStringLiteral("People"), peopleSpin_);
    controlLayout->addRow(QStringLiteral("Sensitivity"), noiseSlider_);
    controlLayout->addRow(pauseButton_, resetButton);
    controlLayout->addRow(QStringLiteral("Support"), sensorSupportLabel_);
    layout->addWidget(controlGroup);

    table_ = new QTableWidget(panel);
    table_->setColumnCount(11);
    table_->setHorizontalHeaderLabels({
        QStringLiteral("Target"),
        QStringLiteral("Floor"),
        QStringLiteral("Posture"),
        QStringLiteral("Shape"),
        QStringLiteral("Breath"),
        QStringLiteral("Heart"),
        QStringLiteral("Dist"),
        QStringLiteral("X"),
        QStringLiteral("Y"),
        QStringLiteral("Conf"),
        QStringLiteral("dBm"),
    });
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->verticalHeader()->setVisible(false);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    table_->setAlternatingRowColors(true);
    layout->addWidget(table_, 1);

    connect(sourceCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this]() {
        const auto source = static_cast<SensorSource>(sourceCombo_->currentData().toInt());
        model_.setSource(source);
        updateSourceControls();
        if (source == SensorSource::RealWifiRssi) {
            stopWifiMonitor();
            startWifiScan();
        } else if (source == SensorSource::WifiMonitor) {
            startWifiMonitor();
        } else {
            stopWifiMonitor();
        }
        const QString supportMessage = sensorSupportMessage(source);
        sensorSupportLabel_->setText(supportMessage);
        if (!supportMessage.startsWith(QStringLiteral("Supported")) && source != SensorSource::Simulation) {
            QMessageBox::warning(this, QStringLiteral("Sensor not supported"), supportMessage);
        }
    });
    connect(peopleSpin_, qOverload<int>(&QSpinBox::valueChanged), this, [this](int value) {
        model_.setPersonCount(value);
    });
    connect(noiseSlider_, &QSlider::valueChanged, this, [this](int value) {
        model_.setNoiseLevel(static_cast<float>(value) / 100.0f);
        noiseLabel_->setText(QStringLiteral("%1%").arg(value));
    });
    connect(pauseButton_, &QPushButton::clicked, this, [this]() {
        paused_ = !paused_;
        pauseButton_->setText(paused_ ? QStringLiteral("Resume") : QStringLiteral("Pause"));
    });
    connect(resetButton, &QPushButton::clicked, this, [this]() {
        model_.reset();
        frameClock_.restart();
    });

    updateSourceControls();
    return panel;
}

void MainWindow::startWifiScan()
{
    if (model_.source() != SensorSource::RealWifiRssi || !wifiScanProcess_) {
        return;
    }
    if (wifiScanProcess_->state() != QProcess::NotRunning) {
        return;
    }

    wifiStatusLabel_->setText(QStringLiteral("Scanning..."));
    wifiScanProcess_->start(QStringLiteral("nmcli"), {
        QStringLiteral("-t"),
        QStringLiteral("-f"),
        QStringLiteral("IN-USE,BSSID,SSID,SIGNAL,FREQ"),
        QStringLiteral("dev"),
        QStringLiteral("wifi"),
        QStringLiteral("list"),
        QStringLiteral("--rescan"),
        QStringLiteral("yes"),
    });
}

void MainWindow::finishWifiScan(int exitCode)
{
    const QString stdoutText = QString::fromUtf8(wifiScanProcess_->readAllStandardOutput());
    const QString stderrText = QString::fromUtf8(wifiScanProcess_->readAllStandardError()).trimmed();

    if (exitCode != 0) {
        model_.updateWifiAccessPoints({}, stderrText.isEmpty() ? QStringLiteral("nmcli scan failed") : stderrText);
        return;
    }

    const QVector<WifiAccessPoint> aps = parseWifiScan(stdoutText);
    model_.updateWifiAccessPoints(
        aps,
        aps.isEmpty() ? QStringLiteral("No Wi-Fi AP found") : QStringLiteral("%1 APs scanned").arg(aps.size()));
}

void MainWindow::startWifiMonitor()
{
    if (!monitorProcess_ || model_.source() != SensorSource::WifiMonitor) {
        return;
    }
    if (monitorProcess_->state() != QProcess::NotRunning) {
        return;
    }

    const QString monitorIface = monitorInterfaceName();
    if (monitorIface.isEmpty()) {
        const QString message = hasMonitorModeSupport()
            ? QStringLiteral("Monitor supported, but no monitor interface is active. Setup: sudo iw dev <wifi-iface> interface add wifi-sensing-mon type monitor && sudo ip link set wifi-sensing-mon up")
            : QStringLiteral("Not supported: this Wi-Fi card/driver does not report monitor mode.");
        model_.updateWifiAccessPoints({}, message);
        return;
    }

    const QFileInfo tcpdump(QStringLiteral("/usr/bin/tcpdump"));
    if (!tcpdump.exists()) {
        model_.updateWifiAccessPoints({}, QStringLiteral("Wi-Fi monitor needs tcpdump installed."));
        return;
    }

    model_.updateWifiAccessPoints({}, QStringLiteral("Wi-Fi monitor listening on %1").arg(monitorIface));
    monitorProcess_->start(QStringLiteral("tcpdump"), {
        QStringLiteral("-l"),
        QStringLiteral("-I"),
        QStringLiteral("-e"),
        QStringLiteral("-n"),
        QStringLiteral("-i"),
        monitorIface,
    });
}

void MainWindow::stopWifiMonitor()
{
    if (!monitorProcess_ || monitorProcess_->state() == QProcess::NotRunning) {
        return;
    }

    monitorProcess_->terminate();
    if (!monitorProcess_->waitForFinished(800)) {
        monitorProcess_->kill();
    }
}

void MainWindow::readWifiMonitorOutput()
{
    if (!monitorProcess_) {
        return;
    }

    const QString output = QString::fromUtf8(monitorProcess_->readAllStandardOutput());
    const QStringList lines = output.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    int parsed = 0;
    for (const QString &line : lines) {
        WifiDevice device;
        if (parseWifiMonitorLine(line, &device)) {
            ++parsed;
            model_.updateWifiDevice(
                device,
                QStringLiteral("Wi-Fi monitor: %1 device frame(s) on %2")
                    .arg(parsed)
                    .arg(monitorInterfaceName()));
        }
    }
}

void MainWindow::readCsiDatagrams()
{
    while (csiSocket_ && csiSocket_->hasPendingDatagrams()) {
        QByteArray datagram;
        datagram.resize(static_cast<int>(csiSocket_->pendingDatagramSize()));
        csiSocket_->readDatagram(datagram.data(), datagram.size());

        const QVector<float> amplitudes = parseCsiDatagram(datagram);
        if (!amplitudes.isEmpty()) {
            lastCsiUdpClock_.restart();
            model_.updateCsiAmplitudes(
                amplitudes,
                QStringLiteral("CSI UDP: %1 subcarriers").arg(amplitudes.size()));
        }
    }
}

QVector<float> MainWindow::parseCsiDatagram(const QByteArray &datagram) const
{
    return parseNumericDatagram(datagram);
}

void MainWindow::readRadarDatagrams()
{
    while (radarSocket_ && radarSocket_->hasPendingDatagrams()) {
        QByteArray datagram;
        datagram.resize(static_cast<int>(radarSocket_->pendingDatagramSize()));
        radarSocket_->readDatagram(datagram.data(), datagram.size());

        RadarTarget radarTarget;
        const bool hasRadarTarget = parseRadarTargetDatagram(datagram, &radarTarget);

        float heartRateBpm = 0.0f;
        float heartRateConfidence = 0.0f;
        if (parseHeartRateDatagram(datagram, &heartRateBpm, &heartRateConfidence)) {
            lastRadarUdpClock_.restart();
            model_.updateHeartRate(
                heartRateBpm,
                heartRateConfidence,
                QStringLiteral("mmWave Radar UDP: heart %1 bpm").arg(heartRateBpm, 0, 'f', 1));
        }

        if (hasRadarTarget) {
            lastRadarUdpClock_.restart();
            model_.updateRadarTarget(
                radarTarget,
                QStringLiteral("mmWave Radar UDP: target x=%1 y=%2 z=%3")
                    .arg(radarTarget.x, 0, 'f', 2)
                    .arg(radarTarget.y, 0, 'f', 2)
                    .arg(radarTarget.z, 0, 'f', 2));
        }

        if (hasRadarTarget && !QString::fromUtf8(datagram).contains(QStringLiteral("samples"), Qt::CaseInsensitive)) {
            continue;
        }

        const QVector<float> samples = parseNumericDatagram(datagram);
        if (!samples.isEmpty()) {
            lastRadarUdpClock_.restart();
            model_.updateRadarSamples(
                samples,
                QStringLiteral("mmWave Radar UDP: %1 samples").arg(samples.size()));
        }
    }
}

bool MainWindow::parseRadarTargetDatagram(const QByteArray &datagram, RadarTarget *target) const
{
    const QString text = QString::fromUtf8(datagram);
    const auto readField = [&text](const QString &names, float *value) {
        const QRegularExpression pattern(
            QStringLiteral("\\b(?:%1)\\s*[:=]\\s*([-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?)").arg(names),
            QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch match = pattern.match(text);
        if (!match.hasMatch()) {
            return false;
        }

        bool ok = false;
        const float parsed = match.captured(1).toFloat(&ok);
        if (!ok) {
            return false;
        }

        *value = parsed;
        return true;
    };

    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float range = 0.0f;
    float elevationDegrees = 0.0f;
    float azimuthDegrees = 0.0f;
    float confidence = 0.75f;

    const bool hasX = readField(QStringLiteral("x|pos_x"), &x);
    const bool hasY = readField(QStringLiteral("y|pos_y"), &y);
    const bool hasZ = readField(QStringLiteral("z|height|altitude"), &z);
    const bool hasRange = readField(QStringLiteral("range|distance|dist"), &range);
    const bool hasElevation = readField(QStringLiteral("elevation|elev|el"), &elevationDegrees);
    const bool hasAzimuth = readField(QStringLiteral("azimuth|az|bearing"), &azimuthDegrees);
    if (!readField(QStringLiteral("conf|confidence"), &confidence)) {
        confidence = 0.75f;
    }
    if (confidence > 1.0f) {
        confidence /= 100.0f;
    }

    if (!hasZ && hasRange && hasElevation) {
        constexpr float kPi = 3.14159265358979323846f;
        const float elevationRadians = elevationDegrees * kPi / 180.0f;
        const float azimuthRadians = azimuthDegrees * kPi / 180.0f;
        const float horizontalRange = range * std::cos(elevationRadians);
        z = range * std::sin(elevationRadians);
        if (!hasX) {
            x = horizontalRange * std::sin(azimuthRadians);
        }
        if (!hasY) {
            y = horizontalRange * std::cos(azimuthRadians);
        }
    }

    if (!hasZ && !(hasRange && hasElevation)) {
        return false;
    }

    if (!hasX && !hasY && hasRange) {
        const float horizontalSquared = std::max(0.0f, range * range - z * z);
        y = std::sqrt(horizontalSquared);
    }

    target->x = x;
    target->y = y;
    target->z = z;
    target->confidence = std::clamp(confidence, 0.05f, 0.99f);
    target->valid = true;
    return true;
}

bool MainWindow::parseHeartRateDatagram(const QByteArray &datagram, float *bpm, float *confidence) const
{
    const QString text = QString::fromUtf8(datagram);
    static const QRegularExpression heartPattern(
        QStringLiteral("\\b(?:hr|heart|heart_rate|heartrate)\\s*[:=]\\s*([-+]?(?:\\d+\\.?\\d*|\\.\\d+))"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression confidencePattern(
        QStringLiteral("\\b(?:conf|confidence)\\s*[:=]\\s*([-+]?(?:\\d+\\.?\\d*|\\.\\d+))"),
        QRegularExpression::CaseInsensitiveOption);

    const QRegularExpressionMatch heartMatch = heartPattern.match(text);
    if (!heartMatch.hasMatch()) {
        return false;
    }

    bool ok = false;
    const float parsedBpm = heartMatch.captured(1).toFloat(&ok);
    if (!ok) {
        return false;
    }

    float parsedConfidence = 0.72f;
    const QRegularExpressionMatch confidenceMatch = confidencePattern.match(text);
    if (confidenceMatch.hasMatch()) {
        bool confidenceOk = false;
        parsedConfidence = confidenceMatch.captured(1).toFloat(&confidenceOk);
        if (confidenceOk && parsedConfidence > 1.0f) {
            parsedConfidence /= 100.0f;
        }
    }

    *bpm = parsedBpm;
    *confidence = std::clamp(parsedConfidence, 0.0f, 1.0f);
    return true;
}

void MainWindow::sampleLocalWifiBreathing()
{
    if (lastRadarUdpClock_.isValid() && lastRadarUdpClock_.elapsed() < 2500) {
        return;
    }

    QFile file(QStringLiteral("/proc/net/wireless"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return;
    }

    QTextStream stream(&file);
    QVector<float> samples;
    QString status;

    while (!stream.atEnd()) {
        const QString line = stream.readLine().trimmed();
        if (!line.contains(QLatin1Char(':'))) {
            continue;
        }

        const QString iface = line.section(QLatin1Char(':'), 0, 0).trimmed();
        const QString metrics = line.section(QLatin1Char(':'), 1).simplified();
        const QStringList fields = metrics.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (fields.size() < 4) {
            continue;
        }

        bool ok = false;
        QString levelText = fields.at(2);
        levelText.remove(QLatin1Char('.'));
        const float levelDbm = levelText.toFloat(&ok);
        if (!ok || levelDbm <= -200.0f) {
            continue;
        }

        samples.push_back(levelDbm);
        if (status.isEmpty()) {
            status = QStringLiteral("Local Wi-Fi breathing: %1 %2 dBm").arg(iface).arg(levelDbm, 0, 'f', 0);
        }
    }

    if (!samples.isEmpty()) {
        model_.updateRadarSamples(samples, status);
    }
}

bool MainWindow::hasLocalRssiSupport() const
{
    QFile file(QStringLiteral("/proc/net/wireless"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        file.close();
    } else {
        QTextStream stream(&file);
        while (!stream.atEnd()) {
            const QString line = stream.readLine().trimmed();
            if (!line.contains(QLatin1Char(':'))) {
                continue;
            }

            const QString metrics = line.section(QLatin1Char(':'), 1).simplified();
            const QStringList fields = metrics.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (fields.size() >= 3) {
                return true;
            }
        }
    }

    QDir netDir(QStringLiteral("/sys/class/net"));
    const QStringList interfaces = netDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &iface : interfaces) {
        const QFileInfo phyLink(QStringLiteral("/sys/class/net/%1/phy80211").arg(iface));
        if (!phyLink.symLinkTarget().isEmpty()) {
            return true;
        }

        const QFileInfo driverLink(QStringLiteral("/sys/class/net/%1/device/driver").arg(iface));
        const QString driver = QFileInfo(driverLink.symLinkTarget()).fileName();
        if (driver == QStringLiteral("iwlwifi")
            || driver.startsWith(QStringLiteral("rtw"))
            || driver == QStringLiteral("ath9k")
            || driver == QStringLiteral("brcmfmac")
            || driver.startsWith(QStringLiteral("mt76"))) {
            return true;
        }
    }

    QProcess nmcli;
    nmcli.start(QStringLiteral("nmcli"), {
        QStringLiteral("-t"),
        QStringLiteral("-f"),
        QStringLiteral("DEVICE,TYPE,STATE"),
        QStringLiteral("dev"),
        QStringLiteral("status"),
    });
    if (nmcli.waitForFinished(800)) {
        const QString output = QString::fromUtf8(nmcli.readAllStandardOutput());
        const QStringList lines = output.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &line : lines) {
            if (line.contains(QStringLiteral(":wifi:"))) {
                return true;
            }
        }
    }

    return false;
}

bool MainWindow::hasMonitorModeSupport() const
{
    QProcess iw;
    iw.start(QStringLiteral("iw"), {QStringLiteral("list")});
    if (iw.waitForFinished(1200)) {
        const QString output = QString::fromUtf8(iw.readAllStandardOutput());
        if (output.contains(QStringLiteral("* monitor"))) {
            return true;
        }
    }

    const QString monitorIface = monitorInterfaceName();
    return !monitorIface.isEmpty();
}

QString MainWindow::monitorInterfaceName() const
{
    QProcess iw;
    iw.start(QStringLiteral("iw"), {QStringLiteral("dev")});
    if (iw.waitForFinished(1200)) {
        const QStringList lines = QString::fromUtf8(iw.readAllStandardOutput()).split(QLatin1Char('\n'));
        QString currentInterface;
        for (QString line : lines) {
            line = line.trimmed();
            if (line.startsWith(QStringLiteral("Interface "))) {
                currentInterface = line.section(QLatin1Char(' '), 1, 1).trimmed();
            } else if (line == QStringLiteral("type monitor") && !currentInterface.isEmpty()) {
                return currentInterface;
            }
        }
    }

    QDir netDir(QStringLiteral("/sys/class/net"));
    const QStringList interfaces = netDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &iface : interfaces) {
        const QString lower = iface.toLower();
        if (lower.contains(QStringLiteral("mon")) || lower.contains(QStringLiteral("monitor"))) {
            return iface;
        }
    }

    return {};
}

bool MainWindow::hasLocalCsiSupport() const
{
    QDir netDir(QStringLiteral("/sys/class/net"));
    const QStringList interfaces = netDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &iface : interfaces) {
        const QFileInfo driverLink(QStringLiteral("/sys/class/net/%1/device/driver").arg(iface));
        const QString driverPath = driverLink.symLinkTarget();
        const QString driver = QFileInfo(driverPath).fileName();

        const QString deviceIdPath = QStringLiteral("/sys/class/net/%1/device/device").arg(iface);
        QFile deviceIdFile(deviceIdPath);
        QString deviceId;
        if (deviceIdFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
            deviceId = QString::fromUtf8(deviceIdFile.readAll()).trimmed().toLower();
        }

        if (driver == QStringLiteral("ath9k")) {
            return true;
        }
        if (driver == QStringLiteral("iwlwifi") && (deviceId == QStringLiteral("0x4235") || deviceId == QStringLiteral("0x4236"))) {
            return true;
        }
    }

    QDir debugDir(QStringLiteral("/sys/kernel/debug"));
    const QStringList csiEntries = debugDir.entryList({QStringLiteral("*csi*"), QStringLiteral("*CSI*")}, QDir::AllEntries | QDir::NoDotAndDotDot);
    return !csiEntries.isEmpty();
}

QString MainWindow::sensorSupportMessage(SensorSource source) const
{
    if (source == SensorSource::RealWifiRssi) {
        return hasLocalRssiSupport()
            ? QStringLiteral("Supported: local Wi-Fi RSSI interface detected.")
            : QStringLiteral("Not supported: no local Wi-Fi RSSI interface detected.");
    }
    if (source == SensorSource::WifiMonitor) {
        const QString monitorIface = monitorInterfaceName();
        if (!monitorIface.isEmpty()) {
            return QStringLiteral("Supported: monitor interface %1 detected; tcpdump will capture client devices.").arg(monitorIface);
        }
        if (hasMonitorModeSupport()) {
            return QStringLiteral("Supported by card, but no monitor interface is active. Create one with: sudo iw dev <wifi-iface> interface add wifi-sensing-mon type monitor && sudo ip link set wifi-sensing-mon up");
        }
        return QStringLiteral("Not supported: current Wi-Fi card/driver does not report monitor mode.");
    }
    if (source == SensorSource::CsiUdp) {
        if (hasLocalCsiSupport()) {
            return QStringLiteral("Supported: local CSI-capable Wi-Fi driver detected.");
        }
        if (lastCsiUdpClock_.isValid() && lastCsiUdpClock_.elapsed() < 5000) {
            return QStringLiteral("Supported: external CSI UDP stream detected on port 5500.");
        }
        return QStringLiteral("Not supported: current local Wi-Fi card/driver does not expose CSI. Use CSI hardware or send CSI UDP to port 5500.");
    }
    if (source == SensorSource::MmWaveRadar) {
        return lastRadarUdpClock_.isValid() && lastRadarUdpClock_.elapsed() < 5000
            ? QStringLiteral("Supported: mmWave radar UDP stream detected on port 5600.")
            : QStringLiteral("Not supported: no mmWave radar stream detected. Connect radar/collector to UDP port 5600.");
    }
    return QStringLiteral("Supported: simulation mode.");
}

QString MainWindow::sourceName(SensorSource source) const
{
    if (source == SensorSource::RealWifiRssi) {
        return QStringLiteral("RSSI");
    }
    if (source == SensorSource::WifiMonitor) {
        return QStringLiteral("Wi-Fi Devices");
    }
    if (source == SensorSource::CsiUdp) {
        return QStringLiteral("CSI");
    }
    if (source == SensorSource::MmWaveRadar) {
        return QStringLiteral("mmWave Radar");
    }
    return QStringLiteral("Simulation");
}

QVector<float> MainWindow::parseNumericDatagram(const QByteArray &datagram) const
{
    QVector<float> values;
    const QString text = QString::fromUtf8(datagram);
    static const QRegularExpression numberPattern(
        QStringLiteral("[-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?"));

    QRegularExpressionMatchIterator it = numberPattern.globalMatch(text);
    while (it.hasNext()) {
        bool ok = false;
        const float value = it.next().captured(0).toFloat(&ok);
        if (ok) {
            values.push_back(value);
        }
    }
    return values;
}

QVector<WifiAccessPoint> MainWindow::parseWifiScan(const QString &output) const
{
    QVector<WifiAccessPoint> accessPoints;
    const QStringList lines = output.split(QLatin1Char('\n'), Qt::SkipEmptyParts);

    for (const QString &line : lines) {
        const QStringList fields = splitNmcliLine(line);
        if (fields.size() < 5) {
            continue;
        }

        WifiAccessPoint ap;
        ap.active = fields.at(0).trimmed() == QStringLiteral("*") || fields.at(0).trimmed() == QStringLiteral("yes");
        ap.bssid = fields.at(1).trimmed();
        ap.ssid = fields.at(2).trimmed();
        ap.signalPercent = std::clamp(fields.at(3).trimmed().toInt(), 0, 100);
        ap.frequencyMHz = fields.at(4).trimmed().section(QLatin1Char(' '), 0, 0).toInt();

        if (!ap.bssid.isEmpty()) {
            accessPoints.push_back(ap);
        }
    }

    std::sort(accessPoints.begin(), accessPoints.end(), [](const WifiAccessPoint &a, const WifiAccessPoint &b) {
        return a.signalPercent > b.signalPercent;
    });
    return accessPoints;
}

bool MainWindow::parseWifiMonitorLine(const QString &line, WifiDevice *device) const
{
    if (line.contains(QStringLiteral("Beacon"), Qt::CaseInsensitive)
        || line.contains(QStringLiteral("Probe Response"), Qt::CaseInsensitive)) {
        return false;
    }

    static const QRegularExpression signalPattern(QStringLiteral("(-\\d+)\\s*dBm"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression sourcePattern(QStringLiteral("\\bSA:([0-9a-f]{2}(?::[0-9a-f]{2}){5})\\b"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression macPattern(QStringLiteral("\\b([0-9a-f]{2}(?::[0-9a-f]{2}){5})\\b"), QRegularExpression::CaseInsensitiveOption);

    int signalDbm = -90;
    const QRegularExpressionMatch signalMatch = signalPattern.match(line);
    if (signalMatch.hasMatch()) {
        bool ok = false;
        const int parsed = signalMatch.captured(1).toInt(&ok);
        if (ok) {
            signalDbm = parsed;
        }
    }

    QString mac;
    const QRegularExpressionMatch sourceMatch = sourcePattern.match(line);
    if (sourceMatch.hasMatch()) {
        mac = sourceMatch.captured(1).toLower();
    } else {
        QRegularExpressionMatchIterator it = macPattern.globalMatch(line);
        while (it.hasNext()) {
            const QString candidate = it.next().captured(1).toLower();
            if (candidate != QStringLiteral("ff:ff:ff:ff:ff:ff")) {
                mac = candidate;
                break;
            }
        }
    }

    if (mac.isEmpty()) {
        return false;
    }

    QString frameType = QStringLiteral("Client");
    if (line.contains(QStringLiteral("Probe Request"), Qt::CaseInsensitive)) {
        frameType = QStringLiteral("Probe");
    } else if (line.contains(QStringLiteral("QoS Data"), Qt::CaseInsensitive)
               || line.contains(QStringLiteral("Data"), Qt::CaseInsensitive)) {
        frameType = QStringLiteral("Data");
    } else if (line.contains(QStringLiteral("Request-To-Send"), Qt::CaseInsensitive)
               || line.contains(QStringLiteral("Clear-To-Send"), Qt::CaseInsensitive)
               || line.contains(QStringLiteral("Acknowledgment"), Qt::CaseInsensitive)) {
        frameType = QStringLiteral("Control");
    }

    device->mac = mac;
    device->label = QStringLiteral("Device %1").arg(mac.right(5));
    device->frameType = frameType;
    device->signalDbm = signalDbm;
    device->frameCount = 1;
    return true;
}

QStringList MainWindow::splitNmcliLine(const QString &line) const
{
    QStringList fields;
    QString field;
    bool escaped = false;

    for (const QChar ch : line) {
        if (escaped) {
            field.append(ch);
            escaped = false;
            continue;
        }
        if (ch == QLatin1Char('\\')) {
            escaped = true;
            continue;
        }
        if (ch == QLatin1Char(':')) {
            fields.push_back(field);
            field.clear();
            continue;
        }
        field.append(ch);
    }
    fields.push_back(field);
    return fields;
}

void MainWindow::updateFrame()
{
    const float dt = std::max(0.001f, static_cast<float>(frameClock_.restart()) / 1000.0f);
    const SensorFrame frame = paused_ ? model_.frame() : model_.step(dt);

    ++fpsFrames_;
    const qint64 fpsElapsedMs = fpsClock_.elapsed();
    if (fpsElapsedMs >= 500) {
        fps_ = static_cast<float>(fpsFrames_) * 1000.0f / static_cast<float>(fpsElapsedMs);
        fpsFrames_ = 0;
        fpsClock_.restart();
    }

    view_->setFps(fps_);
    view_->setFrame(frame);
    updateStats(frame);
    updateTable(frame);
}

void MainWindow::updateStats(const SensorFrame &frame)
{
    fpsLabel_->setText(QStringLiteral("%1").arg(fps_, 0, 'f', 1));
    frameLabel_->setText(QString::number(frame.frameNumber));
    peopleLabel_->setText(QString::number(frame.people.size()));
    apLabel_->setText(QString::number(frame.accessPoints.size()));
    sourceLabel_->setText(sourceName(frame.source));
    wifiStatusLabel_->setText(frame.status);
    radarStatusLabel_->setText(frame.radarStatus);
    wallLabel_->setText(frame.wallStatus);
    floorLabel_->setText(frame.floorStatus);
    sensorSupportLabel_->setText(sensorSupportMessage(model_.source()));
    breathingLabel_->setText(frame.breathingConfidence > 0.05f
        ? QStringLiteral("%1 bpm (%2%)")
              .arg(frame.breathingBpm, 0, 'f', 1)
              .arg(static_cast<int>(frame.breathingConfidence * 100.0f))
        : QStringLiteral("-"));
    heartRateLabel_->setText(frame.heartRateConfidence > 0.05f
        ? QStringLiteral("%1 bpm (%2%)")
              .arg(frame.heartRateBpm, 0, 'f', 1)
              .arg(static_cast<int>(frame.heartRateConfidence * 100.0f))
        : QStringLiteral("-"));
    noiseLabel_->setText(QStringLiteral("%1%").arg(static_cast<int>(frame.noiseLevel * 100.0f)));
    activityBar_->setValue(std::clamp(static_cast<int>(frame.activityScore * 100.0f), 0, 100));
}

void MainWindow::updateTable(const SensorFrame &frame)
{
    table_->setRowCount(frame.people.size());
    for (int row = 0; row < frame.people.size(); ++row) {
        const DetectedPerson &person = frame.people.at(row);
        const QStringList values = {
            person.label.isEmpty() ? QString::number(person.id) : person.label,
            person.floorConfidence > 0.05f
                ? QStringLiteral("%1 %2%").arg(person.floorLabel).arg(static_cast<int>(person.floorConfidence * 100.0f))
                : person.floorLabel,
            QStringLiteral("%1 %2%").arg(person.posture).arg(static_cast<int>(person.postureConfidence * 100.0f)),
            QStringLiteral("%1 %2%").arg(person.bodyShape).arg(static_cast<int>(person.bodyShapeConfidence * 100.0f)),
            person.breathingConfidence > 0.05f
                ? QStringLiteral("%1 bpm").arg(person.breathingBpm, 0, 'f', 1)
                : QStringLiteral("-"),
            person.heartRateConfidence > 0.05f
                ? QStringLiteral("%1 bpm").arg(person.heartRateBpm, 0, 'f', 1)
                : QStringLiteral("-"),
            QStringLiteral("%1 m").arg(person.distanceMeters, 0, 'f', 2),
            QString::number(person.x, 'f', 2),
            QString::number(person.y, 'f', 2),
            QStringLiteral("%1%").arg(static_cast<int>(person.confidence * 100.0f)),
            QString::number(person.signalDb, 'f', 1),
        };

        for (int column = 0; column < values.size(); ++column) {
            auto *item = table_->item(row, column);
            if (!item) {
                item = new QTableWidgetItem;
                table_->setItem(row, column, item);
            }
            item->setText(values.at(column));
        }
    }
}

void MainWindow::updateSourceControls()
{
    peopleSpin_->setEnabled(true);
    if (sensorSupportLabel_) {
        sensorSupportLabel_->setText(sensorSupportMessage(model_.source()));
    }
}
