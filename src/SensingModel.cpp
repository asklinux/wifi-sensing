#include "SensingModel.h"

#include <QtGlobal>

#include <algorithm>
#include <cmath>
#include <random>

namespace {
constexpr float kRoomHalfSize = 5.0f;
constexpr float kMinSignalDb = -86.0f;
constexpr float kMaxSignalDb = -38.0f;
constexpr int kWifiTrackMissLimit = 6;
constexpr int kRadarMaxSamples = 512;
constexpr float kRadarSampleRateHz = 20.0f;

float clampf(float value, float low, float high)
{
    return std::max(low, std::min(value, high));
}

float randomRange(float low, float high)
{
    static thread_local std::mt19937 rng{std::random_device{}()};
    std::uniform_real_distribution<float> dist(low, high);
    return dist(rng);
}

float stableAngleForKey(const QString &key)
{
    const uint hash = qHash(key);
    return static_cast<float>(hash % 6283U) / 1000.0f;
}

QString postureForMotion(float motion, float confidence, int bucket)
{
    if (confidence < 0.12f) {
        return QStringLiteral("Unknown");
    }
    if (motion > 0.72f) {
        return QStringLiteral("Standing");
    }
    if (motion > 0.32f) {
        return QStringLiteral("Sitting");
    }
    if (bucket % 3 == 0) {
        return QStringLiteral("Lying");
    }
    return QStringLiteral("Sleeping");
}

QString floorForSsid(const QString &ssid)
{
    const QString key = ssid.trimmed().toLower();
    if (key == QStringLiteral("wifianaku")) {
        return QStringLiteral("Tingkat atas");
    }
    if (key == QStringLiteral("rimau_2n@unifi")) {
        return QStringLiteral("Tingkat bawah");
    }
    return QStringLiteral("Unknown");
}

QString floorForRadarZ(float zMeters, float *confidence)
{
    const float absZ = std::abs(zMeters);
    if (absZ < 1.25f) {
        *confidence = clampf(1.0f - absZ / 1.25f, 0.15f, 0.55f);
        return QStringLiteral("Paras sensor");
    }

    *confidence = clampf((absZ - 1.0f) / 2.2f, 0.25f, 0.95f);
    return zMeters > 0.0f ? QStringLiteral("Tingkat atas") : QStringLiteral("Tingkat bawah");
}

float wifiDistanceFromDbm(int dbm)
{
    const float signal = clampf((static_cast<float>(dbm) + 92.0f) / 52.0f, 0.0f, 1.0f);
    return 0.7f + (1.0f - signal) * 5.8f;
}
} // namespace

SensingModel::SensingModel()
{
    reset();
}

void SensingModel::reset()
{
    simPeople_.clear();
    currentFrame_ = SensorFrame{};
    nextId_ = 1;
    nextWifiId_ = 100;
    elapsed_ = 0.0f;
    ensurePersonCount();
}

void SensingModel::setPersonCount(int count)
{
    targetPeople_ = std::max(0, count);
    ensurePersonCount();
}

void SensingModel::setNoiseLevel(float noise)
{
    noiseLevel_ = clampf(noise, 0.0f, 1.0f);
}

SensorFrame SensingModel::step(float dtSeconds)
{
    if (source_ == SensorSource::RealWifiRssi) {
        return stepRealWifi(dtSeconds);
    }
    if (source_ == SensorSource::WifiMonitor) {
        return stepWifiMonitor(dtSeconds);
    }
    if (source_ == SensorSource::CsiUdp) {
        return stepCsi(dtSeconds);
    }
    if (source_ == SensorSource::MmWaveRadar) {
        return stepMmWaveRadar(dtSeconds);
    }
    return stepSimulation(dtSeconds);
}

void SensingModel::setSource(SensorSource source)
{
    source_ = source;
    currentFrame_.source = source_;
}

void SensingModel::updateWifiAccessPoints(const QVector<WifiAccessPoint> &accessPoints, const QString &status)
{
    wifiStatus_ = status;
    rebuildWifiTracks(accessPoints);
}

void SensingModel::updateWifiDevice(const WifiDevice &device, const QString &status)
{
    if (device.mac.isEmpty()) {
        return;
    }

    WifiDevice tracked = wifiDevices_.value(device.mac);
    if (tracked.mac.isEmpty()) {
        tracked.mac = device.mac;
        tracked.label = device.label.isEmpty() ? device.mac : device.label;
        tracked.frameCount = 0;
    }

    tracked.frameType = device.frameType.isEmpty() ? QStringLiteral("Client") : device.frameType;
    tracked.signalDbm = device.signalDbm;
    tracked.frameCount += std::max(1, device.frameCount);
    tracked.distanceMeters = wifiDistanceFromDbm(device.signalDbm);
    tracked.confidence = clampf((static_cast<float>(device.signalDbm) + 92.0f) / 45.0f, 0.10f, 0.98f);
    const float angle = stableAngleForKey(device.mac);
    tracked.x = std::cos(angle) * tracked.distanceMeters;
    tracked.y = std::sin(angle) * tracked.distanceMeters;
    tracked.ageSeconds = 0.0f;
    wifiDevices_.insert(device.mac, tracked);
    wifiStatus_ = status;
}

