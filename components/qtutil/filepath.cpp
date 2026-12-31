#include "filepath.hpp"

#include <string_view>

#include <components/common/text/conversion.hpp>

QString QtUtil::pathToQString(const std::filesystem::path& path) {
    const auto tmp = path.u8string();
    return QString::fromUtf8(Common::u8StringToString(tmp.data()), static_cast<qsizetype>(tmp.size()));
}

QString QtUtil::pathToQString(std::filesystem::path&& path) {
    const auto tmp = path.u8string();
    return QString::fromUtf8(Common::u8StringToString(tmp.data()), static_cast<qsizetype>(tmp.size()));
}

std::filesystem::path QtUtil::pathFromQString(QStringView path) {
    return std::filesystem::path(std::u16string_view(path.utf16(), static_cast<std::size_t>(path.size())));
}

std::filesystem::path QtUtil::pathFromQString(QString&& path) {
    return std::filesystem::path(path.toStdU16String());
}
