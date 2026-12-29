#include "project/ProjectSerializer.h"

#include "timeline/Validation.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSaveFile>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <limits>

namespace studioflow::project {

namespace {

using timeline::AssetEntry;
using timeline::AssetFingerprint;
using timeline::CanvasSize;
using timeline::Clip;
using timeline::EntityId;
using timeline::ErrorCode;
using timeline::Marker;
using timeline::MediaAvailability;
using timeline::MediaProbeInfo;
using timeline::MediaRef;
using timeline::RationalRate;
using timeline::RationalTime;
using timeline::Sequence;
using timeline::TimeRange;
using timeline::Track;
using timeline::TrackKind;
using timeline::Transform;
using timeline::Transition;
using timeline::TransitionKind;

QString nowUtcIso() {
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

QJsonObject copyExtras(const QJsonObject &obj, const QSet<QString> &knownKeys) {
    QJsonObject extras;
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        if (!knownKeys.contains(it.key())) {
            extras.insert(it.key(), it.value());
        }
    }
    return extras;
}

void mergeExtras(QJsonObject &target, const QJsonObject &extras) {
    for (auto it = extras.constBegin(); it != extras.constEnd(); ++it) {
        if (!target.contains(it.key())) {
            target.insert(it.key(), it.value());
        }
    }
}

Result<int64_t> readInt64(const QJsonObject &obj, const QString &key) {
    if (!obj.contains(key)) {
        return Result<int64_t>::failure(
            ErrorCode::SchemaError,
            "Missing required integer field '" + key.toStdString() + "'."
        );
    }
    const QJsonValue v = obj.value(key);
    // Support both JSON numbers (within safe IEEE-754 integer range) and decimal strings
    // so full 64-bit values round-trip cleanly without double precision loss.
    if (v.isString()) {
        bool ok = false;
        const qlonglong parsed = v.toString().toLongLong(&ok);
        if (!ok) {
            return Result<int64_t>::failure(
                ErrorCode::SchemaError,
                "Invalid integer string for field '" + key.toStdString() + "'."
            );
        }
        return Result<int64_t>::success(static_cast<int64_t>(parsed));
    }
    if (!v.isDouble()) {
        return Result<int64_t>::failure(
            ErrorCode::SchemaError,
            "Field '" + key.toStdString() + "' must be an integer."
        );
    }
    const double d = v.toDouble();
    if (!std::isfinite(d) || std::floor(d) != d) {
        return Result<int64_t>::failure(
            ErrorCode::SchemaError,
            "Field '" + key.toStdString() + "' must be an exact integer."
        );
    }
    // Reject values outside IEEE-754 exact integer range (2^53) when encoded as JSON number.
    constexpr double kMaxSafeInt = 9007199254740991.0;
    if (d < -kMaxSafeInt || d > kMaxSafeInt) {
        return Result<int64_t>::failure(
            ErrorCode::SchemaError,
            "Field '" + key.toStdString() + "' exceeds safe JSON integer precision; encode as string."
        );
    }
    return Result<int64_t>::success(static_cast<int64_t>(d));
}

QJsonValue encodeInt64(int64_t value) {
    constexpr int64_t kMaxSafeInt = 9007199254740991LL;
    if (value < -kMaxSafeInt || value > kMaxSafeInt) {
        return QJsonValue(QString::number(value));
    }
    return QJsonValue(static_cast<double>(value));
}

Result<double> readFiniteDouble(const QJsonObject &obj, const QString &key, double defaultVal) {
    if (!obj.contains(key)) {
        return Result<double>::success(defaultVal);
    }
    const QJsonValue v = obj.value(key);
    if (!v.isDouble()) {
        return Result<double>::failure(
            ErrorCode::SchemaError,
            "Field '" + key.toStdString() + "' must be a number."
        );
    }
    const double d = v.toDouble();
    if (!std::isfinite(d)) {
        return Result<double>::failure(
            ErrorCode::SchemaError,
            "Field '" + key.toStdString() + "' must be finite."
        );
    }
    return Result<double>::success(d);
}

Result<std::string> readRequiredString(const QJsonObject &obj, const QString &key) {
    if (!obj.contains(key) || !obj.value(key).isString()) {
        return Result<std::string>::failure(
            ErrorCode::SchemaError,
            "Missing or invalid string field '" + key.toStdString() + "'."
        );
    }
    const std::string s = obj.value(key).toString().toStdString();
    if (s.empty()) {
        return Result<std::string>::failure(
            ErrorCode::SchemaError,
            "Field '" + key.toStdString() + "' must not be empty."
        );
    }
    return Result<std::string>::success(s);
}

Result<bool> readOptionalBool(const QJsonObject &obj, const QString &key, bool defaultVal) {
    if (!obj.contains(key)) {
        return Result<bool>::success(defaultVal);
    }
    const QJsonValue v = obj.value(key);
    if (!v.isBool()) {
        return Result<bool>::failure(
            ErrorCode::SchemaError,
            "Field '" + key.toStdString() + "' must be a boolean."
        );
    }
    return Result<bool>::success(v.toBool());
}

std::string readOptionalString(const QJsonObject &obj, const QString &key) {
    const QJsonValue v = obj.value(key);
    return v.isString() ? v.toString().toStdString() : std::string{};
}

QJsonObject writeRationalTime(const RationalTime &t) {
    QJsonObject obj;
    obj.insert(QStringLiteral("value"), encodeInt64(t.value));
    obj.insert(QStringLiteral("timescale"), encodeInt64(t.timescale));
    return obj;
}

Result<RationalTime> readRationalTime(const QJsonValue &val, const QString &fieldName) {
    if (!val.isObject()) {
        return Result<RationalTime>::failure(
            ErrorCode::SchemaError,
            "Field '" + fieldName.toStdString() + "' must be a RationalTime object."
        );
    }
    const QJsonObject obj = val.toObject();
    const auto v = readInt64(obj, QStringLiteral("value"));
    if (!v.ok()) {
        return Result<RationalTime>::failure(ErrorCode::SchemaError, v.error->message);
    }
    const auto ts = readInt64(obj, QStringLiteral("timescale"));
    if (!ts.ok()) {
        return Result<RationalTime>::failure(ErrorCode::SchemaError, ts.error->message);
    }
    if (*ts.value <= 0) {
        return Result<RationalTime>::failure(
            ErrorCode::InvalidTime,
            "Field '" + fieldName.toStdString() + ".timescale' must be positive."
        );
    }
    return Result<RationalTime>::success(RationalTime{*v.value, *ts.value});
}

QJsonObject writeRationalRate(const RationalRate &r) {
    QJsonObject obj;
    obj.insert(QStringLiteral("num"), encodeInt64(r.num));
    obj.insert(QStringLiteral("den"), encodeInt64(r.den));
    return obj;
}

Result<RationalRate> readRationalRate(const QJsonValue &val, const QString &fieldName) {
    if (!val.isObject()) {
        return Result<RationalRate>::failure(
            ErrorCode::SchemaError,
            "Field '" + fieldName.toStdString() + "' must be a RationalRate object."
        );
    }
    const QJsonObject obj = val.toObject();
    const auto num = readInt64(obj, QStringLiteral("num"));
    if (!num.ok()) {
        return Result<RationalRate>::failure(ErrorCode::SchemaError, num.error->message);
    }
    const auto den = readInt64(obj, QStringLiteral("den"));
    if (!den.ok()) {
        return Result<RationalRate>::failure(ErrorCode::SchemaError, den.error->message);
    }
    if (*den.value <= 0) {
        return Result<RationalRate>::failure(
            ErrorCode::InvalidTime,
            "Field '" + fieldName.toStdString() + ".den' must be positive."
        );
    }
    return Result<RationalRate>::success(RationalRate{*num.value, *den.value});
}

QJsonObject writeTimeRange(const TimeRange &r) {
    QJsonObject obj;
    obj.insert(QStringLiteral("start"), writeRationalTime(r.start));
    obj.insert(QStringLiteral("duration"), writeRationalTime(r.duration));
    return obj;
}

Result<TimeRange> readTimeRange(const QJsonValue &val, const QString &fieldName) {
    if (!val.isObject()) {
        return Result<TimeRange>::failure(
            ErrorCode::SchemaError,
            "Field '" + fieldName.toStdString() + "' must be a TimeRange object."
        );
    }
    const QJsonObject obj = val.toObject();
    const auto start = readRationalTime(obj.value(QStringLiteral("start")), fieldName + QStringLiteral(".start"));
    if (!start.ok()) {
        return Result<TimeRange>::failure(start.error->code, start.error->message);
    }
    const auto dur = readRationalTime(obj.value(QStringLiteral("duration")), fieldName + QStringLiteral(".duration"));
    if (!dur.ok()) {
        return Result<TimeRange>::failure(dur.error->code, dur.error->message);
    }
    return Result<TimeRange>::success(TimeRange{*start.value, *dur.value});
}

QString availabilityToString(MediaAvailability a) {
    switch (a) {
    case MediaAvailability::PendingProbe: return QStringLiteral("pending_probe");
    case MediaAvailability::Online: return QStringLiteral("online");
    case MediaAvailability::ProxyOnly: return QStringLiteral("proxy_only");
    case MediaAvailability::Offline: return QStringLiteral("offline");
    case MediaAvailability::Error: return QStringLiteral("error");
    }
    return QStringLiteral("pending_probe");
}

Result<MediaAvailability> parseAvailability(const QString &s) {
    if (s == QStringLiteral("pending_probe")) return Result<MediaAvailability>::success(MediaAvailability::PendingProbe);
    if (s == QStringLiteral("online")) return Result<MediaAvailability>::success(MediaAvailability::Online);
    if (s == QStringLiteral("proxy_only")) return Result<MediaAvailability>::success(MediaAvailability::ProxyOnly);
    if (s == QStringLiteral("offline")) return Result<MediaAvailability>::success(MediaAvailability::Offline);
    if (s == QStringLiteral("error")) return Result<MediaAvailability>::success(MediaAvailability::Error);
    return Result<MediaAvailability>::failure(
        ErrorCode::SchemaError,
        "Unknown media availability value '" + s.toStdString() + "'."
    );
}

QString trackKindToString(TrackKind k) {
    switch (k) {
    case TrackKind::Video: return QStringLiteral("video");
    case TrackKind::Audio: return QStringLiteral("audio");
    case TrackKind::Subtitle: return QStringLiteral("subtitle");
    }
    return QStringLiteral("video");
}

Result<TrackKind> parseTrackKind(const QString &s) {
    if (s == QStringLiteral("video")) return Result<TrackKind>::success(TrackKind::Video);
    if (s == QStringLiteral("audio")) return Result<TrackKind>::success(TrackKind::Audio);
    if (s == QStringLiteral("subtitle")) return Result<TrackKind>::success(TrackKind::Subtitle);
    return Result<TrackKind>::failure(
        ErrorCode::SchemaError,
        "Unknown track kind '" + s.toStdString() + "'."
    );
}

QString transitionKindToString(TransitionKind k) {
    switch (k) {
    case TransitionKind::CrossDissolve: return QStringLiteral("cross_dissolve");
    case TransitionKind::DipToBlack: return QStringLiteral("dip_to_black");
    case TransitionKind::Wipe: return QStringLiteral("wipe");
    }
    return QStringLiteral("cross_dissolve");
}

Result<TransitionKind> parseTransitionKind(const QString &s) {
    if (s == QStringLiteral("cross_dissolve")) return Result<TransitionKind>::success(TransitionKind::CrossDissolve);
    if (s == QStringLiteral("dip_to_black")) return Result<TransitionKind>::success(TransitionKind::DipToBlack);
    if (s == QStringLiteral("wipe")) return Result<TransitionKind>::success(TransitionKind::Wipe);
    return Result<TransitionKind>::failure(
        ErrorCode::SchemaError,
        "Unknown transition kind '" + s.toStdString() + "'."
    );
}

QJsonObject writeTransform(const Transform &t) {
    QJsonObject obj;
    obj.insert(QStringLiteral("position_x"), t.positionX);
    obj.insert(QStringLiteral("position_y"), t.positionY);
    obj.insert(QStringLiteral("scale_x"), t.scaleX);
    obj.insert(QStringLiteral("scale_y"), t.scaleY);
    obj.insert(QStringLiteral("rotation_deg"), t.rotationDeg);
    obj.insert(QStringLiteral("opacity"), t.opacity);
    obj.insert(QStringLiteral("crop_left"), t.cropLeft);
    obj.insert(QStringLiteral("crop_right"), t.cropRight);
    obj.insert(QStringLiteral("crop_top"), t.cropTop);
    obj.insert(QStringLiteral("crop_bottom"), t.cropBottom);
    return obj;
}

Result<Transform> readTransform(const QJsonObject &obj) {
    Transform t;
    const auto px = readFiniteDouble(obj, QStringLiteral("position_x"), 0.0);
    const auto py = readFiniteDouble(obj, QStringLiteral("position_y"), 0.0);
    const auto sx = readFiniteDouble(obj, QStringLiteral("scale_x"), 1.0);
    const auto sy = readFiniteDouble(obj, QStringLiteral("scale_y"), 1.0);
    const auto rot = readFiniteDouble(obj, QStringLiteral("rotation_deg"), 0.0);
    const auto op = readFiniteDouble(obj, QStringLiteral("opacity"), 1.0);
    const auto cl = readFiniteDouble(obj, QStringLiteral("crop_left"), 0.0);
    const auto cr = readFiniteDouble(obj, QStringLiteral("crop_right"), 0.0);
    const auto ct = readFiniteDouble(obj, QStringLiteral("crop_top"), 0.0);
    const auto cb = readFiniteDouble(obj, QStringLiteral("crop_bottom"), 0.0);
    if (!px.ok()) return Result<Transform>::failure(ErrorCode::SchemaError, px.error->message);
    if (!py.ok()) return Result<Transform>::failure(ErrorCode::SchemaError, py.error->message);
    if (!sx.ok()) return Result<Transform>::failure(ErrorCode::SchemaError, sx.error->message);
    if (!sy.ok()) return Result<Transform>::failure(ErrorCode::SchemaError, sy.error->message);
    if (!rot.ok()) return Result<Transform>::failure(ErrorCode::SchemaError, rot.error->message);
    if (!op.ok()) return Result<Transform>::failure(ErrorCode::SchemaError, op.error->message);
    if (!cl.ok()) return Result<Transform>::failure(ErrorCode::SchemaError, cl.error->message);
    if (!cr.ok()) return Result<Transform>::failure(ErrorCode::SchemaError, cr.error->message);
    if (!ct.ok()) return Result<Transform>::failure(ErrorCode::SchemaError, ct.error->message);
    if (!cb.ok()) return Result<Transform>::failure(ErrorCode::SchemaError, cb.error->message);
    t.positionX = *px.value;
    t.positionY = *py.value;
    t.scaleX = *sx.value;
    t.scaleY = *sy.value;
    t.rotationDeg = *rot.value;
    t.opacity = *op.value;
    t.cropLeft = *cl.value;
    t.cropRight = *cr.value;
    t.cropTop = *ct.value;
    t.cropBottom = *cb.value;
    return Result<Transform>::success(t);
}

QJsonObject writeMarker(const Marker &m) {
    QJsonObject obj;
    obj.insert(QStringLiteral("id"), QString::fromStdString(m.id));
    obj.insert(QStringLiteral("name"), QString::fromStdString(m.name));
    obj.insert(QStringLiteral("position"), writeRationalTime(m.position));
    obj.insert(QStringLiteral("duration"), writeRationalTime(m.duration));
    obj.insert(QStringLiteral("color_hex"), QString::fromStdString(m.colorHex));
    obj.insert(QStringLiteral("note"), QString::fromStdString(m.note));
    mergeExtras(obj, m.extraFields);
    return obj;
}

Result<Marker> readMarker(const QJsonObject &obj) {
    static const QSet<QString> kKnown = {
        QStringLiteral("id"),
        QStringLiteral("name"),
        QStringLiteral("position"),
        QStringLiteral("duration"),
        QStringLiteral("color_hex"),
        QStringLiteral("note"),
    };
    const auto id = readRequiredString(obj, QStringLiteral("id"));
    if (!id.ok()) return Result<Marker>::failure(id.error->code, id.error->message);
    const auto pos = readRationalTime(obj.value(QStringLiteral("position")), QStringLiteral("marker.position"));
    if (!pos.ok()) return Result<Marker>::failure(pos.error->code, pos.error->message);
    const auto dur = readRationalTime(obj.value(QStringLiteral("duration")), QStringLiteral("marker.duration"));
    if (!dur.ok()) return Result<Marker>::failure(dur.error->code, dur.error->message);

    Marker m;
    m.id = *id.value;
    m.name = readOptionalString(obj, QStringLiteral("name"));
    m.position = *pos.value;
    m.duration = *dur.value;
    const std::string color = readOptionalString(obj, QStringLiteral("color_hex"));
    m.colorHex = color.empty() ? "#3B82F6" : color;
    m.note = readOptionalString(obj, QStringLiteral("note"));
    m.extraFields = copyExtras(obj, kKnown);
    return Result<Marker>::success(std::move(m));
}

QJsonObject writeAsset(const AssetEntry &a) {
    QJsonObject fp;
    fp.insert(QStringLiteral("size_bytes"), encodeInt64(a.fingerprint.sizeBytes));
    fp.insert(QStringLiteral("fast_hash"), QString::fromStdString(a.fingerprint.fastHash));
    fp.insert(QStringLiteral("checksum_sha256"), QString::fromStdString(a.fingerprint.checksumSha256));

    QJsonObject probe;
    if (a.probe.frameRate.has_value()) {
        probe.insert(QStringLiteral("frame_rate"), writeRationalRate(*a.probe.frameRate));
    }
    if (a.probe.durationRange.has_value()) {
        probe.insert(QStringLiteral("duration_range"), writeTimeRange(*a.probe.durationRange));
    }
    probe.insert(QStringLiteral("width"), a.probe.width);
    probe.insert(QStringLiteral("height"), a.probe.height);
    probe.insert(QStringLiteral("sample_rate"), a.probe.sampleRate);
    probe.insert(QStringLiteral("audio_channels"), a.probe.audioChannels);
    probe.insert(QStringLiteral("codec"), QString::fromStdString(a.probe.codec));
    probe.insert(QStringLiteral("color_space"), QString::fromStdString(a.probe.colorSpace));
    probe.insert(QStringLiteral("is_vfr"), a.probe.isVfr);
    probe.insert(QStringLiteral("has_video"), a.probe.hasVideo);
    probe.insert(QStringLiteral("has_audio"), a.probe.hasAudio);

    QJsonObject obj;
    obj.insert(QStringLiteral("id"), QString::fromStdString(a.id));
    if (a.backendAssetId.has_value()) {
        obj.insert(QStringLiteral("backend_asset_id"), QString::fromStdString(*a.backendAssetId));
    }
    obj.insert(QStringLiteral("display_name"), QString::fromStdString(a.displayName));
    obj.insert(QStringLiteral("uri"), QString::fromStdString(a.uri));
    obj.insert(QStringLiteral("relative_hint"), QString::fromStdString(a.relativeHint));
    obj.insert(QStringLiteral("proxy_uri"), QString::fromStdString(a.proxyUri));
    obj.insert(QStringLiteral("availability"), availabilityToString(a.availability));
    obj.insert(QStringLiteral("fingerprint"), fp);
    obj.insert(QStringLiteral("probe"), probe);
    mergeExtras(obj, a.extraFields);
    return obj;
}

Result<AssetEntry> readAsset(const QJsonObject &obj) {
    static const QSet<QString> kKnown = {
        QStringLiteral("id"),
        QStringLiteral("backend_asset_id"),
        QStringLiteral("display_name"),
        QStringLiteral("uri"),
        QStringLiteral("relative_hint"),
        QStringLiteral("proxy_uri"),
        QStringLiteral("availability"),
        QStringLiteral("fingerprint"),
        QStringLiteral("probe"),
    };

    const auto id = readRequiredString(obj, QStringLiteral("id"));
    if (!id.ok()) return Result<AssetEntry>::failure(id.error->code, id.error->message);

    AssetEntry a;
    a.id = *id.value;
    if (obj.contains(QStringLiteral("backend_asset_id")) && obj.value(QStringLiteral("backend_asset_id")).isString()) {
        a.backendAssetId = obj.value(QStringLiteral("backend_asset_id")).toString().toStdString();
    }
    a.displayName = readOptionalString(obj, QStringLiteral("display_name"));
    a.uri = readOptionalString(obj, QStringLiteral("uri"));
    a.relativeHint = readOptionalString(obj, QStringLiteral("relative_hint"));
    a.proxyUri = readOptionalString(obj, QStringLiteral("proxy_uri"));

    if (obj.contains(QStringLiteral("availability"))) {
        const auto avail = parseAvailability(obj.value(QStringLiteral("availability")).toString());
        if (!avail.ok()) return Result<AssetEntry>::failure(avail.error->code, avail.error->message);
        a.availability = *avail.value;
    }

    if (obj.contains(QStringLiteral("fingerprint")) && obj.value(QStringLiteral("fingerprint")).isObject()) {
        const QJsonObject fp = obj.value(QStringLiteral("fingerprint")).toObject();
        if (fp.contains(QStringLiteral("size_bytes"))) {
            const auto sz = readInt64(fp, QStringLiteral("size_bytes"));
            if (!sz.ok()) return Result<AssetEntry>::failure(sz.error->code, sz.error->message);
            a.fingerprint.sizeBytes = *sz.value;
        }
        a.fingerprint.fastHash = readOptionalString(fp, QStringLiteral("fast_hash"));
        a.fingerprint.checksumSha256 = readOptionalString(fp, QStringLiteral("checksum_sha256"));
    }

    if (obj.contains(QStringLiteral("probe")) && obj.value(QStringLiteral("probe")).isObject()) {
        const QJsonObject pr = obj.value(QStringLiteral("probe")).toObject();
        if (pr.contains(QStringLiteral("frame_rate"))) {
            const auto fr = readRationalRate(pr.value(QStringLiteral("frame_rate")), QStringLiteral("probe.frame_rate"));
            if (!fr.ok()) return Result<AssetEntry>::failure(fr.error->code, fr.error->message);
            a.probe.frameRate = *fr.value;
        }
        if (pr.contains(QStringLiteral("duration_range"))) {
            const auto dr = readTimeRange(pr.value(QStringLiteral("duration_range")), QStringLiteral("probe.duration_range"));
            if (!dr.ok()) return Result<AssetEntry>::failure(dr.error->code, dr.error->message);
            a.probe.durationRange = *dr.value;
        }
        a.probe.width = pr.value(QStringLiteral("width")).toInt(0);
        a.probe.height = pr.value(QStringLiteral("height")).toInt(0);
        a.probe.sampleRate = pr.value(QStringLiteral("sample_rate")).toInt(0);
        a.probe.audioChannels = pr.value(QStringLiteral("audio_channels")).toInt(0);
        a.probe.codec = readOptionalString(pr, QStringLiteral("codec"));
        a.probe.colorSpace = readOptionalString(pr, QStringLiteral("color_space"));
        const auto isVfr = readOptionalBool(pr, QStringLiteral("is_vfr"), false);
        if (!isVfr.ok()) return Result<AssetEntry>::failure(isVfr.error->code, isVfr.error->message);
        const auto hasVideo = readOptionalBool(pr, QStringLiteral("has_video"), false);
        if (!hasVideo.ok()) return Result<AssetEntry>::failure(hasVideo.error->code, hasVideo.error->message);
        const auto hasAudio = readOptionalBool(pr, QStringLiteral("has_audio"), false);
        if (!hasAudio.ok()) return Result<AssetEntry>::failure(hasAudio.error->code, hasAudio.error->message);
        a.probe.isVfr = *isVfr.value;
        a.probe.hasVideo = *hasVideo.value;
        a.probe.hasAudio = *hasAudio.value;
    }

    a.extraFields = copyExtras(obj, kKnown);
    return Result<AssetEntry>::success(std::move(a));
}

QJsonObject writeClip(const Clip &c) {
    QJsonObject mediaRef;
    mediaRef.insert(
        QStringLiteral("kind"),
        c.mediaRef.kind == MediaRef::Kind::Sequence ? QStringLiteral("sequence") : QStringLiteral("asset")
    );
    mediaRef.insert(QStringLiteral("id"), QString::fromStdString(c.mediaRef.id));

    QJsonArray markersArr;
    for (const auto &m : c.markers) {
        markersArr.append(writeMarker(m));
    }

    QJsonObject obj;
    obj.insert(QStringLiteral("id"), QString::fromStdString(c.id));
    obj.insert(QStringLiteral("name"), QString::fromStdString(c.name));
    obj.insert(QStringLiteral("media_ref"), mediaRef);
    obj.insert(QStringLiteral("source_range"), writeTimeRange(c.sourceRange));
    obj.insert(QStringLiteral("timeline_start"), writeRationalTime(c.timelineStart));
    obj.insert(QStringLiteral("speed_ratio"), writeRationalRate(c.speedRatio));
    if (c.linkGroupId.has_value()) {
        obj.insert(QStringLiteral("link_group_id"), QString::fromStdString(*c.linkGroupId));
    }
    obj.insert(QStringLiteral("enabled"), c.enabled);
    obj.insert(QStringLiteral("transform"), writeTransform(c.transform));
    obj.insert(QStringLiteral("audio_gain_db"), c.audioGainDb);
    obj.insert(QStringLiteral("color_label"), QString::fromStdString(c.colorLabel));
    obj.insert(QStringLiteral("markers"), markersArr);
    mergeExtras(obj, c.extraFields);
    return obj;
}

Result<Clip> readClip(const QJsonObject &obj) {
    static const QSet<QString> kKnown = {
        QStringLiteral("id"),
        QStringLiteral("name"),
        QStringLiteral("media_ref"),
        QStringLiteral("source_range"),
        QStringLiteral("timeline_start"),
        QStringLiteral("speed_ratio"),
        QStringLiteral("link_group_id"),
        QStringLiteral("enabled"),
        QStringLiteral("transform"),
        QStringLiteral("audio_gain_db"),
        QStringLiteral("color_label"),
        QStringLiteral("markers"),
    };

    const auto id = readRequiredString(obj, QStringLiteral("id"));
    if (!id.ok()) return Result<Clip>::failure(id.error->code, id.error->message);

    if (!obj.contains(QStringLiteral("media_ref")) || !obj.value(QStringLiteral("media_ref")).isObject()) {
        return Result<Clip>::failure(ErrorCode::SchemaError, "Clip missing 'media_ref' object.");
    }
    const QJsonObject refObj = obj.value(QStringLiteral("media_ref")).toObject();
    const QString refKind = refObj.value(QStringLiteral("kind")).toString();
    const auto refId = readRequiredString(refObj, QStringLiteral("id"));
    if (!refId.ok()) return Result<Clip>::failure(refId.error->code, refId.error->message);

    MediaRef mediaRef;
    if (refKind == QStringLiteral("asset")) {
        mediaRef = MediaRef::forAsset(*refId.value);
    } else if (refKind == QStringLiteral("sequence")) {
        mediaRef = MediaRef::forSequence(*refId.value);
    } else {
        return Result<Clip>::failure(
            ErrorCode::SchemaError,
            "Unknown media_ref.kind '" + refKind.toStdString() + "'."
        );
    }

    const auto srcRange = readTimeRange(obj.value(QStringLiteral("source_range")), QStringLiteral("clip.source_range"));
    if (!srcRange.ok()) return Result<Clip>::failure(srcRange.error->code, srcRange.error->message);

    const auto tlStart = readRationalTime(obj.value(QStringLiteral("timeline_start")), QStringLiteral("clip.timeline_start"));
    if (!tlStart.ok()) return Result<Clip>::failure(tlStart.error->code, tlStart.error->message);

    const auto speed = obj.contains(QStringLiteral("speed_ratio"))
        ? readRationalRate(obj.value(QStringLiteral("speed_ratio")), QStringLiteral("clip.speed_ratio"))
        : Result<RationalRate>::success(RationalRate{1, 1});
    if (!speed.ok()) return Result<Clip>::failure(speed.error->code, speed.error->message);

    Transform transform;
    if (obj.contains(QStringLiteral("transform"))) {
        if (!obj.value(QStringLiteral("transform")).isObject()) {
            return Result<Clip>::failure(ErrorCode::SchemaError, "Clip 'transform' must be an object.");
        }
        const auto trRes = readTransform(obj.value(QStringLiteral("transform")).toObject());
        if (!trRes.ok()) return Result<Clip>::failure(trRes.error->code, trRes.error->message);
        transform = *trRes.value;
    }

    const auto gain = readFiniteDouble(obj, QStringLiteral("audio_gain_db"), 0.0);
    if (!gain.ok()) return Result<Clip>::failure(gain.error->code, gain.error->message);

    Clip c;
    c.id = *id.value;
    c.name = readOptionalString(obj, QStringLiteral("name"));
    c.mediaRef = std::move(mediaRef);
    c.sourceRange = *srcRange.value;
    c.timelineStart = *tlStart.value;
    c.speedRatio = *speed.value;
    if (obj.contains(QStringLiteral("link_group_id")) && obj.value(QStringLiteral("link_group_id")).isString()) {
        c.linkGroupId = obj.value(QStringLiteral("link_group_id")).toString().toStdString();
    }
    const auto enabled = readOptionalBool(obj, QStringLiteral("enabled"), true);
    if (!enabled.ok()) return Result<Clip>::failure(enabled.error->code, enabled.error->message);
    c.enabled = *enabled.value;
    c.transform = transform;
    c.audioGainDb = *gain.value;
    c.colorLabel = readOptionalString(obj, QStringLiteral("color_label"));

    if (obj.contains(QStringLiteral("markers"))) {
        if (!obj.value(QStringLiteral("markers")).isArray()) {
            return Result<Clip>::failure(ErrorCode::SchemaError, "Clip 'markers' must be an array.");
        }
        for (const auto &mv : obj.value(QStringLiteral("markers")).toArray()) {
            if (!mv.isObject()) {
                return Result<Clip>::failure(ErrorCode::SchemaError, "Marker entry must be an object.");
            }
            const auto m = readMarker(mv.toObject());
            if (!m.ok()) return Result<Clip>::failure(m.error->code, m.error->message);
            c.markers.push_back(*m.value);
        }
    }

    c.extraFields = copyExtras(obj, kKnown);
    return Result<Clip>::success(std::move(c));
}

QJsonObject writeTransition(const Transition &t) {
    QJsonObject obj;
    obj.insert(QStringLiteral("id"), QString::fromStdString(t.id));
    obj.insert(QStringLiteral("outgoing_clip_id"), QString::fromStdString(t.outgoingClipId));
    obj.insert(QStringLiteral("incoming_clip_id"), QString::fromStdString(t.incomingClipId));
    obj.insert(QStringLiteral("kind"), transitionKindToString(t.kind));
    obj.insert(QStringLiteral("duration"), writeRationalTime(t.duration));
    mergeExtras(obj, t.extraFields);
    return obj;
}

Result<Transition> readTransition(const QJsonObject &obj) {
    static const QSet<QString> kKnown = {
        QStringLiteral("id"),
        QStringLiteral("outgoing_clip_id"),
        QStringLiteral("incoming_clip_id"),
        QStringLiteral("kind"),
        QStringLiteral("duration"),
    };
    const auto id = readRequiredString(obj, QStringLiteral("id"));
    if (!id.ok()) return Result<Transition>::failure(id.error->code, id.error->message);
    const auto outId = readRequiredString(obj, QStringLiteral("outgoing_clip_id"));
    if (!outId.ok()) return Result<Transition>::failure(outId.error->code, outId.error->message);
    const auto inId = readRequiredString(obj, QStringLiteral("incoming_clip_id"));
    if (!inId.ok()) return Result<Transition>::failure(inId.error->code, inId.error->message);
    const auto kind = parseTransitionKind(obj.value(QStringLiteral("kind")).toString());
    if (!kind.ok()) return Result<Transition>::failure(kind.error->code, kind.error->message);
    const auto dur = readRationalTime(obj.value(QStringLiteral("duration")), QStringLiteral("transition.duration"));
    if (!dur.ok()) return Result<Transition>::failure(dur.error->code, dur.error->message);

    Transition t;
    t.id = *id.value;
    t.outgoingClipId = *outId.value;
    t.incomingClipId = *inId.value;
    t.kind = *kind.value;
    t.duration = *dur.value;
    t.extraFields = copyExtras(obj, kKnown);
    return Result<Transition>::success(std::move(t));
}

QJsonObject writeTrack(const Track &t) {
    QJsonArray clipsArr;
    for (const auto &c : t.clips) {
        clipsArr.append(writeClip(c));
    }
    QJsonArray trArr;
    for (const auto &tr : t.transitions) {
        trArr.append(writeTransition(tr));
    }

    QJsonObject obj;
    obj.insert(QStringLiteral("id"), QString::fromStdString(t.id));
    obj.insert(QStringLiteral("kind"), trackKindToString(t.kind));
    obj.insert(QStringLiteral("name"), QString::fromStdString(t.name));
    obj.insert(QStringLiteral("enabled"), t.enabled);
    obj.insert(QStringLiteral("locked"), t.locked);
    obj.insert(QStringLiteral("muted"), t.muted);
    obj.insert(QStringLiteral("solo"), t.solo);
    obj.insert(QStringLiteral("volume_db"), t.volumeDb);
    obj.insert(QStringLiteral("pan"), t.pan);
    obj.insert(QStringLiteral("clips"), clipsArr);
    obj.insert(QStringLiteral("transitions"), trArr);
    mergeExtras(obj, t.extraFields);
    return obj;
}

Result<Track> readTrack(const QJsonObject &obj) {
    static const QSet<QString> kKnown = {
        QStringLiteral("id"),
        QStringLiteral("kind"),
        QStringLiteral("name"),
        QStringLiteral("enabled"),
        QStringLiteral("locked"),
        QStringLiteral("muted"),
        QStringLiteral("solo"),
        QStringLiteral("volume_db"),
        QStringLiteral("pan"),
        QStringLiteral("clips"),
        QStringLiteral("transitions"),
    };
    const auto id = readRequiredString(obj, QStringLiteral("id"));
    if (!id.ok()) return Result<Track>::failure(id.error->code, id.error->message);
    const auto kind = parseTrackKind(obj.value(QStringLiteral("kind")).toString());
    if (!kind.ok()) return Result<Track>::failure(kind.error->code, kind.error->message);
    const auto vol = readFiniteDouble(obj, QStringLiteral("volume_db"), 0.0);
    if (!vol.ok()) return Result<Track>::failure(vol.error->code, vol.error->message);
    const auto pan = readFiniteDouble(obj, QStringLiteral("pan"), 0.0);
    if (!pan.ok()) return Result<Track>::failure(pan.error->code, pan.error->message);

    Track t;
    t.id = *id.value;
    t.kind = *kind.value;
    t.name = readOptionalString(obj, QStringLiteral("name"));
    const auto enabled = readOptionalBool(obj, QStringLiteral("enabled"), true);
    if (!enabled.ok()) return Result<Track>::failure(enabled.error->code, enabled.error->message);
    const auto locked = readOptionalBool(obj, QStringLiteral("locked"), false);
    if (!locked.ok()) return Result<Track>::failure(locked.error->code, locked.error->message);
    const auto muted = readOptionalBool(obj, QStringLiteral("muted"), false);
    if (!muted.ok()) return Result<Track>::failure(muted.error->code, muted.error->message);
    const auto solo = readOptionalBool(obj, QStringLiteral("solo"), false);
    if (!solo.ok()) return Result<Track>::failure(solo.error->code, solo.error->message);
    t.enabled = *enabled.value;
    t.locked = *locked.value;
    t.muted = *muted.value;
    t.solo = *solo.value;
    t.volumeDb = *vol.value;
    t.pan = *pan.value;

    if (obj.contains(QStringLiteral("clips"))) {
        if (!obj.value(QStringLiteral("clips")).isArray()) {
            return Result<Track>::failure(ErrorCode::SchemaError, "Track 'clips' must be an array.");
        }
        for (const auto &cv : obj.value(QStringLiteral("clips")).toArray()) {
            if (!cv.isObject()) {
                return Result<Track>::failure(ErrorCode::SchemaError, "Clip entry must be an object.");
            }
            const auto c = readClip(cv.toObject());
            if (!c.ok()) return Result<Track>::failure(c.error->code, c.error->message);
            t.clips.push_back(*c.value);
        }
    }

    if (obj.contains(QStringLiteral("transitions"))) {
        if (!obj.value(QStringLiteral("transitions")).isArray()) {
            return Result<Track>::failure(ErrorCode::SchemaError, "Track 'transitions' must be an array.");
        }
        for (const auto &tv : obj.value(QStringLiteral("transitions")).toArray()) {
            if (!tv.isObject()) {
                return Result<Track>::failure(ErrorCode::SchemaError, "Transition entry must be an object.");
            }
            const auto tr = readTransition(tv.toObject());
            if (!tr.ok()) return Result<Track>::failure(tr.error->code, tr.error->message);
            t.transitions.push_back(*tr.value);
        }
    }

    t.extraFields = copyExtras(obj, kKnown);
    return Result<Track>::success(std::move(t));
}

QJsonObject writeSequence(const Sequence &s) {
    QJsonObject canvas;
    canvas.insert(QStringLiteral("width"), s.canvas.width);
    canvas.insert(QStringLiteral("height"), s.canvas.height);

    QJsonArray tracksArr;
    for (const auto &t : s.tracks) {
        tracksArr.append(writeTrack(t));
    }
    QJsonArray markersArr;
    for (const auto &m : s.markers) {
        markersArr.append(writeMarker(m));
    }

    QJsonObject obj;
    obj.insert(QStringLiteral("id"), QString::fromStdString(s.id));
    obj.insert(QStringLiteral("name"), QString::fromStdString(s.name));
    obj.insert(QStringLiteral("frame_rate"), writeRationalRate(s.frameRate));
    obj.insert(QStringLiteral("sample_rate"), s.sampleRate);
    obj.insert(QStringLiteral("channel_layout"), QString::fromStdString(s.channelLayout));
    obj.insert(QStringLiteral("canvas"), canvas);
    obj.insert(QStringLiteral("color_space"), QString::fromStdString(s.colorSpace));
    obj.insert(QStringLiteral("start_timecode"), writeRationalTime(s.startTimecode));
    obj.insert(QStringLiteral("tracks"), tracksArr);
    obj.insert(QStringLiteral("markers"), markersArr);
    mergeExtras(obj, s.extraFields);
    return obj;
}

Result<Sequence> readSequence(const QJsonObject &obj) {
    static const QSet<QString> kKnown = {
        QStringLiteral("id"),
        QStringLiteral("name"),
        QStringLiteral("frame_rate"),
        QStringLiteral("sample_rate"),
        QStringLiteral("channel_layout"),
        QStringLiteral("canvas"),
        QStringLiteral("color_space"),
        QStringLiteral("start_timecode"),
        QStringLiteral("tracks"),
        QStringLiteral("markers"),
    };
    const auto id = readRequiredString(obj, QStringLiteral("id"));
    if (!id.ok()) return Result<Sequence>::failure(id.error->code, id.error->message);
    const auto fps = readRationalRate(obj.value(QStringLiteral("frame_rate")), QStringLiteral("sequence.frame_rate"));
    if (!fps.ok()) return Result<Sequence>::failure(fps.error->code, fps.error->message);
    const auto sr = readInt64(obj, QStringLiteral("sample_rate"));
    if (!sr.ok()) return Result<Sequence>::failure(sr.error->code, sr.error->message);
    if (*sr.value <= 0 || *sr.value > std::numeric_limits<int32_t>::max()) {
        return Result<Sequence>::failure(ErrorCode::SchemaError, "Invalid sequence sample_rate.");
    }

    if (!obj.contains(QStringLiteral("canvas")) || !obj.value(QStringLiteral("canvas")).isObject()) {
        return Result<Sequence>::failure(ErrorCode::SchemaError, "Sequence missing 'canvas' object.");
    }
    const QJsonObject canvasObj = obj.value(QStringLiteral("canvas")).toObject();
    const auto cw = readInt64(canvasObj, QStringLiteral("width"));
    const auto ch = readInt64(canvasObj, QStringLiteral("height"));
    if (!cw.ok() || !ch.ok()) {
        return Result<Sequence>::failure(ErrorCode::SchemaError, "Sequence canvas width/height must be integers.");
    }
    if (*cw.value <= 0 || *cw.value > std::numeric_limits<int>::max() ||
        *ch.value <= 0 || *ch.value > std::numeric_limits<int>::max()) {
        return Result<Sequence>::failure(ErrorCode::SchemaError, "Sequence canvas width/height must be positive 32-bit integers.");
    }

    const auto startTc = obj.contains(QStringLiteral("start_timecode"))
        ? readRationalTime(obj.value(QStringLiteral("start_timecode")), QStringLiteral("sequence.start_timecode"))
        : Result<RationalTime>::success(RationalTime::zero(fps.value->num > 0 ? fps.value->num : 1));
    if (!startTc.ok()) return Result<Sequence>::failure(startTc.error->code, startTc.error->message);

    Sequence s;
    s.id = *id.value;
    s.name = readOptionalString(obj, QStringLiteral("name"));
    s.frameRate = *fps.value;
    s.sampleRate = static_cast<int32_t>(*sr.value);
    const std::string layout = readOptionalString(obj, QStringLiteral("channel_layout"));
    s.channelLayout = layout.empty() ? "stereo" : layout;
    s.canvas = CanvasSize{static_cast<int>(*cw.value), static_cast<int>(*ch.value)};
    const std::string cs = readOptionalString(obj, QStringLiteral("color_space"));
    s.colorSpace = cs.empty() ? "bt709" : cs;
    s.startTimecode = *startTc.value;

    if (obj.contains(QStringLiteral("tracks"))) {
        if (!obj.value(QStringLiteral("tracks")).isArray()) {
            return Result<Sequence>::failure(ErrorCode::SchemaError, "Sequence 'tracks' must be an array.");
        }
        for (const auto &tv : obj.value(QStringLiteral("tracks")).toArray()) {
            if (!tv.isObject()) {
                return Result<Sequence>::failure(ErrorCode::SchemaError, "Track entry must be an object.");
            }
            const auto t = readTrack(tv.toObject());
            if (!t.ok()) return Result<Sequence>::failure(t.error->code, t.error->message);
            s.tracks.push_back(*t.value);
        }
    }

    if (obj.contains(QStringLiteral("markers"))) {
        if (!obj.value(QStringLiteral("markers")).isArray()) {
            return Result<Sequence>::failure(ErrorCode::SchemaError, "Sequence 'markers' must be an array.");
        }
        for (const auto &mv : obj.value(QStringLiteral("markers")).toArray()) {
            if (!mv.isObject()) {
                return Result<Sequence>::failure(ErrorCode::SchemaError, "Marker entry must be an object.");
            }
            const auto m = readMarker(mv.toObject());
            if (!m.ok()) return Result<Sequence>::failure(m.error->code, m.error->message);
            s.markers.push_back(*m.value);
        }
    }

    s.extraFields = copyExtras(obj, kKnown);
    return Result<Sequence>::success(std::move(s));
}

}  // namespace

void SchemaMigrator::registerMigration(int fromVersion, MigrationFn fn) {
    m_migrations.emplace_back(fromVersion, std::move(fn));
}

Result<QJsonObject> SchemaMigrator::migrateTo(const QJsonObject &root, int targetVersion) const {
    const auto versionRes = readInt64(root, QStringLiteral("schema_version"));
    if (!versionRes.ok()) {
        return Result<QJsonObject>::failure(ErrorCode::SchemaError, versionRes.error->message);
    }
    int currentVersion = static_cast<int>(*versionRes.value);
    if (currentVersion > targetVersion) {
        return Result<QJsonObject>::failure(
            ErrorCode::UnsupportedVersion,
            "Project schema_version " + std::to_string(currentVersion) +
                " is newer than supported version " + std::to_string(targetVersion) + "."
        );
    }

    QJsonObject working = root;
    while (currentVersion < targetVersion) {
        auto it = std::find_if(
            m_migrations.begin(),
            m_migrations.end(),
            [currentVersion](const auto &pair) { return pair.first == currentVersion; }
        );
        if (it == m_migrations.end()) {
            return Result<QJsonObject>::failure(
                ErrorCode::UnsupportedVersion,
                "No migration path registered from schema_version " +
                    std::to_string(currentVersion) + " to " + std::to_string(currentVersion + 1) + "."
            );
        }
        auto step = it->second(working);
        if (!step.ok()) {
            return step;
        }
        working = *step.value;
        working.insert(QStringLiteral("schema_version"), currentVersion + 1);
        ++currentVersion;
    }

    return Result<QJsonObject>::success(std::move(working));
}

QJsonObject serializeProjectToJson(const Project &project, int schemaVersion) {
    QJsonArray assetsArr;
    for (const auto &asset : project.assets) {
        assetsArr.append(writeAsset(asset));
    }
    QJsonArray seqArr;
    for (const auto &seq : project.sequences) {
        seqArr.append(writeSequence(seq));
    }

    QJsonObject root;
    root.insert(QStringLiteral("schema_version"), schemaVersion);
    root.insert(QStringLiteral("engine_version"), QString::fromLatin1(kEngineVersion));
    root.insert(QStringLiteral("project_id"), QString::fromStdString(project.id));
    root.insert(QStringLiteral("name"), QString::fromStdString(project.name));
    root.insert(QStringLiteral("created_at"), QString::fromStdString(project.createdAt));
    root.insert(QStringLiteral("updated_at"), QString::fromStdString(project.updatedAt));
    root.insert(QStringLiteral("assets"), assetsArr);
    root.insert(QStringLiteral("sequences"), seqArr);
    mergeExtras(root, project.extraFields);
    return root;
}

QByteArray serializeProjectToBytes(const Project &project, int schemaVersion) {
    const QJsonDocument doc(serializeProjectToJson(project, schemaVersion));
    return doc.toJson(QJsonDocument::Indented);
}

Result<Project> deserializeProjectFromJson(
    const QJsonObject &root,
    const SchemaMigrator *migrator,
    int expectedSchemaVersion
) {
    const auto versionRes = readInt64(root, QStringLiteral("schema_version"));
    if (!versionRes.ok()) {
        return Result<Project>::failure(ErrorCode::SchemaError, versionRes.error->message);
    }
    const int version = static_cast<int>(*versionRes.value);
    QJsonObject source = root;

    if (version != expectedSchemaVersion) {
        if (migrator == nullptr) {
            return Result<Project>::failure(
                ErrorCode::UnsupportedVersion,
                "Unsupported schema_version " + std::to_string(version) +
                    " (expected " + std::to_string(expectedSchemaVersion) + ")."
            );
        }
        const auto migrated = migrator->migrateTo(root, expectedSchemaVersion);
        if (!migrated.ok()) {
            return Result<Project>::failure(migrated.error->code, migrated.error->message);
        }
        source = *migrated.value;
    }

    static const QSet<QString> kKnown = {
        QStringLiteral("schema_version"),
        QStringLiteral("engine_version"),
        QStringLiteral("project_id"),
        QStringLiteral("name"),
        QStringLiteral("created_at"),
        QStringLiteral("updated_at"),
        QStringLiteral("assets"),
        QStringLiteral("sequences"),
    };

    const auto id = readRequiredString(source, QStringLiteral("project_id"));
    if (!id.ok()) return Result<Project>::failure(id.error->code, id.error->message);

    Project project;
    project.id = *id.value;
    project.name = readOptionalString(source, QStringLiteral("name"));
    project.createdAt = readOptionalString(source, QStringLiteral("created_at"));
    project.updatedAt = readOptionalString(source, QStringLiteral("updated_at"));

    if (source.contains(QStringLiteral("assets"))) {
        if (!source.value(QStringLiteral("assets")).isArray()) {
            return Result<Project>::failure(ErrorCode::SchemaError, "Project 'assets' must be an array.");
        }
        for (const auto &av : source.value(QStringLiteral("assets")).toArray()) {
            if (!av.isObject()) {
                return Result<Project>::failure(ErrorCode::SchemaError, "Asset entry must be an object.");
            }
            const auto asset = readAsset(av.toObject());
            if (!asset.ok()) return Result<Project>::failure(asset.error->code, asset.error->message);
            project.assets.push_back(*asset.value);
        }
    }

    if (source.contains(QStringLiteral("sequences"))) {
        if (!source.value(QStringLiteral("sequences")).isArray()) {
            return Result<Project>::failure(ErrorCode::SchemaError, "Project 'sequences' must be an array.");
        }
        for (const auto &sv : source.value(QStringLiteral("sequences")).toArray()) {
            if (!sv.isObject()) {
                return Result<Project>::failure(ErrorCode::SchemaError, "Sequence entry must be an object.");
            }
            const auto seq = readSequence(sv.toObject());
            if (!seq.ok()) return Result<Project>::failure(seq.error->code, seq.error->message);
            project.sequences.push_back(*seq.value);
        }
    }

    project.extraFields = copyExtras(source, kKnown);

    const auto report = timeline::validateProject(project);
    if (!report.isValid()) {
        return Result<Project>::failure(
            ErrorCode::InvariantViolation,
            "Project validation failed: " + report.summary()
        );
    }

    return Result<Project>::success(std::move(project));
}

Result<Project> deserializeProjectFromBytes(
    const QByteArray &bytes,
    const SchemaMigrator *migrator,
    int expectedSchemaVersion
) {
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        return Result<Project>::failure(
            ErrorCode::SchemaError,
            "Invalid JSON project file: " + parseError.errorString().toStdString()
        );
    }
    return deserializeProjectFromJson(doc.object(), migrator, expectedSchemaVersion);
}