void SensingModel::updateCsiAmplitudes(const QVector<float> &amplitudes, const QString &status)
{
    csiAmplitudes_ = amplitudes;
    csiStatus_ = status;
    ++csiPacketNumber_;

    if (csiBaseline_.size() != csiAmplitudes_.size()) {
        csiBaseline_ = csiAmplitudes_;
        csiLast_ = csiAmplitudes_;
        csiVariation_.fill(0.0f, csiAmplitudes_.size());
    }
}

void SensingModel::updateRadarSamples(const QVector<float> &samples, const QString &status)
{
    radarStatus_ = status;
    if (samples.isEmpty()) {
        return;
    }

    for (float sample : samples) {
        radarSamples_.push_back(sample);
    }
    while (radarSamples_.size() > kRadarMaxSamples) {
        radarSamples_.removeFirst();
    }
    ++radarPacketNumber_;
    updateBreathingEstimate();
}

void SensingModel::updateRadarTarget(const RadarTarget &target, const QString &status)
{
    if (!target.valid) {
        return;
    }

    radarTarget_ = target;
    radarTarget_.confidence = clampf(radarTarget_.confidence, 0.05f, 0.99f);
    radarStatus_ = status;
    ++radarPacketNumber_;
}

void SensingModel::updateHeartRate(float bpm, float confidence, const QString &status)
{
    if (bpm < 30.0f || bpm > 220.0f) {
        return;
    }

    heartRateBpm_ = heartRateBpm_ <= 0.0f ? bpm : heartRateBpm_ * 0.70f + bpm * 0.30f;
    heartRateConfidence_ = clampf(confidence, 0.05f, 0.99f);
    radarStatus_ = status.isEmpty()
        ? QStringLiteral("Radar UDP: heart %1 bpm").arg(heartRateBpm_, 0, 'f', 1)
        : status;
}

SensorFrame SensingModel::stepSimulation(float dtSeconds)
{
    dtSeconds = clampf(dtSeconds, 0.001f, 0.1f);
    elapsed_ += dtSeconds;
    ensurePersonCount();

    currentFrame_.people.clear();
    currentFrame_.accessPoints.clear();
    currentFrame_.wifiDevices.clear();
    currentFrame_.source = SensorSource::Simulation;
    currentFrame_.noiseLevel = noiseLevel_;
    currentFrame_.activityScore = 0.0f;
    currentFrame_.breathingBpm = breathingBpm_;
    currentFrame_.breathingConfidence = breathingConfidence_;
    currentFrame_.heartRateBpm = heartRateBpm_;
    currentFrame_.heartRateConfidence = heartRateConfidence_;
    currentFrame_.radarStatus = radarStatus_.isEmpty() ? QStringLiteral("Radar UDP: waiting on port 5600") : radarStatus_;
    currentFrame_.wallDetected = false;
    currentFrame_.wallConfidence = 0.0f;
    currentFrame_.wallStatus = QStringLiteral("Wall: simulation only");
    currentFrame_.floorStatus = QStringLiteral("Floor: simulation only");
    currentFrame_.status = QStringLiteral("Simulation");
    ++currentFrame_.frameNumber;

    for (SimPerson &person : simPeople_) {
        person.phase += dtSeconds * (0.7f + 0.1f * person.id);

        const float steering = std::sin(person.phase * 1.7f) * 0.45f;
        person.vx += std::cos(person.phase) * steering * dtSeconds;
        person.vy += std::sin(person.phase * 0.8f) * steering * dtSeconds;

        const float speed = std::sqrt(person.vx * person.vx + person.vy * person.vy);
        const float maxSpeed = 1.25f;
        if (speed > maxSpeed) {
            person.vx = person.vx / speed * maxSpeed;
            person.vy = person.vy / speed * maxSpeed;
        }

        person.x += person.vx * dtSeconds;
        person.y += person.vy * dtSeconds;

        if (person.x < -kRoomHalfSize || person.x > kRoomHalfSize) {
            person.x = clampf(person.x, -kRoomHalfSize, kRoomHalfSize);
            person.vx *= -0.82f;
        }
        if (person.y < -kRoomHalfSize || person.y > kRoomHalfSize) {
            person.y = clampf(person.y, -kRoomHalfSize, kRoomHalfSize);
            person.vy *= -0.82f;
        }

        const float distance = std::sqrt(person.x * person.x + person.y * person.y);
        const float distanceFactor = 1.0f - clampf(distance / (kRoomHalfSize * 1.42f), 0.0f, 1.0f);
        const float motionFactor = clampf(speed / maxSpeed, 0.0f, 1.0f);
        const float jitter = randomRange(-noiseLevel_, noiseLevel_) * 0.28f;
        const float confidence = clampf(0.35f + distanceFactor * 0.45f + motionFactor * 0.22f + jitter, 0.05f, 0.99f);

        DetectedPerson detected;
        detected.id = person.id;
        detected.label = QStringLiteral("Person %1").arg(person.id);
        detected.floorLabel = QStringLiteral("Simulation");
        detected.floorConfidence = 0.0f;
        detected.x = person.x;
        detected.y = person.y;
        detected.distanceMeters = std::sqrt(detected.x * detected.x + detected.y * detected.y);
        detected.confidence = confidence;
        detected.posture = postureForMotion(motionFactor, confidence, person.id);
        detected.postureConfidence = clampf(confidence * 0.72f, 0.0f, 0.92f);
        assignBodyShape(detected, detected.posture == QStringLiteral("Standing") ? 0.85f : 0.35f, distanceFactor, confidence * 0.55f);
        detected.speed = speed;
        detected.signalDb = kMinSignalDb + (kMaxSignalDb - kMinSignalDb) * confidence;
        currentFrame_.activityScore += motionFactor * confidence;
        currentFrame_.people.push_back(detected);
    }

    if (!currentFrame_.people.isEmpty()) {
        currentFrame_.activityScore /= static_cast<float>(currentFrame_.people.size());
    }
    applyBreathingToPeople();

    return currentFrame_;
}

