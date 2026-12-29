#pragma once

#include <QString>

#include <string>

namespace studioflow::media {

// Normalizes a local filesystem path into UTF-8 using forward slashes (strips redundant separators
// and resolves . / .. where possible). Preserves Unicode and Windows drive letters / UNC roots.
std::string normalizePathUtf8(const std::string &inputUtf8);

// Adds the Windows extended-length prefix (\\?\) for local paths >= 248 chars so Win32 APIs
// handle paths exceeding MAX_PATH. Returns input unchanged on non-Windows or short paths.
QString toWinLongPath(const std::string &utf8Path);

// Converts a normalized local path into a file:// URI (percent-encoded UTF-8).
std::string pathToFileUri(const std::string &utf8Path);

// Extracts the base filename (UTF-8) from a path using either / or \ separators.
std::string extractFilenameUtf8(const std::string &utf8Path);

// Extracts the lowercased file extension including the leading dot (e.g. ".mp4"), or empty string.
std::string extractLowerExtension(const std::string &utf8Path);

// Computes a relative path hint from baseDir to targetPath (empty if on different Windows drives).
std::string computeRelativeHint(const std::string &baseDirUtf8, const std::string &targetPathUtf8);

// Resolves relativeHint against baseDirUtf8 into a normalized path.
std::string resolveRelativeHint(const std::string &baseDirUtf8, const std::string &relativeHintUtf8);

}  // namespace studioflow::media