Result<void> saveProjectAtomic(
    const QString &filePath,
    const Project &project,
    bool createBackupIfExisting
) {
    const auto report = timeline::validateProject(project);
    if (!report.isValid()) {
        return Result<void>::failure(
            ErrorCode::InvariantViolation,
            "Refusing to save invalid project: " + report.summary()
        );
    }

    const QFileInfo info(filePath);
    QDir parent = info.dir();
    if (!parent.exists() && !parent.mkpath(QStringLiteral("."))) {
        return Result<void>::failure(ErrorCode::IoError, "Failed to create project directory.");
    }

    if (createBackupIfExisting && info.exists()) {
        const QString backupPath = filePath + QStringLiteral(".bak");
        QFile::remove(backupPath);
        if (!QFile::copy(filePath, backupPath)) {
            return Result<void>::failure(ErrorCode::IoError, "Failed to create backup copy.");
        }
    }

    const QByteArray bytes = serializeProjectToBytes(project);

    QSaveFile saveFile(filePath);
    if (!saveFile.open(QIODevice::WriteOnly)) {
        return Result<void>::failure(
            ErrorCode::IoError,
            "Failed to open temp file for atomic save: " + saveFile.errorString().toStdString()
        );
    }
    if (saveFile.write(bytes) != bytes.size()) {
        saveFile.cancelWriting();
        return Result<void>::failure(
            ErrorCode::IoError,
            "Failed to write project bytes: " + saveFile.errorString().toStdString()
        );
    }
    if (!saveFile.commit()) {
        return Result<void>::failure(
            ErrorCode::IoError,
            "Failed to commit atomic save: " + saveFile.errorString().toStdString()
        );
    }
    return Result<void>::success();
}