SensorFrame SensingModel::stepRealWifi(float dtSeconds)
{
    dtSeconds = clampf(dtSeconds, 0.001f, 0.1f);
    elapsed_ += dtSeconds;

    currentFrame_.people.clear();
    currentFrame_.accessPoints = wifiAccessPoints_;
    currentFrame_.wifiDevices.clear();
    currentFrame_.source = SensorSource::RealWifiRssi;
    currentFrame_.noiseLevel = noiseLevel_;
    currentFrame_.activityScore = 0.0f;
    currentFrame_.breathingBpm = breathingBpm_;
    currentFrame_.breathingConfidence = breathingConfidence_;
    currentFrame_.heartRateBpm = heartRateBpm_;
    currentFrame_.heartRateConfidence = heartRateConfidence_;
    currentFrame_.radarStatus = radarStatus_.isEmpty() ? QStringLiteral("Radar UDP: waiting on port 5600") : radarStatus_;
    currentFrame_.wallDetected = false;
    currentFrame_.wallConfidence = 0.0f;
    currentFrame_.wallStatus = QStringLiteral("Wall: waiting for RSSI");
    currentFrame_.floorStatus = QStringLiteral("Floor: waiting for wifianaku/rimau_2n@unifi");
    currentFrame_.status = wifiStatus_.isEmpty() ? QStringLiteral("Waiting for Wi-Fi scan") : wifiStatus_;
    ++currentFrame_.frameNumber;

    QVector<WifiTrack> tracks = wifiTracks_.values().toVector();
    std::sort(tracks.begin(), tracks.end(), [](const WifiTrack &a, const WifiTrack &b) {
        return a.ap.signalPercent > b.ap.signalPercent;
    });

    for (int i = 0; i < tracks.size(); ++i) {
        WifiTrack &track = wifiTracks_[tracks.at(i).ap.bssid];
        const float signal = static_cast<float>(track.ap.signalPercent);
        if (!track.initialized) {
            track.baselineSignal = signal;
            track.lastSignal = signal;
            track.variation = 0.0f;
            track.initialized = true;
        }

        const float delta = std::abs(signal - track.lastSignal);
        track.variation = track.variation * 0.80f + delta * 0.20f;
        track.baselineSignal = track.baselineSignal * 0.985f + signal * 0.015f;
        track.lastSignal = signal;

        const float baselineDelta = std::abs(signal - track.baselineSignal);
        const float movementScore = baselineDelta * 0.09f + track.variation * 0.16f;
        const float confidence = clampf((movementScore - noiseLevel_ * 0.55f) / 1.15f, 0.0f, 0.99f);
        track.displayConfidence = std::max(confidence, track.displayConfidence * 0.92f);
        if (track.displayConfidence < 0.06f) {
            continue;
        }

        const float signalDistance = 1.0f - clampf(signal / 100.0f, 0.0f, 1.0f);
        const float radius = 1.2f + signalDistance * 4.0f;
        const float wobble = std::sin(elapsed_ * 1.7f + track.angle) * 0.28f;

        DetectedPerson detected;
        detected.id = track.stableId;
        detected.label = track.ap.ssid.isEmpty() ? track.ap.bssid : track.ap.ssid;
        detected.floorLabel = track.ap.floorLabel;
        detected.floorConfidence = track.ap.floorConfidence;
        detected.x = std::cos(track.angle + wobble) * radius;
        detected.y = std::sin(track.angle + wobble) * radius;
        detected.distanceMeters = std::sqrt(detected.x * detected.x + detected.y * detected.y);
        detected.confidence = track.displayConfidence;
        detected.posture = postureForMotion(track.variation, track.displayConfidence, track.stableId);
        detected.postureConfidence = clampf(track.displayConfidence * 0.42f, 0.0f, 0.55f);
        const float widthScore = clampf((100.0f - signal) / 100.0f + track.variation * 0.08f, 0.0f, 1.0f);
        assignBodyShape(detected, track.variation > 0.7f ? 0.75f : 0.35f, widthScore, track.displayConfidence * 0.38f);
        detected.speed = track.variation;
        detected.signalDb = -95.0f + signal * 0.60f;
        currentFrame_.activityScore += track.displayConfidence;
        currentFrame_.people.push_back(detected);
    }

    if (!currentFrame_.people.isEmpty()) {
        currentFrame_.activityScore /= static_cast<float>(currentFrame_.people.size());
    }
    applyBreathingToPeople();
    updateWallEstimateFromRssi();
    updateFloorEstimateFromRssi();

    return currentFrame_;
}

