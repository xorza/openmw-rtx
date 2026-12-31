#pragma once

#include <QString>

#include <components/vfs/pathutil.hpp>

namespace QtUtil {
QString normalizedToQString(VFS::Path::NormalizedView path);

QString normalizedToQString(VFS::Path::Normalized&& path);

VFS::Path::Normalized normalizedFromQString(QStringView path);

VFS::Path::Normalized normalizedFromQString(QString&& path);
} // namespace QtUtil
