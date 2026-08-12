#pragma once

#include <QHash>
#include <QString>
#include <QVector>

enum class SensorSource {
    Simulation,
    RealWifiRssi,
    WifiMonitor,
    CsiUdp,
    MmWaveRadar,
};

struct DetectedPerson {
    int id = 0;
    QString label;
    QString floorLabel = QStringLiteral("Unknown");
    QString posture = QStringLiteral("Unknown");
    QString bodyShape = QStringLiteral("Unknown");
    float x = 0.0f;
    float y = 0.0f;
    float verticalMeters = 0.0f;
    float confidence = 0.0f;
    float floorConfidence = 0.0f;
    float postureConfidence = 0.0f;
    float bodyShapeConfidence = 0.0f;
    float breathingBpm = 0.0f;
    float breathingConfidence = 0.0f;
    float heartRateBpm = 0.0f;
    float heartRateConfidence = 0.0f;
    float speed = 0.0f;
    float distanceMeters = 0.0f;
    float signalDb = -90.0f;
};

struct RadarTarget {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float confidence = 0.0f;
    bool valid = false;
};

struct WifiAccessPoint {
    QString bssid;
    QString ssid;
    QString floorLabel = QStringLiteral("Unknown");
    int signalPercent = 0;
    int frequencyMHz = 0;
    float floorConfidence = 0.0f;
    bool active = false;
};

struct WifiDevice {
    QString mac;
    QString label;
    QString frameType = QStringLiteral("Client");
    int signalDbm = -90;
    int frameCount = 0;
    float distanceMeters = 0.0f;
    float confidence = 0.0f;
    float x = 0.0f;
    float y = 0.0f;
    float ageSeconds = 0.0f;
};

struct SensorFrame {
    QVector<DetectedPerson> people;
    QVector<WifiAccessPoint> accessPoints;
    QVector<WifiDevice> wifiDevices;
    SensorSource source = SensorSource::Simulation;
    float noiseLevel = 0.18f;
    float activityScore = 0.0f;
    float breathingBpm = 0.0f;
    float breathingConfidence = 0.0f;
    float heartRateBpm = 0.0f;
    float heartRateConfidence = 0.0f;
    bool wallDetected = false;
    float wallConfidence = 0.0f;
    quint64 frameNumber = 0;
    QString status;
    QString radarStatus;
    QString wallStatus;
    QString floorStatus;
};

class SensingModel {
public:
    SensingModel();

    SensorFrame step(float dtSeconds);
    const SensorFrame &frame() const { return currentFrame_; }

    void setPersonCount(int count);
    int personCount() const { return targetPeople_; }

    void setNoiseLevel(float noise);
    float noiseLevel() const { return noiseLevel_; }

    void setSource(SensorSource source);
    SensorSource source() const { return source_; }

    void updateWifiAccessPoints(const QVector<WifiAccessPoint> &accessPoints, const QString &status);
    int wifiAccessPointCount() const { return wifiAccessPoints_.size(); }
    void updateWifiDevice(const WifiDevice &device, const QString &status);
    void updateCsiAmplitudes(const QVector<float> &amplitudes, const QString &status);
    void updateRadarSamples(const QVector<float> &samples, const QString &status);
    void updateRadarTarget(const RadarTarget &target, const QString &status);
    void updateHeartRate(float bpm, float confidence, const QString &status);

    void reset();

private:
    struct SimPerson {
        int id = 0;
        float x = 0.0f;
        float y = 0.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        float phase = 0.0f;
    };

    struct WifiTrack {
        WifiAccessPoint ap;
        float baselineSignal = 0.0f;
        float lastSignal = 0.0f;
        float variation = 0.0f;
        float displayConfidence = 0.0f;
        float angle = 0.0f;
        int stableId = 0;
        int missedScans = 0;
        bool initialized = false;
    };

    void ensurePersonCount();
    void addPerson();
    SensorFrame stepSimulation(float dtSeconds);
    SensorFrame stepRealWifi(float dtSeconds);
    SensorFrame stepWifiMonitor(float dtSeconds);
    SensorFrame stepCsi(float dtSeconds);
    SensorFrame stepMmWaveRadar(float dtSeconds);
    void rebuildWifiTracks(const QVector<WifiAccessPoint> &accessPoints);
    void updateBreathingEstimate();
    void applyBreathingToPeople();
    void updateWallEstimateFromRssi();
    void updateWallEstimateFromCsi();
    void updateWallEstimateFromRadar();
    void updateFloorEstimateFromRssi();
    void assignBodyShape(DetectedPerson &person, float verticalScore, float widthScore, float confidence) const;

    QVector<SimPerson> simPeople_;
    QVector<WifiAccessPoint> wifiAccessPoints_;
    QHash<QString, WifiDevice> wifiDevices_;
    QHash<QString, WifiTrack> wifiTracks_;
    QVector<float> csiAmplitudes_;
    QVector<float> csiBaseline_;
    QVector<float> csiLast_;
    QVector<float> csiVariation_;
    QVector<float> radarSamples_;
    RadarTarget radarTarget_;
    SensorFrame currentFrame_;
    SensorSource source_ = SensorSource::RealWifiRssi;
    int targetPeople_ = 3;
    int nextId_ = 1;
    int nextWifiId_ = 100;
    float noiseLevel_ = 0.18f;
    float elapsed_ = 0.0f;
    QString wifiStatus_;
    QString csiStatus_;
    QString radarStatus_;
    quint64 csiPacketNumber_ = 0;
    quint64 radarPacketNumber_ = 0;
    float breathingBpm_ = 0.0f;
    float breathingConfidence_ = 0.0f;
    float heartRateBpm_ = 0.0f;
    float heartRateConfidence_ = 0.0f;
};