SensorFrame SensingModel::stepWifiMonitor(float dtSeconds)
{
    dtSeconds = clampf(dtSeconds, 0.001f, 0.1f);
    elapsed_ += dtSeconds;

    currentFrame_.people.clear();
    currentFrame_.accessPoints.clear();
    currentFrame_.wifiDevices.clear();
    currentFrame_.wifiDevices.clear();
    currentFrame_.source = SensorSource::WifiMonitor;
    currentFrame_.noiseLevel = noiseLevel_;
    currentFrame_.activityScore = 0.0f;
    currentFrame_.breathingBpm = breathingBpm_;
    currentFrame_.breathingConfidence = breathingConfidence_;
    currentFrame_.heartRateBpm = heartRateBpm_;
    currentFrame_.heartRateConfidence = heartRateConfidence_;
    currentFrame_.radarStatus = radarStatus_.isEmpty() ? QStringLiteral("Radar UDP: waiting on port 5600") : radarStatus_;
    currentFrame_.wallDetected = false;
    currentFrame_.wallConfidence = 0.0f;
    currentFrame_.wallStatus = QStringLiteral("Wall: monitor mode not used for wall detection");
    currentFrame_.floorStatus = QStringLiteral("Floor: Wi-Fi client RSSI has no vertical direction");
    currentFrame_.status = wifiStatus_.isEmpty() ? QStringLiteral("Wi-Fi monitor: waiting for frames") : wifiStatus_;
    ++currentFrame_.frameNumber;

    const QList<QString> keys = wifiDevices_.keys();
    for (const QString &key : keys) {
        WifiDevice device = wifiDevices_.value(key);
        device.ageSeconds += dtSeconds;
        if (device.ageSeconds > 18.0f) {
            wifiDevices_.remove(key);
            continue;
        }

        const float freshness = clampf(1.0f - device.ageSeconds / 18.0f, 0.0f, 1.0f);
        device.confidence *= freshness;
        wifiDevices_.insert(key, device);
        currentFrame_.wifiDevices.push_back(device);

        DetectedPerson detected;
        detected.id = 3000 + currentFrame_.wifiDevices.size();
        detected.label = device.label;
        detected.floorLabel = QStringLiteral("Unknown");
        detected.floorConfidence = 0.0f;
        detected.x = device.x;
        detected.y = device.y;
        detected.distanceMeters = device.distanceMeters;
        detected.confidence = device.confidence;
        detected.posture = QStringLiteral("Wi-Fi Device");
        detected.postureConfidence = device.confidence;
        detected.bodyShape = device.frameType;
        detected.bodyShapeConfidence = device.confidence;
        detected.signalDb = static_cast<float>(device.signalDbm);
        currentFrame_.people.push_back(detected);
        currentFrame_.activityScore += device.confidence;
    }

    std::sort(currentFrame_.wifiDevices.begin(), currentFrame_.wifiDevices.end(), [](const WifiDevice &a, const WifiDevice &b) {
        return a.confidence > b.confidence;
    });
    std::sort(currentFrame_.people.begin(), currentFrame_.people.end(), [](const DetectedPerson &a, const DetectedPerson &b) {
        return a.confidence > b.confidence;
    });

    if (!currentFrame_.wifiDevices.isEmpty()) {
        currentFrame_.activityScore /= static_cast<float>(currentFrame_.wifiDevices.size());
    }

    return currentFrame_;
}