Result<Project> loadProjectFromFile(
    const QString &filePath,
    const SchemaMigrator *migrator,
    int expectedSchemaVersion
) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return Result<Project>::failure(
            ErrorCode::IoError,
            "Failed to open project file: " + file.errorString().toStdString()
        );
    }
    const QByteArray bytes = file.readAll();
    file.close();
    return deserializeProjectFromBytes(bytes, migrator, expectedSchemaVersion);
}

Result<QString> writeAutosaveSnapshot(
    const QString &autosaveDir,
    const Project &project,
    int maxSnapshots
) {
    QDir dir(autosaveDir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        return Result<QString>::failure(ErrorCode::IoError, "Failed to create autosave directory.");
    }

    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    int seq = 0;
    QString path;
    do {
        path = dir.filePath(QStringLiteral("autosave-%1-%2.sfproj.json").arg(stamp).arg(seq, 3, 10, QLatin1Char('0')));
        ++seq;
    } while (QFileInfo::exists(path));
    const auto saved = saveProjectAtomic(path, project, false);
    if (!saved.ok()) {
        return Result<QString>::failure(saved.error->code, saved.error->message);
    }

    if (maxSnapshots > 0) {
        const auto existing = listAutosaveSnapshots(autosaveDir);
        if (static_cast<int>(existing.size()) > maxSnapshots) {
            const int toRemove = static_cast<int>(existing.size()) - maxSnapshots;
            for (int i = 0; i < toRemove; ++i) {
                QFile::remove(existing[static_cast<size_t>(i)]);
            }
        }
    }

    return Result<QString>::success(path);
}

