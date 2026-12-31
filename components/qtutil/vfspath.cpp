#include "vfspath.hpp"

#include <string_view>

QString QtUtil::normalizedToQString(VFS::Path::NormalizedView path) {
    return QString::fromUtf8(path.value().data(), static_cast<qsizetype>(path.value().size()));
}

QString QtUtil::normalizedToQString(VFS::Path::Normalized&& path) {
    return QString::fromUtf8(path.value().data(), static_cast<qsizetype>(path.value().size()));
}

VFS::Path::Normalized QtUtil::normalizedFromQString(QStringView path) {
    const QByteArray tmp = path.toUtf8();
    return VFS::Path::Normalized(std::string_view(tmp.constData(), static_cast<std::size_t>(tmp.size())));
}

VFS::Path::Normalized QtUtil::normalizedFromQString(QString&& path) {
    const QByteArray tmp = std::move(path).toUtf8();
    return VFS::Path::Normalized(std::string_view(tmp.constData(), static_cast<std::size_t>(tmp.size())));
}