SensorFrame SensingModel::stepCsi(float dtSeconds)
{
    dtSeconds = clampf(dtSeconds, 0.001f, 0.1f);
    elapsed_ += dtSeconds;

    currentFrame_.people.clear();
    currentFrame_.accessPoints.clear();
    currentFrame_.wifiDevices.clear();
    currentFrame_.source = SensorSource::CsiUdp;
    currentFrame_.noiseLevel = noiseLevel_;
    currentFrame_.activityScore = 0.0f;
    currentFrame_.breathingBpm = breathingBpm_;
    currentFrame_.breathingConfidence = breathingConfidence_;
    currentFrame_.heartRateBpm = heartRateBpm_;
    currentFrame_.heartRateConfidence = heartRateConfidence_;
    currentFrame_.radarStatus = radarStatus_.isEmpty() ? QStringLiteral("Radar UDP: waiting on port 5600") : radarStatus_;
    currentFrame_.wallDetected = false;
    currentFrame_.wallConfidence = 0.0f;
    currentFrame_.wallStatus = QStringLiteral("Wall: waiting for CSI");
    currentFrame_.floorStatus = QStringLiteral("Floor: CSI perlu anchor/kalibrasi tingkat");
    currentFrame_.status = csiStatus_.isEmpty()
        ? QStringLiteral("Waiting for CSI UDP on port 5500")
        : csiStatus_;
    ++currentFrame_.frameNumber;

    if (csiAmplitudes_.isEmpty()) {
        return currentFrame_;
    }

    if (csiBaseline_.size() != csiAmplitudes_.size()) {
        csiBaseline_ = csiAmplitudes_;
        csiLast_ = csiAmplitudes_;
        csiVariation_.fill(0.0f, csiAmplitudes_.size());
    }

    float maxAmplitude = 1.0f;
    for (float amplitude : csiAmplitudes_) {
        maxAmplitude = std::max(maxAmplitude, std::abs(amplitude));
    }

    QVector<float> confidenceBySubcarrier;
    confidenceBySubcarrier.reserve(csiAmplitudes_.size());
    for (int i = 0; i < csiAmplitudes_.size(); ++i) {
        const float amplitude = csiAmplitudes_.at(i);
        const float delta = std::abs(amplitude - csiLast_.at(i));
        csiVariation_[i] = csiVariation_.at(i) * 0.84f + delta * 0.16f;
        csiBaseline_[i] = csiBaseline_.at(i) * 0.992f + amplitude * 0.008f;
        csiLast_[i] = amplitude;

        const float baselineDelta = std::abs(amplitude - csiBaseline_.at(i));
        const float normalizedMotion = (baselineDelta * 0.65f + csiVariation_.at(i) * 0.35f) / maxAmplitude;
        confidenceBySubcarrier.push_back(clampf((normalizedMotion - noiseLevel_ * 0.08f) * 6.0f, 0.0f, 0.99f));
    }

    const int groupCount = targetPeople_ > 0
        ? std::min(targetPeople_, confidenceBySubcarrier.size())
        : confidenceBySubcarrier.size();
    if (groupCount <= 0) {
        return currentFrame_;
    }

    const int groupSize = std::max(1, confidenceBySubcarrier.size() / groupCount);
    for (int group = 0; group < groupCount; ++group) {
        const int start = group * groupSize;
        const int end = group == groupCount - 1
            ? confidenceBySubcarrier.size()
            : std::min(confidenceBySubcarrier.size(), start + groupSize);
        if (start >= end) {
            continue;
        }

        float confidence = 0.0f;
        float amplitudeSum = 0.0f;
        for (int i = start; i < end; ++i) {
            confidence += confidenceBySubcarrier.at(i);
            amplitudeSum += std::abs(csiAmplitudes_.at(i));
        }
        confidence /= static_cast<float>(end - start);
        amplitudeSum /= static_cast<float>(end - start);
        if (confidence < 0.05f) {
            continue;
        }

        const float angle = static_cast<float>(group) / static_cast<float>(groupCount) * 2.0f * 3.14159265f;
        const float radius = 1.6f + clampf(1.0f - amplitudeSum / maxAmplitude, 0.0f, 1.0f) * 3.4f;
        const float wobble = std::sin(elapsed_ * 2.2f + angle) * 0.20f;

        DetectedPerson detected;
        detected.id = 1000 + group;
        detected.label = QStringLiteral("CSI %1-%2").arg(start).arg(end - 1);
        detected.floorLabel = QStringLiteral("Unknown");
        detected.floorConfidence = 0.0f;
        detected.x = std::cos(angle + wobble) * radius;
        detected.y = std::sin(angle + wobble) * radius;
        detected.distanceMeters = std::sqrt(detected.x * detected.x + detected.y * detected.y);
        detected.confidence = confidence;
        detected.posture = postureForMotion(confidence, confidence, group);
        detected.postureConfidence = clampf(confidence * 0.68f, 0.0f, 0.88f);
        const float widthScore = clampf(amplitudeSum / maxAmplitude, 0.0f, 1.0f);
        assignBodyShape(detected, confidence, widthScore, confidence * 0.68f);
        detected.speed = confidence;
        detected.signalDb = -90.0f + confidence * 45.0f;
        currentFrame_.activityScore += confidence;
        currentFrame_.people.push_back(detected);
    }

    if (!currentFrame_.people.isEmpty()) {
        currentFrame_.activityScore /= static_cast<float>(currentFrame_.people.size());
    }
    applyBreathingToPeople();
    updateWallEstimateFromCsi();

    return currentFrame_;
}