std::vector<QString> listAutosaveSnapshots(const QString &autosaveDir) {
    QDir dir(autosaveDir);
    if (!dir.exists()) {
        return {};
    }
    const QStringList names = dir.entryList(
        {QStringLiteral("autosave-*.sfproj.json")},
        QDir::Files,
        QDir::Name
    );
    std::vector<QString> paths;
    paths.reserve(static_cast<size_t>(names.size()));
    for (const QString &name : names) {
        paths.push_back(dir.filePath(name));
    }
    return paths;
}

Result<SessionLockInfo> SessionLock::read(const QString &lockFilePath) {
    QFile file(lockFilePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return Result<SessionLockInfo>::failure(ErrorCode::NotFound, "Session lock file not found.");
    }
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return Result<SessionLockInfo>::failure(ErrorCode::SchemaError, "Corrupt session lock file.");
    }
    const QJsonObject obj = doc.object();
    SessionLockInfo info;
    info.pid = static_cast<qint64>(obj.value(QStringLiteral("pid")).toDouble(0));
    info.createdAtUtc = obj.value(QStringLiteral("created_at")).toString();
    return Result<SessionLockInfo>::success(std::move(info));
}

Result<void> SessionLock::acquire(const QString &lockFilePath, qint64 pid) {
    const qint64 effectivePid = (pid > 0) ? pid : QCoreApplication::applicationPid();
    const QFileInfo info(lockFilePath);
    QDir parent = info.dir();
    if (!parent.exists() && !parent.mkpath(QStringLiteral("."))) {
        return Result<void>::failure(ErrorCode::IoError, "Failed to create lock directory.");
    }

    QJsonObject obj;
    obj.insert(QStringLiteral("pid"), static_cast<double>(effectivePid));
    obj.insert(QStringLiteral("created_at"), nowUtcIso());

    QSaveFile file(lockFilePath);
    if (!file.open(QIODevice::WriteOnly)) {
        return Result<void>::failure(ErrorCode::IoError, "Failed to open session lock file.");
    }
    const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    if (file.write(payload) != payload.size()) {
        file.cancelWriting();
        return Result<void>::failure(ErrorCode::IoError, "Failed to write session lock file.");
    }
    if (!file.commit()) {
        return Result<void>::failure(ErrorCode::IoError, "Failed to commit session lock file.");
    }
    return Result<void>::success();
}

void SessionLock::release(const QString &lockFilePath) {
    QFile::remove(lockFilePath);
}

}  // namespace studioflow::project
