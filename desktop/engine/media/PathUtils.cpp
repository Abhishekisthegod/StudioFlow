#include "media/PathUtils.h"

#include <QDir>
#include <QFileInfo>
#include <QUrl>

#include <algorithm>
#include <cctype>

namespace studioflow::media {

std::string normalizePathUtf8(const std::string &inputUtf8) {
    QString q = QString::fromUtf8(inputUtf8.data(), static_cast<qsizetype>(inputUtf8.size())).trimmed();
    if (q.isEmpty()) {
        return {};
    }

    // Strip extended-length prefix before canonical normalization so keys remain consistent.
    if (q.startsWith(QStringLiteral(R"(\\?\UNC\)"), Qt::CaseInsensitive)) {
        q = QStringLiteral("//") + q.mid(8);
    } else if (q.startsWith(QStringLiteral(R"(\\?\)"))) {
        q = q.mid(4);
    }

    q = QDir::cleanPath(QDir::fromNativeSeparators(q));

#ifdef Q_OS_WIN
    // Preserve uppercase Windows drive letter for deterministic canonical keys.
    if (q.size() >= 2 && q[1] == QLatin1Char(':') && q[0].isLetter()) {
        q[0] = q[0].toUpper();
    }
#endif

    const QByteArray utf8 = q.toUtf8();
    return std::string(utf8.constData(), static_cast<size_t>(utf8.size()));
}

QString toWinLongPath(const std::string &utf8Path) {
    QString q = QString::fromUtf8(utf8Path.data(), static_cast<qsizetype>(utf8Path.size()));
#ifdef Q_OS_WIN
    if (q.isEmpty() || q.startsWith(QStringLiteral(R"(\\?\)"))) {
        return q;
    }
    const QString native = QDir::toNativeSeparators(q);
    if (native.size() < 248) {
        return native;
    }
    if (native.startsWith(QStringLiteral(R"(\\)"))) {
        return QStringLiteral(R"(\\?\UNC\)") + native.mid(2);
    }
    if (native.size() >= 3 && native[1] == QLatin1Char(':') && native[2] == QLatin1Char('\\')) {
        return QStringLiteral(R"(\\?\)") + native;
    }
    return native;
#else
    return q;
#endif
}

std::string pathToFileUri(const std::string &utf8Path) {
    const std::string norm = normalizePathUtf8(utf8Path);
    if (norm.empty()) {
        return {};
    }
    const QUrl url = QUrl::fromLocalFile(QString::fromUtf8(norm.data(), static_cast<qsizetype>(norm.size())));
    const QByteArray encoded = url.toEncoded();
    return std::string(encoded.constData(), static_cast<size_t>(encoded.size()));
}

std::string extractFilenameUtf8(const std::string &utf8Path) {
    const std::string norm = normalizePathUtf8(utf8Path);
    const size_t pos = norm.find_last_of('/');
    return (pos == std::string::npos) ? norm : norm.substr(pos + 1);
}

std::string extractLowerExtension(const std::string &utf8Path) {
    const std::string name = extractFilenameUtf8(utf8Path);
    const size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || dot == 0) {
        return {};
    }
    std::string ext = name.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext;
}

std::string computeRelativeHint(const std::string &baseDirUtf8, const std::string &targetPathUtf8) {
    const std::string baseNorm = normalizePathUtf8(baseDirUtf8);
    const std::string targetNorm = normalizePathUtf8(targetPathUtf8);
    if (baseNorm.empty() || targetNorm.empty()) {
        return {};
    }

#ifdef Q_OS_WIN
    if (baseNorm.size() >= 2 && targetNorm.size() >= 2 &&
        baseNorm[1] == ':' && targetNorm[1] == ':' &&
        baseNorm[0] != targetNorm[0]) {
        return {};  // Different Windows drives cannot form a meaningful relative path.
    }
#endif

    const QDir baseDir(QString::fromUtf8(baseNorm.data(), static_cast<qsizetype>(baseNorm.size())));
    const QString rel = baseDir.relativeFilePath(
        QString::fromUtf8(targetNorm.data(), static_cast<qsizetype>(targetNorm.size()))
    );
    const QByteArray utf8 = rel.toUtf8();
    return std::string(utf8.constData(), static_cast<size_t>(utf8.size()));
}

std::string resolveRelativeHint(const std::string &baseDirUtf8, const std::string &relativeHintUtf8) {
    if (relativeHintUtf8.empty()) {
        return {};
    }
    const QDir baseDir(QString::fromUtf8(normalizePathUtf8(baseDirUtf8).c_str()));
    const QString joined = baseDir.filePath(
        QString::fromUtf8(relativeHintUtf8.data(), static_cast<qsizetype>(relativeHintUtf8.size()))
    );
    const QByteArray utf8 = joined.toUtf8();
    return normalizePathUtf8(std::string(utf8.constData(), static_cast<size_t>(utf8.size())));
}

}  // namespace studioflow::media