SensorFrame SensingModel::stepMmWaveRadar(float dtSeconds)
{
    dtSeconds = clampf(dtSeconds, 0.001f, 0.1f);
    elapsed_ += dtSeconds;

    currentFrame_.people.clear();
    currentFrame_.accessPoints.clear();
    currentFrame_.source = SensorSource::MmWaveRadar;
    currentFrame_.noiseLevel = noiseLevel_;
    currentFrame_.activityScore = 0.0f;
    currentFrame_.breathingBpm = breathingBpm_;
    currentFrame_.breathingConfidence = breathingConfidence_;
    currentFrame_.heartRateBpm = heartRateBpm_;
    currentFrame_.heartRateConfidence = heartRateConfidence_;
    currentFrame_.radarStatus = radarStatus_.isEmpty() ? QStringLiteral("mmWave radar: waiting on UDP port 5600") : radarStatus_;
    currentFrame_.status = radarStatus_.isEmpty() ? QStringLiteral("mmWave radar not detected") : QStringLiteral("mmWave radar stream active");
    ++currentFrame_.frameNumber;

    if (radarTarget_.valid) {
        float floorConfidence = 0.0f;
        const QString floor = floorForRadarZ(radarTarget_.z, &floorConfidence);
        currentFrame_.floorStatus = QStringLiteral("Radar floor: %1 dari z=%2 m (%3%)")
            .arg(floor)
            .arg(radarTarget_.z, 0, 'f', 2)
            .arg(floorConfidence * 100.0f, 0, 'f', 0);
    } else {
        currentFrame_.floorStatus = QStringLiteral("Floor: radar perlu z/height/elevation untuk atas/bawah");
    }

    updateWallEstimateFromRadar();
    applyBreathingToPeople();

    if (radarTarget_.valid && !radarStatus_.startsWith(QStringLiteral("Local Wi-Fi"))) {
        float floorConfidence = 0.0f;
        const QString floor = floorForRadarZ(radarTarget_.z, &floorConfidence);

        DetectedPerson detected;
        detected.id = 2000;
        detected.label = QStringLiteral("mmWave Target");
        detected.floorLabel = floor;
        detected.floorConfidence = floorConfidence;
        detected.x = radarTarget_.x;
        detected.y = radarTarget_.y;
        detected.verticalMeters = radarTarget_.z;
        detected.distanceMeters = std::sqrt(detected.x * detected.x + detected.y * detected.y + detected.verticalMeters * detected.verticalMeters);
        detected.confidence = std::max(radarTarget_.confidence, breathingConfidence_);
        detected.posture = breathingConfidence_ > 0.25f ? QStringLiteral("Sleeping") : QStringLiteral("Unknown");
        detected.postureConfidence = breathingConfidence_ * 0.60f;
        detected.breathingBpm = breathingBpm_;
        detected.breathingConfidence = breathingConfidence_;
        detected.heartRateBpm = heartRateBpm_;
        detected.heartRateConfidence = heartRateConfidence_;
        detected.signalDb = -90.0f + detected.confidence * 45.0f;
        assignBodyShape(detected, floor == QStringLiteral("Paras sensor") ? 0.45f : 0.72f, detected.confidence, detected.confidence);
        currentFrame_.activityScore = detected.confidence;
        currentFrame_.people.push_back(detected);
    } else if (radarSamples_.size() >= 16 && !radarStatus_.startsWith(QStringLiteral("Local Wi-Fi"))) {
        float mean = 0.0f;
        float maxValue = 0.0f;
        for (float sample : radarSamples_) {
            const float value = std::abs(sample);
            mean += value;
            maxValue = std::max(maxValue, value);
        }
        mean /= static_cast<float>(radarSamples_.size());
        const float spread = mean > 0.0001f ? clampf(maxValue / mean / 6.0f, 0.0f, 1.0f) : 0.0f;

        DetectedPerson detected;
        detected.id = 2000;
        detected.label = QStringLiteral("mmWave Target");
        detected.floorLabel = QStringLiteral("Unknown");
        detected.floorConfidence = 0.0f;
        detected.x = 0.0f;
        detected.y = 2.2f;
        detected.distanceMeters = std::sqrt(detected.x * detected.x + detected.y * detected.y);
        detected.confidence = std::max(currentFrame_.wallConfidence, breathingConfidence_);
        detected.posture = breathingConfidence_ > 0.25f ? QStringLiteral("Sleeping") : QStringLiteral("Unknown");
        detected.postureConfidence = breathingConfidence_ * 0.60f;
        detected.breathingBpm = breathingBpm_;
        detected.breathingConfidence = breathingConfidence_;
        detected.heartRateBpm = heartRateBpm_;
        detected.heartRateConfidence = heartRateConfidence_;
        assignBodyShape(detected, spread < 0.45f ? 0.35f : 0.72f, spread, detected.confidence);
        currentFrame_.people.push_back(detected);
    }

    return currentFrame_;
}

void SensingModel::updateBreathingEstimate()
{
    const QString sourceLabel = radarStatus_.startsWith(QStringLiteral("Local Wi-Fi"))
        ? QStringLiteral("Local Wi-Fi breathing")
        : QStringLiteral("Radar UDP");

    if (radarSamples_.size() < 80) {
        breathingConfidence_ = 0.0f;
        return;
    }

    float mean = 0.0f;
    for (float sample : radarSamples_) {
        mean += sample;
    }
    mean /= static_cast<float>(radarSamples_.size());

    float energy = 0.0f;
    int peaks = 0;
    for (int i = 1; i + 1 < radarSamples_.size(); ++i) {
        const float prev = radarSamples_.at(i - 1) - mean;
        const float value = radarSamples_.at(i) - mean;
        const float next = radarSamples_.at(i + 1) - mean;
        energy += std::abs(value);
        if (value > prev && value > next && value > 0.015f) {
            ++peaks;
            i += 4;
        }
    }

    const float windowSeconds = static_cast<float>(radarSamples_.size()) / kRadarSampleRateHz;
    const float bpm = windowSeconds > 0.0f ? static_cast<float>(peaks) * 60.0f / windowSeconds : 0.0f;
    const float averageEnergy = energy / static_cast<float>(radarSamples_.size());

    if (bpm >= 6.0f && bpm <= 35.0f && averageEnergy > 0.005f) {
        breathingBpm_ = breathingBpm_ <= 0.0f ? bpm : breathingBpm_ * 0.72f + bpm * 0.28f;
        breathingConfidence_ = clampf(averageEnergy * 18.0f, 0.15f, 0.98f);
        radarStatus_ = QStringLiteral("%1: breathing %2 bpm").arg(sourceLabel).arg(breathingBpm_, 0, 'f', 1);
    } else {
        breathingConfidence_ *= 0.94f;
        radarStatus_ = QStringLiteral("%1: signal received, no stable breathing").arg(sourceLabel);
    }
}

void SensingModel::applyBreathingToPeople()
{
    currentFrame_.breathingBpm = breathingBpm_;
    currentFrame_.breathingConfidence = breathingConfidence_;
    currentFrame_.heartRateBpm = heartRateBpm_;
    currentFrame_.heartRateConfidence = heartRateConfidence_;
    currentFrame_.radarStatus = radarStatus_.isEmpty() ? QStringLiteral("Radar UDP: waiting on port 5600") : radarStatus_;

    if (breathingConfidence_ <= 0.05f) {
        return;
    }

    for (DetectedPerson &person : currentFrame_.people) {
        person.breathingBpm = breathingBpm_;
        person.breathingConfidence = breathingConfidence_;
        person.heartRateBpm = heartRateBpm_;
        person.heartRateConfidence = heartRateConfidence_;
        if (person.posture == QStringLiteral("Unknown") && breathingBpm_ > 0.0f) {
            person.posture = QStringLiteral("Sleeping");
            person.postureConfidence = breathingConfidence_ * 0.55f;
        }
    }
}

void SensingModel::updateWallEstimateFromRssi()
{
    if (wifiAccessPoints_.isEmpty()) {
        currentFrame_.wallStatus = QStringLiteral("Wall: no RSSI scan data");
        return;
    }

    float signalSum = 0.0f;
    int weakCount = 0;
    for (const WifiAccessPoint &ap : wifiAccessPoints_) {
        signalSum += static_cast<float>(ap.signalPercent);
        if (ap.signalPercent < 45) {
            ++weakCount;
        }
    }

    const float averageSignal = signalSum / static_cast<float>(wifiAccessPoints_.size());
    const float weakRatio = static_cast<float>(weakCount) / static_cast<float>(wifiAccessPoints_.size());
    const float attenuation = clampf((62.0f - averageSignal) / 42.0f, 0.0f, 1.0f);
    const float confidence = clampf(attenuation * 0.70f + weakRatio * 0.30f, 0.0f, 0.95f);

    currentFrame_.wallDetected = confidence > 0.48f;
    currentFrame_.wallConfidence = confidence;
    currentFrame_.wallStatus = currentFrame_.wallDetected
        ? QStringLiteral("Wall/obstacle possible from RSSI attenuation (%1%)").arg(static_cast<int>(confidence * 100.0f))
        : QStringLiteral("Wall: RSSI attenuation low (%1%)").arg(static_cast<int>(confidence * 100.0f));
}

void SensingModel::updateFloorEstimateFromRssi()
{
    float upstairsScore = 0.0f;
    float downstairsScore = 0.0f;
    int knownAnchors = 0;

    for (const WifiAccessPoint &ap : wifiAccessPoints_) {
        if (ap.floorLabel == QStringLiteral("Tingkat atas")) {
            upstairsScore += static_cast<float>(ap.signalPercent);
            ++knownAnchors;
        } else if (ap.floorLabel == QStringLiteral("Tingkat bawah")) {
            downstairsScore += static_cast<float>(ap.signalPercent);
            ++knownAnchors;
        }
    }

    if (knownAnchors == 0) {
        currentFrame_.floorStatus = QStringLiteral("Floor: anchor AP belum dikesan");
        return;
    }

    const float total = upstairsScore + downstairsScore;
    if (total <= 0.01f) {
        currentFrame_.floorStatus = QStringLiteral("Floor: signal anchor terlalu lemah");
        return;
    }

    const float difference = std::abs(upstairsScore - downstairsScore);
    const float confidence = clampf(difference / std::max(upstairsScore, downstairsScore), 0.0f, 0.99f);
    if (difference < 8.0f || confidence < 0.18f) {
        currentFrame_.floorStatus = QStringLiteral("Floor: campur/tidak jelas (atas %1%, bawah %2%)")
            .arg(upstairsScore, 0, 'f', 0)
            .arg(downstairsScore, 0, 'f', 0);
        return;
    }

    const QString floor = upstairsScore > downstairsScore ? QStringLiteral("Tingkat atas") : QStringLiteral("Tingkat bawah");
    currentFrame_.floorStatus = QStringLiteral("Floor: kemungkinan %1 (%2%, atas %3%, bawah %4%)")
        .arg(floor)
        .arg(confidence * 100.0f, 0, 'f', 0)
        .arg(upstairsScore, 0, 'f', 0)
        .arg(downstairsScore, 0, 'f', 0);
}

void SensingModel::updateWallEstimateFromCsi()
{
    if (csiVariation_.isEmpty()) {
        currentFrame_.wallStatus = QStringLiteral("Wall: no CSI stream");
        return;
    }

    float variationSum = 0.0f;
    float amplitudeSum = 0.0f;
    for (int i = 0; i < csiVariation_.size(); ++i) {
        variationSum += csiVariation_.at(i);
        amplitudeSum += i < csiAmplitudes_.size() ? std::abs(csiAmplitudes_.at(i)) : 0.0f;
    }

    const float averageVariation = variationSum / static_cast<float>(csiVariation_.size());
    const float averageAmplitude = amplitudeSum / static_cast<float>(std::max(1, csiVariation_.size()));
    const float multipathScore = clampf(averageVariation / std::max(1.0f, averageAmplitude * 0.18f), 0.0f, 1.0f);

    currentFrame_.wallDetected = multipathScore > 0.42f;
    currentFrame_.wallConfidence = multipathScore;
    currentFrame_.wallStatus = currentFrame_.wallDetected
        ? QStringLiteral("Wall/obstacle possible from CSI multipath (%1%)").arg(static_cast<int>(multipathScore * 100.0f))
        : QStringLiteral("Wall: CSI multipath low (%1%)").arg(static_cast<int>(multipathScore * 100.0f));
}

void SensingModel::updateWallEstimateFromRadar()
{
    if (radarStatus_.startsWith(QStringLiteral("Local Wi-Fi"))) {
        currentFrame_.wallDetected = false;
        currentFrame_.wallConfidence = 0.0f;
        currentFrame_.wallStatus = QStringLiteral("Wall: mmWave radar not detected");
        return;
    }

    if (radarSamples_.size() < 16) {
        currentFrame_.wallDetected = false;
        currentFrame_.wallConfidence = 0.0f;
        currentFrame_.wallStatus = QStringLiteral("Wall: no mmWave radar stream");
        return;
    }

    float maxValue = 0.0f;
    float mean = 0.0f;
    for (float sample : radarSamples_) {
        const float value = std::abs(sample);
        maxValue = std::max(maxValue, value);
        mean += value;
    }
    mean /= static_cast<float>(radarSamples_.size());

    const float peakRatio = mean > 0.0001f ? maxValue / mean : 0.0f;
    const float confidence = clampf((peakRatio - 2.2f) / 5.0f, 0.0f, 0.98f);

    currentFrame_.wallDetected = confidence > 0.35f;
    currentFrame_.wallConfidence = confidence;
    currentFrame_.wallStatus = currentFrame_.wallDetected
        ? QStringLiteral("Wall/flat reflector possible from mmWave profile (%1%)").arg(static_cast<int>(confidence * 100.0f))
        : QStringLiteral("Wall: mmWave reflector weak (%1%)").arg(static_cast<int>(confidence * 100.0f));
}

void SensingModel::assignBodyShape(DetectedPerson &person, float verticalScore, float widthScore, float confidence) const
{
    confidence = clampf(confidence, 0.0f, 0.95f);
    verticalScore = clampf(verticalScore, 0.0f, 1.0f);
    widthScore = clampf(widthScore, 0.0f, 1.0f);

    if (confidence < 0.12f) {
        person.bodyShape = QStringLiteral("Unknown");
        person.bodyShapeConfidence = confidence;
        return;
    }

    if (person.posture == QStringLiteral("Lying") || person.posture == QStringLiteral("Sleeping")) {
        person.bodyShape = widthScore > 0.58f ? QStringLiteral("Lying-wide") : QStringLiteral("Lying-narrow");
    } else if (verticalScore > 0.68f) {
        person.bodyShape = widthScore > 0.62f ? QStringLiteral("Standing-large") : QStringLiteral("Standing-tall");
    } else if (verticalScore > 0.38f) {
        person.bodyShape = widthScore > 0.58f ? QStringLiteral("Medium-wide") : QStringLiteral("Medium");
    } else {
        person.bodyShape = widthScore > 0.60f ? QStringLiteral("Large") : QStringLiteral("Small");
    }

    person.bodyShapeConfidence = confidence;
}

void SensingModel::ensurePersonCount()
{
    while (simPeople_.size() < targetPeople_) {
        addPerson();
    }
    while (simPeople_.size() > targetPeople_) {
        simPeople_.removeLast();
    }
}

void SensingModel::addPerson()
{
    SimPerson person;
    person.id = nextId_++;
    person.x = randomRange(-3.5f, 3.5f);
    person.y = randomRange(-3.5f, 3.5f);
    person.vx = randomRange(-0.55f, 0.55f);
    person.vy = randomRange(-0.55f, 0.55f);
    person.phase = randomRange(0.0f, 6.28318f);
    simPeople_.push_back(person);
}

void SensingModel::rebuildWifiTracks(const QVector<WifiAccessPoint> &accessPoints)
{
    for (auto it = wifiTracks_.begin(); it != wifiTracks_.end(); ++it) {
        it->missedScans += 1;
    }

    QHash<QString, bool> seen;
    for (const WifiAccessPoint &ap : accessPoints) {
        if (ap.bssid.isEmpty()) {
            continue;
        }

        seen.insert(ap.bssid, true);
        WifiTrack track = wifiTracks_.value(ap.bssid);
        if (track.stableId == 0) {
            track.stableId = nextWifiId_++;
            track.angle = stableAngleForKey(ap.bssid);
            track.baselineSignal = static_cast<float>(ap.signalPercent);
            track.lastSignal = static_cast<float>(ap.signalPercent);
        }
        track.ap = ap;
        track.ap.floorLabel = floorForSsid(ap.ssid);
        track.ap.floorConfidence = track.ap.floorLabel == QStringLiteral("Unknown") ? 0.0f : 0.90f;
        track.missedScans = 0;
        wifiTracks_.insert(ap.bssid, track);
    }

    const QList<QString> keys = wifiTracks_.keys();
    for (const QString &key : keys) {
        if (!seen.contains(key) && wifiTracks_.value(key).missedScans > kWifiTrackMissLimit) {
            wifiTracks_.remove(key);
        }
    }

    wifiAccessPoints_.clear();
    QVector<WifiTrack> tracks = wifiTracks_.values().toVector();
    std::sort(tracks.begin(), tracks.end(), [](const WifiTrack &a, const WifiTrack &b) {
        return a.ap.signalPercent > b.ap.signalPercent;
    });

    for (const WifiTrack &track : tracks) {
        wifiAccessPoints_.push_back(track.ap);
    }
}
